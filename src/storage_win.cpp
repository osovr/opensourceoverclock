// Storage drives through Windows' own storage interfaces, no driver: the disk class driver's property queries,
// protocol-specific queries for NVMe and ATA data (Windows 10 and later), the failure-prediction data Windows
// keeps for SATA drives, and (as administrator) SMART commands and SCSI/ATA translation for USB enclosures.
// Everything runs on one background thread. Handles are opened per pass and closed again, so the app never
// holds a drive open (an open handle can stop Windows from ejecting a USB drive).
#include "win.h"
#include "storage.h"
#include "storparse.h"

// CTL_CODE values from winioctl.h / ntddscsi.h
enum : DWORD {
    IOCTL_STORAGE_QUERY_PROPERTY = 0x002D1400, IOCTL_STORAGE_GET_DEVICE_NUMBER = 0x002D1080,
    IOCTL_STORAGE_PREDICT_FAILURE = 0x002D1100, IOCTL_STORAGE_GET_HOTPLUG_INFO = 0x002D0C14,
    IOCTL_DISK_GET_DRIVE_GEOMETRY_EX = 0x000700A0, IOCTL_DISK_GET_DRIVE_LAYOUT_EX = 0x00070050,
    IOCTL_DISK_PERFORMANCE = 0x00070020, SMART_RCV_DRIVE_DATA = 0x0007C088,
    IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS = 0x00560000, IOCTL_SCSI_PASS_THROUGH = 0x0004D004,
};
// STORAGE_PROPERTY_ID values
enum : u32 { P_DEVICE = 0, P_WRITE_CACHE = 4, P_ALIGNMENT = 6, P_SEEK_PENALTY = 7, P_TRIM = 8, P_MEDIUM = 15,
             P_ADAPTER_PROTOCOL = 49, P_DEVICE_PROTOCOL = 50, P_DEVICE_TEMPERATURE = 52 };
enum : u32 { PROTO_ATA = 2, PROTO_NVME = 3, DATA_IDENTIFY = 1, DATA_LOGPAGE = 2 };
#define ERROR_MORE_DATA_ 234

// SMART_RCV_DRIVE_DATA buffers (ntdddisk.h, byte packed)
#pragma pack(push, 1)
struct IdeRegs { u8 features, sectorCount, sectorNumber, cylLow, cylHigh, driveHead, command, reserved; };
struct SendCmdIn { u32 bufferSize; IdeRegs regs; u8 driveNumber, reserved[3]; u32 reserved2[4]; u8 buffer[1]; };
struct DriverStatus { u8 driverError, ideError, reserved[2]; u32 reserved2[2]; };
struct SendCmdOut { u32 bufferSize; DriverStatus status; u8 buffer[1]; };
#pragma pack(pop)
static_assert(sizeof(SendCmdIn) == 33 && sizeof(SendCmdOut) == 17, "SENDCMD");

// SCSI_PASS_THROUGH (x64 layout, 56 bytes)
struct ScsiPassThrough {
    u16 Length; u8 ScsiStatus, PathId, TargetId, Lun, CdbLength, SenseInfoLength, DataIn;
    u32 DataTransferLength, TimeOutValue; u64 DataBufferOffset; u32 SenseInfoOffset; u8 Cdb[16];
};
static_assert(sizeof(ScsiPassThrough) == 56 && __builtin_offsetof(ScsiPassThrough, DataBufferOffset) == 24 &&
              __builtin_offsetof(ScsiPassThrough, Cdb) == 36, "SCSI_PASS_THROUGH");
struct SptBuf { ScsiPassThrough spt; u32 filler; u8 sense[32]; u8 data[512]; };

// ---- small wrappers
static bool ioctl(HANDLE h, DWORD code, void* in, DWORD inN, void* out, DWORD outN, DWORD* got = 0) {
    DWORD g = 0; BOOL ok = DeviceIoControl(h, code, in, inN, out, outN, &g, 0);
    if (got) *got = ok ? g : 0;
    return ok != 0;
}
static bool query_prop(HANDLE h, u32 prop, void* out, DWORD n, DWORD* got) {
    u32 q[3] = {prop, 0 /* PropertyStandardQuery */, 0};
    mem_zero(out, n);
    return ioctl(h, IOCTL_STORAGE_QUERY_PROPERTY, q, sizeof q, out, n, got);
}
// A protocol-specific query (NVMe identify and log pages, ATA identify): one buffer holds the request
// (STORAGE_PROPERTY_QUERY without its last field, then STORAGE_PROTOCOL_SPECIFIC_DATA) and the reply.
static bool proto_query(HANDLE h, u32 prop, u32 protocol, u32 dataType, u32 value, u32 sub, u8* out, u32 len) {
    u32 total = 8 + 40 + len;
    u8* b = (u8*)mem_alloc(total);
    if (!b) return false;
    u32* q = (u32*)b; q[0] = prop; q[1] = 0;
    u32* ps = (u32*)(b + 8); ps[0] = protocol; ps[1] = dataType; ps[2] = value; ps[3] = sub; ps[4] = 40; ps[5] = len;
    DWORD got = 0;
    bool ok = ioctl(h, IOCTL_STORAGE_QUERY_PROPERTY, b, total, b, total, &got);
    const u8* d = ok && got >= 48 ? sp_proto_data(b, total, len) : 0;
    if (d) mem_copy(out, d, len);
    mem_free(b);
    return d != 0;
}
static HANDLE open_path(const wchar_t* path, bool rw) {
    return CreateFileW(path, rw ? (GENERIC_READ | GENERIC_WRITE) : 0, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
}
static HANDLE open_disk(int num, bool rw) {
    wchar_t p[32]; WB w(p, 32); w.s(L"\\\\.\\PhysicalDrive").u((u64)num);
    return open_path(p, rw);
}
// ATA command through the disk driver (SMART_RCV_DRIVE_DATA): IDENTIFY DEVICE or a SMART read, 512 bytes.
static bool smart_cmd(HANDLE h, u8 command, u8 features, u8* out) {
    SendCmdIn in; mem_zero(&in, sizeof in);
    in.bufferSize = 512; in.regs.features = features; in.regs.sectorCount = 1; in.regs.sectorNumber = 1;
    in.regs.driveHead = 0xA0; in.regs.command = command;
    if (command == 0xB0) { in.regs.cylLow = 0x4F; in.regs.cylHigh = 0xC2; }
    u8 buf[16 + 512]; mem_zero(buf, sizeof buf);
    if (!ioctl(h, SMART_RCV_DRIVE_DATA, &in, sizeof(SendCmdIn) - 1, buf, sizeof buf)) return false;
    if (((SendCmdOut*)buf)->status.driverError) return false;
    mem_copy(out, buf + 16, 512);
    return true;
}
// The same ATA command wrapped in SCSI's ATA PASS-THROUGH (16), which most USB-to-SATA bridges translate.
static bool sat_cmd(HANDLE h, u8 command, u8 features, u8* out) {
    SptBuf b; mem_zero(&b, sizeof b);
    b.spt.Length = sizeof(ScsiPassThrough); b.spt.CdbLength = 16; b.spt.SenseInfoLength = 32; b.spt.DataIn = 1;
    b.spt.DataTransferLength = 512; b.spt.TimeOutValue = 5;
    b.spt.DataBufferOffset = __builtin_offsetof(SptBuf, data); b.spt.SenseInfoOffset = __builtin_offsetof(SptBuf, sense);
    u8* c = b.spt.Cdb;
    c[0] = 0x85; c[1] = 4 << 1;          // PIO data-in
    c[2] = 0x0E;                         // from the device, in 512-byte blocks, count in the sector count field
    c[4] = features; c[6] = 1;
    if (command == 0xB0) { c[10] = 0x4F; c[12] = 0xC2; }
    c[14] = command;
    if (!ioctl(h, IOCTL_SCSI_PASS_THROUGH, &b, sizeof(ScsiPassThrough), &b, __builtin_offsetof(SptBuf, data) + 512)) return false;
    if (b.spt.ScsiStatus != 0) return false;
    mem_copy(out, b.data, 512);
    return true;
}

// ---- disk interface list (cfgmgr32, loaded when first needed): PCIe link of NVMe drives, USB bridge details
struct DevKey { GUID fmtid; DWORD pid; };
typedef DWORD (WINAPI *CmIfSize_t)(ULONG*, const GUID*, const wchar_t*, ULONG);
typedef DWORD (WINAPI *CmIfList_t)(const GUID*, const wchar_t*, wchar_t*, ULONG, ULONG);
typedef DWORD (WINAPI *CmIfProp_t)(const wchar_t*, const DevKey*, ULONG*, BYTE*, ULONG*, ULONG);
typedef DWORD (WINAPI *CmLocate_t)(DWORD*, const wchar_t*, ULONG);
typedef DWORD (WINAPI *CmParent_t)(DWORD*, DWORD, ULONG);
typedef DWORD (WINAPI *CmNodeProp_t)(DWORD, const DevKey*, ULONG*, BYTE*, ULONG*, ULONG);
static struct { bool tried, ok; CmIfSize_t ifSize; CmIfList_t ifList; CmIfProp_t ifProp; CmLocate_t locate; CmParent_t parent; CmNodeProp_t nodeProp; } CM;
static const GUID kDiskIf = {0x53F56307, 0xB6BF, 0x11D0, {0x94, 0xF2, 0x00, 0xA0, 0xC9, 0x1E, 0xFB, 0x8B}};
static const DevKey kInstanceId = {{0x78C34FC8, 0x104A, 0x4ACA, {0x9E, 0xA4, 0x52, 0x4D, 0x52, 0x99, 0x6E, 0x57}}, 256};
static const DevKey kService = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 6};
static DevKey pci_key(DWORD pid) { DevKey k = {{0x3AB22E31, 0x8264, 0x4B4E, {0x9A, 0xF5, 0xA8, 0xD2, 0xD8, 0xE3, 0x3E, 0x62}}, pid}; return k; }
enum { DEVPROP_UINT32 = 0x07, DEVPROP_STRING = 0x12 };

static bool cm_load() {
    if (CM.tried) return CM.ok;
    CM.tried = true;
    HMODULE m = LoadLibraryExW(L"cfgmgr32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
    CM.ifSize = (CmIfSize_t)GetProcAddress(m, "CM_Get_Device_Interface_List_SizeW");
    CM.ifList = (CmIfList_t)GetProcAddress(m, "CM_Get_Device_Interface_ListW");
    CM.ifProp = (CmIfProp_t)GetProcAddress(m, "CM_Get_Device_Interface_PropertyW");
    CM.locate = (CmLocate_t)GetProcAddress(m, "CM_Locate_DevNodeW");
    CM.parent = (CmParent_t)GetProcAddress(m, "CM_Get_Parent");
    CM.nodeProp = (CmNodeProp_t)GetProcAddress(m, "CM_Get_DevNode_PropertyW");
    CM.ok = CM.ifSize && CM.ifList && CM.ifProp && CM.locate && CM.parent && CM.nodeProp;
    return CM.ok;
}
static bool node_u32(DWORD dn, DWORD pid, int& out) {
    DevKey k = pci_key(pid); ULONG type = 0; u32 v = 0; ULONG sz = sizeof v;
    if (CM.nodeProp(dn, &k, &type, (BYTE*)&v, &sz, 0) != 0 || type != DEVPROP_UINT32 || sz != 4) return false;
    out = (int)v; return true;
}
static bool node_str(DWORD dn, const DevKey& k, wchar_t* out, int cap) {
    ULONG type = 0, sz = (ULONG)(cap * 2);
    out[0] = 0;
    if (CM.nodeProp(dn, &k, &type, (BYTE*)out, &sz, 0) != 0 || type != DEVPROP_STRING) { out[0] = 0; return false; }
    out[cap - 1] = 0; return true;
}
struct DevLink { int num; int gen, width, maxGen, maxWidth; wchar_t parentId[160]; wchar_t service[32]; };
static int cm_disks(DevLink* out, int max) {
    if (!cm_load()) return 0;
    ULONG len = 0;
    if (CM.ifSize(&len, &kDiskIf, 0, 0 /* present devices */) != 0 || len < 2 || len > 262144) return 0;
    wchar_t* list = (wchar_t*)mem_alloc((usize)len * 2 + 4);
    if (!list) return 0;
    int n = 0;
    if (CM.ifList(&kDiskIf, 0, list, len, 0) == 0) {
        for (wchar_t* p = list; *p && n < max && p < list + len; p += wlen(p) + 1) {
            HANDLE h = open_path(p, false);
            if (h == INVALID_HANDLE_VALUE) continue;
            u32 sdn[3] = {0, 0, 0};
            bool ok = ioctl(h, IOCTL_STORAGE_GET_DEVICE_NUMBER, 0, 0, sdn, sizeof sdn);
            CloseHandle(h);
            if (!ok) continue;
            DevLink& L = out[n++]; mem_zero(&L, sizeof L); L.num = (int)sdn[1];
            wchar_t inst[200]; ULONG type = 0, sz = sizeof inst;
            if (CM.ifProp(p, &kInstanceId, &type, (BYTE*)inst, &sz, 0) != 0 || type != DEVPROP_STRING) continue;
            inst[199] = 0;
            DWORD dn = 0, par = 0;
            if (CM.locate(&dn, inst, 0) != 0 || CM.parent(&par, dn, 0) != 0) continue;
            node_u32(par, 9, L.gen); node_u32(par, 10, L.width); node_u32(par, 11, L.maxGen); node_u32(par, 12, L.maxWidth);
            node_str(par, kInstanceId, L.parentId, 160); node_str(par, kService, L.service, 32);
        }
    }
    mem_free(list);
    return n;
}

// ---- worker state
struct DiskPriv {
    bool identDone;                  // identify data read (or not readable on this drive)
    bool satTried, satOk;            // USB: SCSI/ATA translation answered IDENTIFY
    bool threshTried; u8 thresh[512]; bool haveThresh;
    bool havePrev; SpPerf prev; u64 prevTick;
    u64 nextHealth;                  // hard drives are asked once a minute, so the app never keeps one from idling
};
static struct {
    SRWLOCK lock; StorInfo pub;      // published snapshot (guarded by lock)
    HANDLE thread, wake;
    volatile LONG stop, want, rescan, elevated;
    bool started;
    StorInfo cur; DiskPriv priv[SD_MAX];   // worker thread only
    StorDisk nd[SD_MAX]; DiskPriv np[SD_MAX];
} W;

static void publish() {
    AcquireSRWLockExclusive(&W.lock);
    u64 seq = W.pub.seq + 1;
    W.pub = W.cur; W.pub.seq = seq;
    ReleaseSRWLockExclusive(&W.lock);
}

// Identity and media check, cheap enough to run every few seconds: 0 no drive, 1 drive, 2 drive without a medium.
static int disk_probe(HANDLE h, SpDesc& desc, u64& size, u32& bps) {
    u8 buf[2048]; DWORD got = 0;
    if (!query_prop(h, P_DEVICE, buf, sizeof buf, &got) || !sp_device_desc(buf, got, desc)) return 0;
    u8 g[256]; mem_zero(g, sizeof g);
    if (!ioctl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, 0, 0, g, sizeof g, &got) || got < 32) return 2;
    size = sp_rd64(g + 24); bps = sp_rd32(g + 20);
    return size ? 1 : 2;
}

static void apply_ata_id(StorDisk& d, const SpAtaId& a, bool inner) {
    if (inner) { wcopy(d.innerModel, 44, a.model); wcopy(d.innerSerial, 24, a.serial); }
    else { wcopy(d.model, 64, a.model); if (a.serial[0]) wcopy(d.serial, 48, a.serial); if (a.fw[0]) wcopy(d.firmware, 24, a.fw); }
    d.ataId = true;
    d.rpm = a.rpm; d.formFactor = a.formFactor; d.sataMax = a.sataMax; d.sataCur = a.sataCur;
    d.ataWord222 = a.w222; d.ataWord80 = a.w80; d.ncq = a.ncq; d.smartOn = a.smartOn;
    if (d.trim < 0 && a.trim >= 0 && !inner) d.trim = a.trim;
    if (d.wcache < 0 && a.wcOn >= 0) d.wcache = a.wcOn;
}

// Identify data: NVMe Identify Controller, ATA IDENTIFY DEVICE (through Windows, then as administrator
// through the driver), or for a USB enclosure the drive inside through SCSI/ATA translation.
static void disk_identify(HANDLE h, StorDisk& d, DiskPriv& p, bool elevated) {
    p.identDone = true;
    u8* b = (u8*)mem_alloc(4096);
    if (!b) return;
    if (d.bus == BUS_NVME || d.bus == BUS_RAID) {
        SpNvmeId id;
        if (proto_query(h, P_ADAPTER_PROTOCOL, PROTO_NVME, DATA_IDENTIFY, 1 /* CNS: controller */, 0, b, 4096) && sp_nvme_identify(b, id)) {
            d.nvmeId = true;
            wcopy(d.model, 64, id.model); if (id.serial[0]) wcopy(d.serial, 48, id.serial); if (id.fw[0]) wcopy(d.firmware, 24, id.fw);
            d.pciVid = id.vid; d.pciSsvid = id.ssvid; d.nvmeVer = id.ver; d.nsCount = id.nn; d.nvmCap = id.cap;
            d.wcTempC = sp_kelvin_ok(id.wcK) ? id.wcK - 273 : 0; d.ccTempC = sp_kelvin_ok(id.ccK) ? id.ccK - 273 : 0;
        }
    }
    if (!d.nvmeId && (d.bus == BUS_SATA || d.bus == BUS_ATA || d.bus == BUS_RAID)) {
        SpAtaId a; bool ok = proto_query(h, P_DEVICE_PROTOCOL, PROTO_ATA, DATA_IDENTIFY, 0, 0, b, 512) && sp_ata_identify(b, a);
        if (!ok && elevated) {
            HANDLE hw = open_disk(d.num, true);
            if (hw != INVALID_HANDLE_VALUE) { ok = smart_cmd(hw, 0xEC, 0, b) && sp_ata_identify(b, a); CloseHandle(hw); }
        }
        if (ok) apply_ata_id(d, a, false);
    }
    if (d.bus == BUS_USB && elevated && !p.satTried) {
        p.satTried = true;
        HANDLE hw = open_disk(d.num, true);
        if (hw != INVALID_HANDLE_VALUE) {
            SpAtaId a;
            p.satOk = sat_cmd(hw, 0xEC, 0, b) && sp_ata_identify(b, a);
            if (p.satOk) apply_ata_id(d, a, true);
            CloseHandle(hw);
        }
    }
    mem_free(b);
}

// Everything that doesn't change while the drive stays connected.
static bool disk_discover(int num, HANDLE h, const SpDesc& desc, u64 size, u32 bps, StorDisk& d, DiskPriv& p, bool elevated) {
    mem_zero(&d, sizeof d); mem_zero(&p, sizeof p);
    d.num = num; d.bus = desc.bus; d.removableMedia = desc.removable; d.size = size;
    sp_model(desc, d.model, 64); wcopy(d.vendor, 24, desc.vendor); wcopy(d.serial, 48, desc.serial); wcopy(d.firmware, 24, desc.rev);
    d.sig = sp_sig(d.model, d.serial, size);
    d.external = sp_bus_external(d.bus);
    d.seekPenalty = d.trim = d.wcache = d.ncq = d.smartOn = d.partStyle = -1;
    d.life = -1; d.powerOnHours = d.powerCycles = d.unsafeShutdowns = d.mediaErrors = d.errLog = -1;
    d.realloc = d.pending = d.uncorrectable = d.crcErrors = -1;
    u8 b[64]; DWORD got = 0;
    d.logSector = d.physSector = bps;
    if (query_prop(h, P_ALIGNMENT, b, 32, &got) && got >= 24) {
        u32 l = sp_rd32(b + 16), ph = sp_rd32(b + 20);
        if (l >= 512 && l <= 65536) d.logSector = l;
        if (ph >= d.logSector && ph <= 1048576) d.physSector = ph;
    }
    if (query_prop(h, P_SEEK_PENALTY, b, 12, &got) && got >= 9) d.seekPenalty = b[8] ? 1 : 0;
    if (query_prop(h, P_TRIM, b, 12, &got) && got >= 9) d.trim = b[8] ? 1 : 0;
    if (query_prop(h, P_WRITE_CACHE, b, 32, &got) && got >= 16) { u32 e = sp_rd32(b + 12); d.wcache = e == 2 ? 1 : e == 1 ? 0 : -1; }
    if (query_prop(h, P_MEDIUM, b, 12, &got) && got >= 12) { u32 m = sp_rd32(b + 8); d.medium = m >= 1 && m <= 7 ? (int)m : 0; }
    mem_zero(b, 8);
    if (ioctl(h, IOCTL_STORAGE_GET_HOTPLUG_INFO, 0, 0, b, 8, &got) && got >= 8) d.hotplug = b[6] != 0;
    const u32 LAY = 48 + 128 * 144;
    u8* lay = (u8*)mem_alloc(LAY);
    if (lay) {
        if (ioctl(h, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, 0, 0, lay, LAY, &got)) d.partN = sp_layout(lay, got, d.partStyle, d.part, SP_MAX, d.partTotal);
        mem_free(lay);
    }
    // Identify a spun-down hard drive later, when Windows has woken it anyway.
    BOOL on = TRUE;
    if (d.seekPenalty == 1 && GetDevicePowerState(h, &on) && !on) d.asleep = true;
    else disk_identify(h, d, p, elevated);
    return true;
}

static i64 sat_i64(u64 v) { return v > 0x7FFFFFFFFFFFFFFFull ? 0x7FFFFFFFFFFFFFFFll : (i64)v; }

// Health and temperature: NVMe health log, SMART attributes, Windows' temperature property.
static void disk_health(StorDisk& d, DiskPriv& p, bool elevated) {
    HANDLE h = open_disk(d.num, false);
    if (h == INVALID_HANDLE_VALUE) return;
    BOOL on = TRUE;
    d.asleep = !sp_is_ssd(d) && GetDevicePowerState(h, &on) && !on;   // a sleeping hard drive is left asleep
    if (d.asleep) { CloseHandle(h); return; }
    if (!p.identDone) disk_identify(h, d, p, elevated);
    DWORD got = 0;
    u8 t[24 + 16 * 30];   // room for every sensor a drive might list; the first ST_SENS are kept
    d.tempOk = false; d.sensN = 0;
    if (query_prop(h, P_DEVICE_TEMPERATURE, t, sizeof t, &got) && got >= 24 && sp_rd32(t + 4) >= 24) {
        int crit = (short)sp_rd16(t + 8), warn = (short)sp_rd16(t + 10), cnt = sp_rd16(t + 12);
        for (int i = 0; i < cnt && i < ST_SENS && (u32)(24 + 16 * (i + 1)) <= got; i++) {
            int c = (short)sp_rd16(t + 24 + 16 * i + 2);
            if (c > 0 && c < 150) d.sensC[d.sensN++] = c;
        }
        if (d.sensN) { d.tempOk = true; d.tempC = d.sensC[0]; }
        if (warn > 0 && warn < 150) d.tempWarnC = warn;
        if (crit > 0 && crit < 150) d.tempCritC = crit;
    }
    u8* v = (u8*)mem_alloc(1024);
    if (!v) { CloseHandle(h); return; }
    if (d.nvmeId || d.bus == BUS_NVME) {
        SpNvmeHealth hl;
        if (proto_query(h, P_DEVICE_PROTOCOL, PROTO_NVME, DATA_LOGPAGE, 2 /* SMART / health */, 0, v, 512)) {
            sp_nvme_health(v, hl);
            d.healthSrc = SHS_NVME;
            d.health = sp_nvme_verdict(hl, d.healthWhy, 200);
            d.critWarn = hl.critWarn; d.spare = hl.spare; d.spareThresh = hl.spareThresh; d.pctUsed = hl.pctUsed;
            d.life = 100 - (hl.pctUsed > 100 ? 100 : hl.pctUsed); d.lifeEstimate = false;
            d.powerOnHours = sat_i64(hl.poh); d.powerCycles = sat_i64(hl.powerCycles); d.unsafeShutdowns = sat_i64(hl.unsafe);
            d.mediaErrors = sat_i64(hl.mediaErr); d.errLog = sat_i64(hl.errLog);
            d.bytesRead = sp_nvme_units_bytes(hl.unitsRead); d.bytesWritten = sp_nvme_units_bytes(hl.unitsWritten); d.rwOk = true;
            d.warnTempMin = hl.warnMin; d.critTempMin = hl.critMin;
            int ns = 0, sc[ST_SENS];
            for (int i = 0; i < 8 && ns < ST_SENS; i++) if (sp_kelvin_ok(hl.sensK[i])) sc[ns++] = hl.sensK[i] - 273;
            if (sp_kelvin_ok(hl.tempK)) { d.tempOk = true; d.tempC = hl.tempK - 273; }
            if (ns) { d.sensN = ns; for (int i = 0; i < ns; i++) d.sensC[i] = sc[i]; }
        }
        if (!d.tempWarnC && d.wcTempC) d.tempWarnC = d.wcTempC;
        if (!d.tempCritC && d.ccTempC) d.tempCritC = d.ccTempC;
    } else if (d.bus == BUS_SATA || d.bus == BUS_ATA || (d.bus == BUS_RAID && d.ataId) || (d.bus == BUS_USB && p.satOk)) {
        // ATA SMART layout only: SAS and SCSI drives keep different data behind the same request
        bool got512 = false;
        u8 pf[516];
        d.predictFail = d.predictOk = false;
        if (d.bus != BUS_USB) {   // Windows' own copy: works without administrator rights, includes the drive's verdict
            mem_zero(pf, sizeof pf);
            if (ioctl(h, IOCTL_STORAGE_PREDICT_FAILURE, 0, 0, pf, sizeof pf, &got) && got >= sizeof pf) {
                d.predictOk = true; d.predictFail = sp_rd32(pf) != 0; mem_copy(v, pf + 4, 512); got512 = true;
            }
        }
        if (elevated && (!got512 || !p.threshTried || d.bus == BUS_USB)) {
            HANDLE hw = open_disk(d.num, true);
            if (hw != INVALID_HANDLE_VALUE) {
                bool usb = d.bus == BUS_USB;
                if (!got512 || usb) got512 = usb ? sat_cmd(hw, 0xB0, 0xD0, v) : smart_cmd(hw, 0xB0, 0xD0, v);
                if (!p.threshTried) { p.threshTried = true; p.haveThresh = usb ? sat_cmd(hw, 0xB0, 0xD1, p.thresh) : smart_cmd(hw, 0xB0, 0xD1, p.thresh); }
                CloseHandle(hw);
            }
        }
        d.attrN = got512 ? sp_smart_attrs(v, p.haveThresh ? p.thresh : 0, d.attr, SA_MAX) : 0;
        d.haveThresh = p.haveThresh;
        if (d.attrN || d.predictFail) {
            bool ssd = sp_is_ssd(d);
            d.healthSrc = SHS_SMART;
            if (!d.tempOk) { int c = sp_ata_temp(d.attr, d.attrN); if (c > 0) { d.tempOk = true; d.tempC = c; } }
            d.life = ssd ? sp_ata_life(d.attr, d.attrN, &d.lifeAttr) : -1; d.lifeEstimate = d.life >= 0;
            const StorAttr* a9 = sp_attr(d.attr, d.attrN, 9);
            d.powerOnHours = a9 ? (i64)(a9->raw[0] | (a9->raw[1] << 8) | (a9->raw[2] << 16)) : -1;
            d.powerCycles = sp_attr_count(d.attr, d.attrN, 12);
            d.realloc = sp_attr_count(d.attr, d.attrN, 5); d.pending = sp_attr_count(d.attr, d.attrN, 197);
            d.uncorrectable = sp_attr_count(d.attr, d.attrN, 198); d.crcErrors = sp_attr_count(d.attr, d.attrN, 199);
            d.health = sp_ata_verdict(d.attr, d.attrN, d.haveThresh, d.predictFail, d.life, d.healthWhy, 200);
        }
    }
    d.moreAsAdmin = !elevated && (d.bus == BUS_USB || ((d.bus == BUS_SATA || d.bus == BUS_ATA || d.bus == BUS_RAID) && !d.nvmeId && (!d.ataId || !d.haveThresh)));
    mem_free(v);
    CloseHandle(h);
}

static void disk_perf(StorDisk& d, DiskPriv& p, u64 now) {
    HANDLE h = open_disk(d.num, false);
    if (h == INVALID_HANDLE_VALUE) { d.perfOk = false; return; }
    u8 b[88]; DWORD got = 0; mem_zero(b, sizeof b);
    bool ok = ioctl(h, IOCTL_DISK_PERFORMANCE, 0, 0, b, sizeof b, &got);
    CloseHandle(h);
    SpPerf cur;
    if (!ok || !sp_perf_parse(b, got, cur)) { d.perfOk = false; p.havePrev = false; return; }
    if (p.havePrev && now - p.prevTick < 5000) {   // after a pause, start over rather than average across it
        SpRates r;
        if (sp_perf_rates(p.prev, cur, r)) {
            d.perfOk = true; d.rdBps = r.rdBps; d.wrBps = r.wrBps; d.rdIops = r.rdIops; d.wrIops = r.wrIops;
            d.activePct = r.activePct; d.respMs = r.respMs;
            if (d.histN == SH_HIST) { for (int i = 1; i < SH_HIST; i++) { d.histR[i - 1] = d.histR[i]; d.histW[i - 1] = d.histW[i]; } d.histN--; }
            d.histR[d.histN] = (float)r.rdBps; d.histW[d.histN] = (float)r.wrBps; d.histN++;
        }
    }
    d.queue = cur.queue; p.prev = cur; p.havePrev = true; p.prevTick = now;
}

// full: also ask each volume which disks it lives on (after a device change, or when letters came or went);
// otherwise that comes from the last scan, so volumes aren't opened every few seconds.
static void scan_volumes(bool full) {
    StorInfo& S = W.cur;
    static StorVol prev[SV_MAX]; static int prevN; static DWORD prevMask;
    wchar_t win[MAX_PATH]; win[0] = 0;
    GetSystemWindowsDirectoryW(win, MAX_PATH);
    wchar_t winL = (win[0] >= 'a' && win[0] <= 'z') ? (wchar_t)(win[0] - 32) : win[0];
    DWORD mask = GetLogicalDrives();
    if (mask != prevMask) full = true;
    for (int k = 0; k < S.volN; k++) prev[k] = S.vol[k];
    prevN = S.volN; prevMask = mask;
    int n = 0;
    for (int i = 0; i < 26 && n < SV_MAX; i++) {
        if (!(mask >> i & 1)) continue;
        wchar_t letter = (wchar_t)('A' + i);
        wchar_t root[4] = {letter, ':', '\\', 0};
        UINT t = GetDriveTypeW(root);
        if (t != DRIVE_FIXED && t != DRIVE_REMOVABLE) continue;   // network shares, optical drives, RAM disks
        if (t == DRIVE_REMOVABLE && i < 2) continue;              // A: and B: are floppy drives: asking would make them seek
        StorVol& o = S.vol[n]; mem_zero(&o, sizeof o); o.letter = letter;
        const StorVol* known = 0;
        for (int k = 0; k < prevN && !full; k++) if (prev[k].letter == letter) known = &prev[k];
        if (known) { o.diskN = known->diskN; for (int k = 0; k < 4; k++) { o.disk[k] = known->disk[k]; o.diskOff[k] = known->diskOff[k]; } }
        wchar_t dev[8] = {'\\', '\\', '.', '\\', letter, ':', 0};
        HANDLE h = known ? INVALID_HANDLE_VALUE : open_path(dev, false);
        if (h != INVALID_HANDLE_VALUE) {
            u8 e[8 + 24 * 4]; mem_zero(e, sizeof e); DWORD got = 0;
            BOOL ok = DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, 0, 0, e, sizeof e, &got, 0);
            if (ok || GetLastError() == ERROR_MORE_DATA_) {
                u32 cnt = sp_rd32(e);
                for (u32 k = 0; k < cnt && k < 4; k++) { o.disk[k] = (int)sp_rd32(e + 8 + 24 * k); o.diskOff[k] = sp_rd64(e + 8 + 24 * k + 8); o.diskN++; }
            }
            CloseHandle(h);
        }
        wchar_t label[64], fs[32]; DWORD serial = 0, maxc = 0, flags = 0; label[0] = fs[0] = 0;
        o.readable = GetVolumeInformationW(root, label, 64, &serial, &maxc, &flags, fs, 32) != 0;
        if (o.readable) {
            wcopy(o.label, 34, label); wcopy(o.fs, 16, fs); o.serial = serial;
            ULONGLONG avail = 0, total = 0, tfree = 0;
            if (GetDiskFreeSpaceExW(root, &avail, &total, &tfree)) { o.total = total; o.free = avail; }
        } else if (!o.diskN) continue;   // nothing there: an empty card reader slot
        o.windows = letter == winL;
        n++;
    }
    S.volN = n;
    for (int k = 0; k < S.diskN; k++) {   // drive letters for the partitions they live on
        StorDisk& d = S.disk[k];
        for (int j = 0; j < d.partN; j++) {
            d.part[j].letter = 0;
            for (int v = 0; v < n && !d.part[j].letter; v++)
                for (int x = 0; x < S.vol[v].diskN; x++)
                    if (S.vol[v].disk[x] == d.num && S.vol[v].diskOff[x] == d.part[j].offset) { d.part[j].letter = S.vol[v].letter; break; }
        }
    }
}

// Finds added, removed and replaced drives. Drives already known keep their state.
static void scan_disks(bool elevated) {
    StorInfo& S = W.cur;
    int n = 0, empty = 0, miss = 0; bool added = false;
    for (int num = 0; num < 64 && n < SD_MAX && miss < 16; num++) {
        HANDLE h = open_disk(num, false);
        if (h == INVALID_HANDLE_VALUE) { miss++; continue; }
        miss = 0;
        SpDesc desc; u64 size = 0; u32 bps = 512;
        int r = disk_probe(h, desc, size, bps);
        if (r == 2) empty++;
        if (r != 1) { CloseHandle(h); continue; }
        wchar_t model[64]; sp_model(desc, model, 64);
        u32 sig = sp_sig(model, desc.serial, size);
        int old = -1;
        for (int k = 0; k < S.diskN; k++) if (S.disk[k].num == num && S.disk[k].sig == sig) { old = k; break; }
        if (old >= 0) { W.nd[n] = S.disk[old]; W.np[n] = W.priv[old]; n++; }
        else if (disk_discover(num, h, desc, size, bps, W.nd[n], W.np[n], elevated)) { n++; added = true; }
        CloseHandle(h);
    }
    if (added) {   // PCIe link and USB details come from the device tree
        DevLink* links = (DevLink*)mem_alloc(sizeof(DevLink) * 32);
        int ln = links ? cm_disks(links, 32) : 0;
        for (int k = 0; k < n; k++) for (int j = 0; j < ln; j++) {
            if (links[j].num != W.nd[k].num) continue;
            StorDisk& d = W.nd[k];
            if (d.bus == BUS_NVME || d.nvmeId) { d.pcieGen = links[j].gen; d.pcieWidth = links[j].width; d.pcieMaxGen = links[j].maxGen; d.pcieMaxWidth = links[j].maxWidth; }
            if (d.bus == BUS_USB) { sp_usb_ids(links[j].parentId, d.usbBridge, 16); d.uas = wstarts_ci(links[j].service, L"UASPStor"); }
        }
        mem_free(links);
    }
    for (int k = 0; k < n; k++) { S.disk[k] = W.nd[k]; W.priv[k] = W.np[k]; }
    S.diskN = n; S.emptySlots = empty;
}

static DWORD WINAPI worker(void*) {
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, 0);   // an empty card reader must not raise "insert a disk"
    bool elevated = W.elevated != 0;
    W.cur.elevated = elevated;
    scan_disks(elevated); scan_volumes(true);
    u64 t0 = GetTickCount64();
    for (int k = 0; k < W.cur.diskN; k++) { disk_health(W.cur.disk[k], W.priv[k], elevated); W.priv[k].nextHealth = sp_is_ssd(W.cur.disk[k]) ? 0 : t0 + 60000; }
    W.cur.state = SST_OK;
    publish();
    u64 now = GetTickCount64(), nextScan = now + 3000, nextHealth = now + 5000, nextPerf = now;
    u64 scanGap = 3000;   // the drive list: every 3 s, stretching to 24 s while nothing changes (a plugged drive also wakes us through WM_DEVICECHANGE)
    u64 nextVol = now + 3000;   // volumes' free space keeps its 3 s pace
    while (!W.stop) {
        now = GetTickCount64();
        if (W.want) {
            bool changed = false;
            bool req = __atomic_exchange_n(&W.rescan, 0, __ATOMIC_ACQ_REL) != 0;
            if (req || now >= nextScan) {
                int before = W.cur.diskN; u32 sigs = 0;
                for (int k = 0; k < before; k++) sigs = sigs * 31 + W.cur.disk[k].sig;
                scan_disks(elevated);
                u32 after = 0; for (int k = 0; k < W.cur.diskN; k++) after = after * 31 + W.cur.disk[k].sig;
                scan_volumes(req || after != sigs || W.cur.diskN != before);
                bool moved = after != sigs || W.cur.diskN != before;
                if (moved) nextHealth = now;   // read a new drive right away
                scanGap = moved || req ? 3000 : (scanGap * 2 > 24000 ? 24000 : scanGap * 2);
                nextScan = now + scanGap; nextVol = now + 3000; changed = true;
            } else if (now >= nextVol) { scan_volumes(false); nextVol = now + 3000; changed = true; }
            if (now >= nextHealth) {
                for (int k = 0; k < W.cur.diskN && !W.stop; k++) {
                    StorDisk& d = W.cur.disk[k]; DiskPriv& p = W.priv[k];
                    if (now < p.nextHealth) continue;
                    disk_health(d, p, elevated);
                    p.nextHealth = sp_is_ssd(d) ? 0 : now + 60000;
                }
                nextHealth = now + 5000; changed = true;
            }
            if (now >= nextPerf) { for (int k = 0; k < W.cur.diskN; k++) disk_perf(W.cur.disk[k], W.priv[k], now); nextPerf = now + 1000; changed = true; }
            if (changed) publish();
            now = GetTickCount64();
            u64 next = nextPerf < nextScan ? nextPerf : nextScan; if (nextHealth < next) next = nextHealth; if (nextVol < next) next = nextVol;
            u64 wait = next > now ? next - now : 0;
            WaitForSingleObject(W.wake, (DWORD)(wait > 1000 ? 1000 : wait));
        } else {
            WaitForSingleObject(W.wake, 60000);
            now = GetTickCount64(); nextScan = nextHealth = nextPerf = nextVol = now; scanGap = 3000;   // shown again: everything fresh
            for (int k = 0; k < W.cur.diskN; k++) if (W.priv[k].nextHealth > now + 5000) W.priv[k].nextHealth = now + 5000;
        }
    }
    return 0;
}

void storage_poll(bool want, bool elevated) {
    LONG was = W.want; W.want = want ? 1 : 0;
    if (want && !W.started) {
        W.started = true; W.elevated = elevated ? 1 : 0;
        InitializeSRWLock(&W.lock);
        W.pub.state = SST_STARTING;
        W.wake = CreateEventW(0, FALSE, FALSE, 0);
        DWORD id = 0;
        W.thread = W.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
        if (!W.thread) { W.pub.state = SST_FAILED; W.pub.seq = 1; return; }
        SetThreadPriority(W.thread, THREAD_PRIORITY_BELOW_NORMAL);
    } else if (want && !was && W.wake) SetEvent(W.wake);
}
bool storage_get(StorInfo& out) {
    if (!W.started) return false;
    AcquireSRWLockExclusive(&W.lock);
    bool newer = W.pub.seq != out.seq;
    if (newer) out = W.pub;
    ReleaseSRWLockExclusive(&W.lock);
    return newer;
}
void storage_rescan() {
    if (!W.started) return;
    __atomic_store_n(&W.rescan, 1, __ATOMIC_RELEASE);
    if (W.wake) SetEvent(W.wake);
}
void storage_stop() {
    if (!W.started) return;
    W.stop = 1;
    if (W.wake) SetEvent(W.wake);
    if (W.thread) { WaitForSingleObject(W.thread, 3000); CloseHandle(W.thread); W.thread = 0; }
}
