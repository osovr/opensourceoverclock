// Decoding for what Windows and the drives themselves report about storage. Pure functions, no Windows calls,
// so they can be tested anywhere. Layouts: Windows SDK winioctl.h (storage descriptors, protocol-specific
// queries, partitions, DISK_PERFORMANCE), NVM Express base specification (Identify Controller, SMART / Health
// Information log), ATA/ATAPI Command Set (IDENTIFY DEVICE words) and SFF-8035 (SMART attribute table).
#pragma once
#include "util.h"
#include "storage.h"

enum { BUS_SCSI = 1, BUS_ATAPI, BUS_ATA, BUS_1394, BUS_SSA, BUS_FIBRE, BUS_USB, BUS_RAID, BUS_ISCSI, BUS_SAS, BUS_SATA,
       BUS_SD, BUS_MMC, BUS_VIRTUAL, BUS_FBVIRTUAL, BUS_SPACES, BUS_NVME, BUS_SCM, BUS_UFS, BUS_NVMEOF };

inline u16 sp_rd16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }
inline u32 sp_rd32(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
inline u64 sp_rd64(const u8* p) { return (u64)sp_rd32(p) | ((u64)sp_rd32(p + 4) << 32); }
inline u64 sp_rd128(const u8* p) { for (int i = 8; i < 16; i++) if (p[i]) return ~0ull; return sp_rd64(p); }   // saturates

// ASCII text field to a wide string: printable characters only, spaces trimmed and collapsed.
// swap: ATA identify strings hold two characters per 16-bit word, the first in the high byte.
inline void sp_ascii(const u8* p, int n, wchar_t* out, int cap, bool swap = false) {
    int k = 0;
    for (int i = 0; i < n && k < cap - 1; i++) {
        u8 c = swap ? p[i ^ 1] : p[i];
        if (!swap && c == 0) break;
        out[k++] = (c > 0x20 && c < 0x7F) ? (wchar_t)c : ' ';
    }
    out[k] = 0;
    wcollapse_spaces(out); wtrim(out);
}

inline const wchar_t* sp_bus_name(int b) {
    switch (b) {
    case BUS_SCSI: return L"SCSI";        case BUS_ATAPI: return L"ATAPI";      case BUS_ATA: return L"ATA";
    case BUS_1394: return L"FireWire";    case BUS_SSA: return L"SSA";          case BUS_FIBRE: return L"Fibre Channel";
    case BUS_USB: return L"USB";          case BUS_RAID: return L"RAID";        case BUS_ISCSI: return L"iSCSI";
    case BUS_SAS: return L"SAS";          case BUS_SATA: return L"SATA";        case BUS_SD: return L"SD card";
    case BUS_MMC: return L"MMC";          case BUS_VIRTUAL: return L"Virtual";  case BUS_FBVIRTUAL: return L"Virtual (file-backed)";
    case BUS_SPACES: return L"Storage Spaces"; case BUS_NVME: return L"NVMe";   case BUS_SCM: return L"Storage-class memory";
    case BUS_UFS: return L"UFS";          case BUS_NVMEOF: return L"NVMe over Fabrics";
    default: return L"Unknown";
    }
}
// Buses that mean the drive sits outside the PC (or can be pulled out while it runs).
inline bool sp_bus_external(int b) { return b == BUS_USB || b == BUS_1394 || b == BUS_SD || b == BUS_MMC; }

// Some USB bridges hand Windows the serial number as hex text ("5758..." for "WX..."). Decoded only when
// it is long, all hex, and turns into plain letters and digits, so a real hex serial is left alone.
inline void sp_unhex_serial(wchar_t* s) {
    int n = wlen(s);
    if (n < 16 || n % 2 || n > 94) return;
    wchar_t out[48]; int alnum = 0;
    for (int i = 0; i < n; i += 2) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            wchar_t c = s[i + k]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return;
            v = v * 16 + d;
        }
        bool an = (v >= '0' && v <= '9') || (v >= 'A' && v <= 'Z') || (v >= 'a' && v <= 'z');
        if (!an && v != ' ' && v != '-' && v != '_' && v != '.') return;
        alnum += an; out[i / 2] = (wchar_t)v;
    }
    out[n / 2] = 0;
    if (alnum * 10 < (n / 2) * 8) return;
    wtrim(out); wcopy(s, n + 1, out);
}

// ---- STORAGE_DEVICE_DESCRIPTOR (StorageDeviceProperty)
// Version, Size, DeviceType @8, DeviceTypeModifier @9, RemovableMedia @10, CommandQueueing @11,
// VendorIdOffset @12, ProductIdOffset @16, ProductRevisionOffset @20, SerialNumberOffset @24, BusType @28.
struct SpDesc { wchar_t vendor[24], product[64], rev[24], serial[48]; int bus; bool removable; u8 devType; };
inline bool sp_device_desc(const u8* b, u32 n, SpDesc& d) {
    mem_zero(&d, sizeof d);
    if (n < 36) return false;
    u32 size = sp_rd32(b + 4);
    if (size < 36) return false;
    if (size < n) n = size;
    d.devType = b[8]; d.removable = b[10] != 0; d.bus = (int)sp_rd32(b + 28);
    auto str = [&](u32 off, wchar_t* out, int cap) { if (off >= 36 && off < n) sp_ascii(b + off, (int)(n - off), out, cap); };
    str(sp_rd32(b + 12), d.vendor, 24); str(sp_rd32(b + 16), d.product, 64);
    str(sp_rd32(b + 20), d.rev, 24); str(sp_rd32(b + 24), d.serial, 48);
    if (weq(d.vendor, L"ATA") || weq(d.vendor, L"NVMe")) d.vendor[0] = 0;   // the bus, not a maker
    sp_unhex_serial(d.serial);
    return true;
}
// Model as people know it: "WD" + "Elements 25A2", unless the product name already starts with the vendor.
inline void sp_model(const SpDesc& d, wchar_t* out, int cap) {
    WB w(out, cap);
    if (d.vendor[0] && !wstarts_ci(d.product, d.vendor)) w.s(d.vendor).c(' ');
    w.s(d.product);
    wtrim(out);
}

// ---- protocol-specific queries (StorageAdapter/DeviceProtocolSpecificProperty)
// The reply starts with STORAGE_PROTOCOL_DATA_DESCRIPTOR: Version and Size (both 48), then the 40-byte
// STORAGE_PROTOCOL_SPECIFIC_DATA, whose ProtocolDataOffset (@16) counts from its own start. Returns the data,
// or 0 when the driver didn't return what was asked for.
inline const u8* sp_proto_data(const u8* b, u32 n, u32 want) {
    if (n < 48 || sp_rd32(b) != 48 || sp_rd32(b + 4) != 48) return 0;
    u32 off = sp_rd32(b + 8 + 16), len = sp_rd32(b + 8 + 20);
    if (off < 40 || len < want || (u64)8 + off + want > n) return 0;
    return b + 8 + off;
}

// ---- NVMe Identify Controller (4096 bytes)
struct SpNvmeId { wchar_t model[44], serial[24], fw[12]; u16 vid, ssvid; u32 ver, nn; int wcK, ccK; u64 cap; };
inline bool sp_nvme_identify(const u8* d, SpNvmeId& o) {
    mem_zero(&o, sizeof o);
    o.vid = sp_rd16(d); o.ssvid = sp_rd16(d + 2);
    sp_ascii(d + 4, 20, o.serial, 24); sp_ascii(d + 24, 40, o.model, 44); sp_ascii(d + 64, 8, o.fw, 12);
    o.ver = sp_rd32(d + 80);
    o.wcK = sp_rd16(d + 266); o.ccK = sp_rd16(d + 268);   // warning and critical composite temperature, kelvin
    o.cap = sp_rd128(d + 280);                            // total NVM capacity, bytes
    o.nn = sp_rd32(d + 516);                              // number of namespaces
    return o.model[0] != 0;
}
inline void sp_nvme_version(WB& w, u32 ver) {   // 0x00010400 -> "1.4", 0x00020000 -> "2.0"
    w.u(ver >> 16).c('.').u((ver >> 8) & 0xFF);
    if (ver & 0xFF) w.c('.').u(ver & 0xFF);
}

// ---- NVMe SMART / Health Information log (log page 2, 512 bytes)
struct SpNvmeHealth {
    u8 critWarn, spare, spareThresh, pctUsed; int tempK;
    u64 unitsRead, unitsWritten, hostReads, hostWrites, busyMin, powerCycles, poh, unsafe, mediaErr, errLog;
    u32 warnMin, critMin; int sensK[8];
};
inline void sp_nvme_health(const u8* d, SpNvmeHealth& h) {
    mem_zero(&h, sizeof h);
    h.critWarn = d[0]; h.tempK = d[1] | (d[2] << 8); h.spare = d[3]; h.spareThresh = d[4]; h.pctUsed = d[5];
    h.unitsRead = sp_rd128(d + 32); h.unitsWritten = sp_rd128(d + 48);
    h.hostReads = sp_rd128(d + 64); h.hostWrites = sp_rd128(d + 80); h.busyMin = sp_rd128(d + 96);
    h.powerCycles = sp_rd128(d + 112); h.poh = sp_rd128(d + 128); h.unsafe = sp_rd128(d + 144);
    h.mediaErr = sp_rd128(d + 160); h.errLog = sp_rd128(d + 176);
    h.warnMin = sp_rd32(d + 192); h.critMin = sp_rd32(d + 196);
    for (int i = 0; i < 8; i++) h.sensK[i] = sp_rd16(d + 200 + 2 * i);
}
// Data units count thousands of 512-byte blocks.
inline u64 sp_nvme_units_bytes(u64 units) { return units > ~0ull / 512000 ? ~0ull : units * 512000; }
inline bool sp_kelvin_ok(int k) { return k > 273 && k < 273 + 150; }

// ---- ATA IDENTIFY DEVICE (512 bytes, 256 little-endian words)
struct SpAtaId {
    wchar_t model[44], serial[24], fw[12];
    u64 sectors; u32 logSector, physSector;
    int rpm, formFactor, sataMax, sataCur; u16 w222, w80;
    int trim, ncq, smartSup, smartOn, wcSup, wcOn;       // 1 yes, 0 no, -1 not reported
};
inline int sp_msb(u32 v) { for (int b = 31; b >= 0; b--) if (v >> b & 1) return b; return -1; }
inline bool sp_ata_identify(const u8* d, SpAtaId& o) {
    mem_zero(&o, sizeof o);
    auto w = [&](int i) { return (u32)sp_rd16(d + 2 * i); };
    if (w(0) & 0x8000) return false;                      // a packet (ATAPI) device, not a disk
    sp_ascii(d + 20, 20, o.serial, 24, true); sp_ascii(d + 46, 8, o.fw, 12, true); sp_ascii(d + 54, 40, o.model, 44, true);
    if (!o.model[0]) return false;
    bool w83ok = (w(83) & 0xC000) == 0x4000, w87ok = (w(87) & 0xC000) == 0x4000;
    u64 s28 = w(60) | (w(61) << 16), s48 = (u64)w(100) | ((u64)w(101) << 16) | ((u64)w(102) << 32) | ((u64)w(103) << 48);
    o.sectors = (w83ok && (w(83) & 0x0400) && s48) ? s48 : s28;
    o.logSector = o.physSector = 512;
    u32 w106 = w(106);
    if ((w106 & 0xC000) == 0x4000) {
        if (w106 & 0x1000) { u32 words = w(117) | (w(118) << 16); if (words >= 256 && words <= 32768) o.logSector = words * 2; }
        o.physSector = (w106 & 0x2000) ? o.logSector << (w106 & 0xF) : o.logSector;
    }
    u32 r = w(217); o.rpm = r == 1 ? 1 : (r >= 0x401 && r <= 0xFFFE) ? (int)r : 0;
    o.formFactor = (int)(w(168) & 0xF);
    u32 w76 = w(76), w77 = w(77);
    o.ncq = -1;
    if (w76 && w76 != 0xFFFF && !(w76 & 1)) { o.sataMax = imax(0, sp_msb(w76 & 0xFE)); o.ncq = (w76 >> 8) & 1; }
    if (w77 && w77 != 0xFFFF && !(w77 & 1)) o.sataCur = (int)((w77 >> 1) & 7);
    o.w222 = (u16)w(222); o.w80 = (u16)(w(80) == 0xFFFF ? 0 : w(80));
    o.trim = w(169) == 0xFFFF ? -1 : (int)(w(169) & 1);
    o.smartSup = w83ok ? (int)(w(82) & 1) : -1;
    o.smartOn = w87ok ? (int)(w(85) & 1) : -1;
    o.wcSup = w83ok ? (int)((w(82) >> 5) & 1) : -1;
    o.wcOn = w87ok ? (int)((w(85) >> 5) & 1) : -1;
    return true;
}
inline const wchar_t* sp_sata_speed(int g) { return g == 1 ? L"1.5 Gb/s" : g == 2 ? L"3.0 Gb/s" : g == 3 ? L"6.0 Gb/s" : g > 3 ? L"faster than 6.0 Gb/s" : 0; }
inline const wchar_t* sp_sata_version(u16 w222) {   // only for a serial transport (bits 12-15 = 1)
    if (w222 == 0 || w222 == 0xFFFF || (w222 >> 12) != 1) return 0;
    switch (sp_msb(w222 & 0x0FFF)) {
    case 10: return L"SATA 3.5"; case 9: return L"SATA 3.4"; case 8: return L"SATA 3.3"; case 7: return L"SATA 3.2";
    case 6: return L"SATA 3.1"; case 5: return L"SATA 3.0"; case 4: return L"SATA 2.6"; case 3: return L"SATA 2.5";
    case 2: return L"SATA II"; case 1: return L"SATA 1.0a"; default: return 0;
    }
}
inline const wchar_t* sp_ata_standard(u16 w80) {
    switch (sp_msb(w80)) {
    case 13: return L"ACS-6"; case 12: return L"ACS-5"; case 11: return L"ACS-4"; case 10: return L"ACS-3";
    case 9: return L"ACS-2"; case 8: return L"ATA8-ACS"; case 7: return L"ATA/ATAPI-7"; case 6: return L"ATA/ATAPI-6";
    case 5: return L"ATA/ATAPI-5"; default: return 0;
    }
}
inline const wchar_t* sp_form_factor(int f) {
    switch (f) {
    case 1: return L"5.25 inch"; case 2: return L"3.5 inch"; case 3: return L"2.5 inch"; case 4: return L"1.8 inch";
    case 5: return L"Smaller than 1.8 inch"; case 6: return L"mSATA"; case 7: return L"M.2"; case 8: return L"MicroSSD";
    case 9: return L"CFast"; default: return 0;
    }
}

// ---- SMART (SMART READ DATA and READ THRESHOLDS, 512 bytes each: 2-byte revision, then 30 entries of 12)
inline bool sp_sum_ok(const u8* b) { u8 s = 0; for (int i = 0; i < 512; i++) s = (u8)(s + b[i]); return s == 0; }
inline int sp_smart_attrs(const u8* v, const u8* th, StorAttr* out, int max) {
    int n = 0;
    for (int i = 0; i < 30 && n < max; i++) {
        const u8* a = v + 2 + i * 12;
        if (a[0] == 0 || a[0] >= 0xFE) continue;          // unused entry, or an invalid ID
        StorAttr& s = out[n++];
        s.id = a[0]; s.flags = sp_rd16(a + 1); s.cur = a[3]; s.worst = a[4]; s.thresh = 0;
        for (int k = 0; k < 6; k++) s.raw[k] = a[5 + k];
        if (th) for (int k = 0; k < 30; k++) { const u8* t = th + 2 + k * 12; if (t[0] == s.id) { s.thresh = t[1]; break; } }
    }
    return n;
}
inline u64 sp_raw48(const StorAttr& a) { u64 r = 0; for (int i = 5; i >= 0; i--) r = (r << 8) | a.raw[i]; return r; }
inline const StorAttr* sp_attr(const StorAttr* a, int n, u8 id) { for (int i = 0; i < n; i++) if (a[i].id == id) return &a[i]; return 0; }

// Readable attribute names. Meanings follow the common (SFF-8035 era) defaults; makers reuse some IDs,
// so attributes marked for hard drives read "Vendor specific" on solid-state drives and the other way round.
inline const wchar_t* sp_attr_name(u8 id, bool ssd) {
    switch (id) {
    case 1: return L"Read error rate";              case 2: return L"Throughput performance";
    case 3: return ssd ? L"Vendor specific" : L"Spin-up time";
    case 4: return L"Start/stop count";             case 5: return L"Reallocated sectors";
    case 7: return ssd ? L"Vendor specific" : L"Seek error rate";
    case 8: return ssd ? L"Vendor specific" : L"Seek time performance";
    case 9: return L"Power-on hours";
    case 10: return ssd ? L"Vendor specific" : L"Spin retry count";
    case 11: return ssd ? L"Vendor specific" : L"Calibration retry count";
    case 12: return L"Power cycle count";           case 13: return L"Soft read error rate";
    case 22: return ssd ? L"Vendor specific" : L"Helium level";
    case 170: return ssd ? L"Available reserved space" : L"Vendor specific";
    case 171: return ssd ? L"Program fail count" : L"Vendor specific";
    case 172: return ssd ? L"Erase fail count" : L"Vendor specific";
    case 173: return ssd ? L"Average erase count" : L"Vendor specific";
    case 174: return ssd ? L"Unexpected power losses" : L"Vendor specific";
    case 175: return L"Program fail count (chip)";  case 176: return L"Erase fail count (chip)";
    case 177: return L"Wear leveling count";        case 178: return L"Used reserved blocks (chip)";
    case 179: return L"Used reserved blocks";       case 180: return L"Unused reserved blocks";
    case 181: return L"Program fail count";         case 182: return L"Erase fail count";
    case 183: return L"Runtime bad blocks";         case 184: return L"End-to-end errors";
    case 187: return L"Reported uncorrectable errors"; case 188: return L"Command timeouts";
    case 189: return ssd ? L"Vendor specific" : L"High fly writes";
    case 190: return L"Airflow temperature";
    case 191: return ssd ? L"Vendor specific" : L"G-sense error rate";
    case 192: return L"Power-off retract count";
    case 193: return ssd ? L"Vendor specific" : L"Load cycle count";
    case 194: return L"Temperature";                case 195: return L"Hardware ECC recovered";
    case 196: return L"Reallocation events";        case 197: return L"Pending sectors";
    case 198: return L"Offline uncorrectable sectors"; case 199: return L"Interface CRC errors";
    case 200: return ssd ? L"Vendor specific" : L"Multi-zone error rate";
    case 201: return ssd ? L"Vendor specific" : L"Soft read error rate";
    case 202: return ssd ? L"Vendor specific" : L"Data address mark errors";
    case 203: return L"Run-out cancel";             case 204: return L"Soft ECC correction";
    case 205: return L"Thermal asperity rate";
    case 206: return ssd ? L"Vendor specific" : L"Flying height";
    case 220: return ssd ? L"Vendor specific" : L"Disk shift";
    case 222: return ssd ? L"Vendor specific" : L"Loaded hours";
    case 223: return ssd ? L"Vendor specific" : L"Load retry count";
    case 224: return ssd ? L"Vendor specific" : L"Load friction";
    case 225: return ssd ? L"Vendor specific" : L"Load cycle count";
    case 226: return ssd ? L"Vendor specific" : L"Load-in time";
    case 228: return L"Power-off retract count";
    case 230: return ssd ? L"Vendor specific" : L"Head amplitude";
    case 231: return ssd ? L"SSD life left" : L"Temperature";
    case 232: return L"Available reserved space";
    case 233: return ssd ? L"Media wearout indicator" : L"Vendor specific";
    case 240: return ssd ? L"Vendor specific" : L"Head flying hours";
    case 241: return L"Total LBAs written";         case 242: return L"Total LBAs read";
    case 250: return L"Read error retry rate";
    case 254: return ssd ? L"Vendor specific" : L"Free fall sensor";
    default: return L"Vendor specific";
    }
}
// The attribute's raw value as a readable number (temperatures and hours keep only their meaningful bytes).
inline void sp_attr_raw_text(WB& w, const StorAttr& a) {
    if (a.id == 194 || a.id == 190) { w.u(a.raw[0]).s(L" \x00B0" L"C"); return; }
    if (a.id == 9) { w.th((u64)a.raw[0] | ((u64)a.raw[1] << 8) | ((u64)a.raw[2] << 16)); return; }
    w.th(sp_raw48(a));
}
inline int sp_ata_temp(const StorAttr* a, int n) {
    static const u8 ids[] = {194, 190};
    for (u8 id : ids) { const StorAttr* t = sp_attr(a, n, id); if (t && t->raw[0] >= 1 && t->raw[0] <= 120) return t->raw[0]; }
    return -1;
}
// Percent of life left on a SATA SSD: the normalized value of the attribute its maker uses for wear.
// There is no standard one, so this is an estimate and says which attribute it came from.
inline int sp_ata_life(const StorAttr* a, int n, int* attrId) {
    static const u8 ids[] = {231, 233, 177, 202, 169};
    for (u8 id : ids) {
        const StorAttr* t = sp_attr(a, n, id);
        if (t && t->cur >= 1 && t->cur <= 100) { if (attrId) *attrId = id; return t->cur; }
    }
    return -1;
}
inline i64 sp_attr_count(const StorAttr* a, int n, u8 id) {   // low 32 bits of the raw value, -1 if absent
    const StorAttr* t = sp_attr(a, n, id); return t ? (i64)(sp_raw48(*t) & 0xFFFFFFFFu) : -1;
}

// ---- health verdicts
inline void sp_why(WB& w, const wchar_t* s) { if (w.n) w.s(L"; "); w.s(s); }
inline int sp_nvme_verdict(const SpNvmeHealth& h, wchar_t* why, int cap) {
    WB w(why, cap); int v = SH_GOOD;
    if (h.critWarn & 0x01) { sp_why(w, L"spare space is below the drive's threshold"); v = SH_BAD; }
    if (h.critWarn & 0x04) { sp_why(w, L"the drive reports its reliability is degraded"); v = SH_BAD; }
    if (h.critWarn & 0x08) { sp_why(w, L"the drive has switched itself to read-only"); v = SH_BAD; }
    if (h.critWarn & 0x10) { sp_why(w, L"its power-loss backup has failed"); v = SH_BAD; }
    if (h.critWarn & 0x02) { sp_why(w, L"its temperature is over the drive's limit"); if (v < SH_CAUTION) v = SH_CAUTION; }
    if (h.pctUsed >= 100) { sp_why(w, L"it is past its rated write endurance"); if (v < SH_CAUTION) v = SH_CAUTION; }
    else if (h.pctUsed >= 90) { sp_why(w, L"most of its rated write endurance is used"); if (v < SH_CAUTION) v = SH_CAUTION; }
    if (h.mediaErr) {
        wchar_t t[64]; WB m(t, 64); m.th(h.mediaErr).s(h.mediaErr == 1 ? L" uncorrected media error" : L" uncorrected media errors");
        sp_why(w, t); if (v < SH_CAUTION) v = SH_CAUTION;
    }
    return v;
}
// SATA: bad when the drive predicts failure or a pre-failure attribute is at its threshold; caution for
// reallocated, pending or unreadable sectors, an old-age attribute at its threshold, or little life left.
inline int sp_ata_verdict(const StorAttr* a, int n, bool haveThresh, bool predictFail, int life, wchar_t* why, int cap) {
    WB w(why, cap); int v = n || predictFail ? SH_GOOD : SH_UNKNOWN;
    if (predictFail) { sp_why(w, L"the drive predicts it will fail"); v = SH_BAD; }
    if (haveThresh) for (int i = 0; i < n; i++) {
        const StorAttr& t = a[i];
        if (!t.thresh || t.thresh >= 0xFE || !t.cur || t.cur > t.thresh) continue;
        wchar_t m[96]; WB mw(m, 96); mw.s(L"attribute ").hex(t.id, 2).s(L" is at its threshold");
        sp_why(w, m);
        if (t.flags & 1) v = SH_BAD; else if (v < SH_CAUTION) v = SH_CAUTION;
    }
    struct { u8 id; const wchar_t* one; const wchar_t* many; } k[] = {
        {5, L" reallocated sector", L" reallocated sectors"},
        {197, L" sector waiting to be reallocated", L" sectors waiting to be reallocated"},
        {198, L" unreadable sector", L" unreadable sectors"}};
    for (auto& e : k) {
        i64 c = sp_attr_count(a, n, e.id);
        if (c <= 0) continue;
        wchar_t m[80]; WB mw(m, 80); mw.th((u64)c).s(c == 1 ? e.one : e.many);
        sp_why(w, m); if (v < SH_CAUTION) v = SH_CAUTION;
    }
    if (life >= 0 && life <= 10) { sp_why(w, L"little of its rated life is left"); if (v < SH_CAUTION) v = SH_CAUTION; }
    return v;
}

// ---- partitions (DRIVE_LAYOUT_INFORMATION_EX: style @0, count @4, entries of 144 bytes from @48)
// PARTITION_INFORMATION_EX: start @8, length @16, number @24, then MBR type @32 or GPT type GUID @32,
// partition GUID @48, attributes @64, name (36 UTF-16 characters) @72.
inline int sp_layout(const u8* b, u32 n, int& style, StorPart* out, int max, int& total) {
    style = -1; total = 0;
    if (n < 48) return 0;
    style = (int)sp_rd32(b);
    u32 count = sp_rd32(b + 4);
    int k = 0;
    for (u32 i = 0; i < count && (u64)48 + (i + 1) * 144 <= n; i++) {
        const u8* e = b + 48 + i * 144;
        u64 start = sp_rd64(e + 8), len = sp_rd64(e + 16); u32 num = sp_rd32(e + 24);
        if (!len || !num) continue;                       // unused slot, or an MBR extended-partition container
        bool gpt = sp_rd32(e) == 1;
        if (!gpt && (e[32] == 0x05 || e[32] == 0x0F || e[32] == 0x85)) continue;
        total++;
        if (k >= max) continue;
        StorPart& p = out[k++]; mem_zero(&p, sizeof p);
        p.number = num; p.offset = start; p.length = len; p.gpt = gpt;
        if (gpt) {
            for (int j = 0; j < 16; j++) p.gptType[j] = e[32 + j];
            int c = 0; for (; c < 36; c++) { u16 ch = sp_rd16(e + 72 + 2 * c); if (!ch) break; p.name[c] = (wchar_t)ch; } p.name[c] = 0;
        } else p.mbrType = e[32];
    }
    return k;
}
// GUID as stored (Data1-3 little endian, Data4 as bytes) against its text form's numbers.
inline bool sp_guid_is(const u8* g, u32 d1, u16 d2, u16 d3, u64 d4) {
    if (sp_rd32(g) != d1 || sp_rd16(g + 4) != d2 || sp_rd16(g + 6) != d3) return false;
    for (int i = 0; i < 8; i++) if (g[8 + i] != (u8)(d4 >> (56 - 8 * i))) return false;
    return true;
}
inline const wchar_t* sp_part_type(const StorPart& p) {
    if (p.gpt) {
        const u8* g = p.gptType;
        if (sp_guid_is(g, 0xC12A7328, 0xF81F, 0x11D2, 0xBA4B00A0C93EC93Bull)) return L"EFI system";
        if (sp_guid_is(g, 0xE3C9E316, 0x0B5C, 0x4DB8, 0x817DF92DF00215AEull)) return L"Microsoft reserved";
        if (sp_guid_is(g, 0xEBD0A0A2, 0xB9E5, 0x4433, 0x87C068B6B72699C7ull)) return L"Basic data";
        if (sp_guid_is(g, 0xDE94BBA4, 0x06D1, 0x4D40, 0xA16ABFD50179D6ACull)) return L"Windows recovery";
        if (sp_guid_is(g, 0xE75CAF8F, 0xF680, 0x4CEE, 0xAFA3B001E56EFC2Dull)) return L"Storage Spaces";
        if (sp_guid_is(g, 0x5808C8AA, 0x7E8F, 0x42E0, 0x85D2E1E90434CFB3ull)) return L"Dynamic disk metadata";
        if (sp_guid_is(g, 0xAF9B60A0, 0x1431, 0x4F62, 0xBC683311714A69ADull)) return L"Dynamic disk data";
        if (sp_guid_is(g, 0x0FC63DAF, 0x8483, 0x4772, 0x8E793D69D8477DE4ull)) return L"Linux file system";
        if (sp_guid_is(g, 0x0657FD6D, 0xA4AB, 0x43C4, 0x84E50933C84B4F4Full)) return L"Linux swap";
        if (sp_guid_is(g, 0x7C3457EF, 0x0000, 0x11AA, 0xAA1100306543ECACull)) return L"Apple APFS";
        if (sp_guid_is(g, 0x48465300, 0x0000, 0x11AA, 0xAA1100306543ECACull)) return L"Apple HFS+";
        return 0;
    }
    switch (p.mbrType) {
    case 0x01: return L"FAT12";            case 0x04: case 0x06: case 0x0E: return L"FAT16";
    case 0x07: return L"NTFS or exFAT";    case 0x0B: case 0x0C: return L"FAT32";
    case 0x17: return L"Hidden NTFS";      case 0x27: return L"Windows recovery";
    case 0x42: return L"Dynamic disk";     case 0x82: return L"Linux swap";
    case 0x83: return L"Linux file system"; case 0x8E: return L"Linux LVM";
    case 0xEE: return L"GPT protective";   case 0xEF: return L"EFI system";
    default: return 0;
    }
}

// ---- DISK_PERFORMANCE (IOCTL_DISK_PERFORMANCE): byte and time counters, times in 100 ns units
// BytesRead @0, BytesWritten @8, ReadTime @16, WriteTime @24, IdleTime @32, ReadCount @40, WriteCount @44,
// QueueDepth @48, SplitCount @52, QueryTime @56, StorageDeviceNumber @64.
struct SpPerf { u64 bytesRead, bytesWritten, readTime, writeTime, idleTime, queryTime; u32 readCount, writeCount, queue; };
inline bool sp_perf_parse(const u8* b, u32 n, SpPerf& p) {
    mem_zero(&p, sizeof p);
    if (n < 64) return false;
    p.bytesRead = sp_rd64(b); p.bytesWritten = sp_rd64(b + 8); p.readTime = sp_rd64(b + 16); p.writeTime = sp_rd64(b + 24);
    p.idleTime = sp_rd64(b + 32); p.readCount = sp_rd32(b + 40); p.writeCount = sp_rd32(b + 44); p.queue = sp_rd32(b + 48);
    p.queryTime = sp_rd64(b + 56);
    return true;
}
struct SpRates { double rdBps, wrBps, rdIops, wrIops, activePct, respMs; };
inline bool sp_perf_rates(const SpPerf& a, const SpPerf& b, SpRates& r) {
    mem_zero(&r, sizeof r);
    if (b.queryTime <= a.queryTime) return false;
    double dq = (double)(b.queryTime - a.queryTime), sec = dq / 1e7;
    auto d64 = [](u64 x, u64 y) { return y >= x ? (double)(y - x) : 0.0; };   // a counter that went back: restarted
    r.rdBps = d64(a.bytesRead, b.bytesRead) / sec; r.wrBps = d64(a.bytesWritten, b.bytesWritten) / sec;
    u32 dr = b.readCount - a.readCount, dw = b.writeCount - a.writeCount;
    r.rdIops = dr / sec; r.wrIops = dw / sec;
    double idle = d64(a.idleTime, b.idleTime);
    r.activePct = dclamp(100.0 * (dq - idle) / dq, 0, 100);
    if (dr + dw) r.respMs = (d64(a.readTime, b.readTime) + d64(a.writeTime, b.writeTime)) / (double)(dr + dw) / 1e4;
    return true;
}

// ---- other helpers
// "USB\VID_152D&PID_0583\..." -> 152D:0583
inline bool sp_usb_ids(const wchar_t* inst, wchar_t* out, int cap) {
    const wchar_t* v = wfind_ci(inst, L"VID_"); const wchar_t* p = wfind_ci(inst, L"PID_");
    if (!v || !p) return false;
    auto hex4 = [](const wchar_t* s, u32& x) {
        x = 0;
        for (int i = 0; i < 4; i++) {
            wchar_t c = s[i]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return false;
            x = x * 16 + (u32)d;
        }
        return true;
    };
    u32 vid, pid;
    if (!hex4(v + 4, vid) || !hex4(p + 4, pid)) return false;
    WB w(out, cap); w.hex(vid, 4).c(':').hex(pid, 4);
    return true;
}
inline const wchar_t* sp_pcie_rate(int gen) {   // per lane
    switch (gen) { case 1: return L"2.5 GT/s"; case 2: return L"5 GT/s"; case 3: return L"8 GT/s"; case 4: return L"16 GT/s";
                   case 5: return L"32 GT/s"; case 6: return L"64 GT/s"; default: return 0; }
}
inline const wchar_t* sp_medium_name(int m) {   // StorageDeviceMediumProductType
    switch (m) { case 1: return L"CFast card"; case 2: return L"CompactFlash card"; case 3: return L"Memory Stick";
                 case 4: return L"MultiMediaCard"; case 5: return L"SD card"; case 6: return L"XQD card"; case 7: return L"UFS card";
                 default: return 0; }
}
// PCI vendor IDs of the common NVMe controller makers.
inline const wchar_t* sp_pci_vendor(u16 v) {
    switch (v) {
    case 0x144D: return L"Samsung";        case 0x15B7: return L"Western Digital (SanDisk)";
    case 0x8086: return L"Intel";          case 0x1344: return L"Micron";       case 0xC0A9: return L"Micron (Crucial)";
    case 0x1C5C: return L"SK hynix";       case 0x1179: return L"Toshiba";      case 0x1E0F: return L"KIOXIA";
    case 0x1987: return L"Phison";         case 0x126F: return L"Silicon Motion"; case 0x1BB1: return L"Seagate";
    case 0x2646: return L"Kingston";       case 0x1CC1: return L"ADATA";        case 0x10EC: return L"Realtek";
    case 0x1E4B: return L"Maxio";          case 0x1DBE: return L"InnoGrit";     case 0x1B4B: return L"Marvell";
    case 0x106B: return L"Apple";          case 0x025E: return L"Solidigm";
    default: return 0;
    }
}
// Identity of a drive: changes when a different drive takes the same disk number.
inline u32 sp_sig(const wchar_t* model, const wchar_t* serial, u64 size) {
    u32 h = 2166136261u;
    const wchar_t* str[2] = {model, serial};
    for (const wchar_t* s : str) for (; s && *s; s++) h = (h ^ (u32)*s) * 16777619u;
    for (int i = 0; i < 8; i++) h = (h ^ (u32)((size >> (8 * i)) & 0xFF)) * 16777619u;
    return h;
}

// ---- sizes and rates
// Three significant digits: 1.82 TB, 512 GB, 64.0 GB. Decimal units for drive capacity and transfer rates
// (what drive makers print), binary for volumes (what Windows shows, labelled GB as Windows does).
// trunc: cut off instead of rounding, the way Explorer shows sizes (a 1 TB drive is "931 GB", not 932).
inline void sp_fmt3(WB& w, double v, const wchar_t* unit, bool trunc = false) {
    int dec = v >= (trunc ? 100 : 99.95) ? 0 : v >= (trunc ? 10 : 9.995) ? 1 : 2;
    if (trunc) { double m = dec == 0 ? 1 : dec == 1 ? 10 : 100; v = (double)(u64)(v * m + 1e-9) / m; }
    w.f(v, dec).c(' ').s(unit);
}
inline void sp_fmt_size(WB& w, u64 b, bool binary) {
    static const wchar_t* const u[] = {L"bytes", L"KB", L"MB", L"GB", L"TB", L"PB"};
    double k = binary ? 1024.0 : 1000.0, v = (double)b; int i = 0;
    while (v >= (binary ? k : k * 0.9995) && i < 5) { v /= k; i++; }
    if (!i) { w.u(b).c(' ').s(b == 1 ? L"byte" : L"bytes"); return; }
    sp_fmt3(w, v, u[i], binary);
}
inline void sp_fmt_rate(WB& w, double bps) {
    if (bps < 1000) { w.u((u64)(bps + 0.5)).s(L" B/s"); return; }
    static const wchar_t* const u[] = {L"KB/s", L"MB/s", L"GB/s"};
    double v = bps / 1000; int i = 0;
    while (v >= 999.5 && i < 2) { v /= 1000; i++; }
    sp_fmt3(w, v, u[i]);
}

// The maker from an ATA model string, which carries no separate vendor field.
inline const wchar_t* sp_ata_maker(const wchar_t* m) {
    struct { const wchar_t* pre; const wchar_t* name; } k[] = {
        {L"WDC ", L"Western Digital"}, {L"WD ", L"Western Digital"}, {L"WDS", L"Western Digital"}, {L"Samsung", L"Samsung"},
        {L"TOSHIBA", L"Toshiba"}, {L"KIOXIA", L"KIOXIA"}, {L"HGST", L"HGST"}, {L"HITACHI", L"Hitachi"}, {L"KINGSTON", L"Kingston"},
        {L"SanDisk", L"SanDisk"}, {L"INTEL", L"Intel"}, {L"Micron", L"Micron"}, {L"MTFD", L"Micron"}, {L"Crucial", L"Crucial"},
        {L"SK hynix", L"SK hynix"}, {L"ADATA", L"ADATA"}, {L"Patriot", L"Patriot"}, {L"PNY", L"PNY"}, {L"Transcend", L"Transcend"},
        {L"Corsair", L"Corsair"}, {L"Seagate", L"Seagate"}, {L"Hitachi", L"Hitachi"}, {L"MAXTOR", L"Maxtor"}};
    for (auto& e : k) if (wstarts_ci(m, e.pre)) return e.name;
    if ((m[0] == 'S' || m[0] == 's') && (m[1] == 'T' || m[1] == 't') && m[2] >= '0' && m[2] <= '9') return L"Seagate";   // ST4000DM004
    if (m[0] == 'C' && m[1] == 'T' && m[2] >= '0' && m[2] <= '9') return L"Crucial";                                    // CT1000MX500SSD1
    return 0;
}

// What kind of drive this is, in plain words.
inline const wchar_t* sp_kind(const StorDisk& d) {
    bool ssd = d.rpm == 1 || (d.rpm == 0 && d.seekPenalty == 0) || d.bus == BUS_NVME || d.nvmeId;
    bool hdd = d.rpm > 1 || (d.rpm == 0 && d.seekPenalty == 1);
    if (d.bus == BUS_VIRTUAL || d.bus == BUS_FBVIRTUAL) return L"Virtual disk";
    if (d.bus == BUS_SPACES) return L"Storage Spaces disk";
    if (d.bus == BUS_SD || d.bus == BUS_MMC || d.medium) return L"Memory card";
    if (d.bus == BUS_USB) return hdd ? L"External hard drive" : (ssd && d.ataId) || d.nvmeId ? L"External SSD" : L"USB drive";
    if (d.bus == BUS_NVME || d.nvmeId) return L"NVMe SSD";
    if (d.bus == BUS_SATA || d.bus == BUS_ATA || d.bus == BUS_RAID) return ssd ? L"SATA SSD" : hdd ? L"Hard drive" : L"Drive";
    return ssd ? L"SSD" : hdd ? L"Hard drive" : L"Drive";
}
inline bool sp_is_ssd(const StorDisk& d) { return d.rpm == 1 || (d.rpm == 0 && d.seekPenalty == 0) || d.bus == BUS_NVME || d.nvmeId; }
inline bool sp_is_hdd(const StorDisk& d) { return d.rpm > 1 || (d.rpm == 0 && d.seekPenalty == 1); }
