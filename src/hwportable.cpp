// Portable hardware logic: CPU codename lookup, brand cleanup and the SMBIOS parser.
#include "hwdata.h"

const wchar_t* mem_type_name(int t) {
    switch (t) {
        case 0x12: return L"DDR";    case 0x13: return L"DDR2";   case 0x18: return L"DDR3";
        case 0x1A: return L"DDR4";   case 0x1B: return L"LPDDR";  case 0x1C: return L"LPDDR2";
        case 0x1D: return L"LPDDR3"; case 0x1E: return L"LPDDR4"; case 0x22: return L"DDR5";
        case 0x23: return L"LPDDR5";
        default:   return L"Unknown type";
    }
}

// "12th Gen Intel(R) Core(TM) i7-12700K" -> "Intel Core i7-12700K"; "AMD Ryzen 7 7800X3D 8-Core Processor" -> "AMD Ryzen 7 7800X3D"
void cpu_clean_brand(wchar_t* b) {
    wremove(b, L"(R)"); wremove(b, L"(r)"); wremove(b, L"(TM)"); wremove(b, L"(tm)");
    const wchar_t* at = wfind_ci(b, L" @"); if (at) b[at - b] = 0;
    const wchar_t* w = wfind_ci(b, L" w/"); if (w) b[w - b] = 0;
    const wchar_t* cp = wfind_ci(b, L"-Core Processor");
    if (cp) { int i = (int)(cp - b); while (i > 0 && b[i - 1] != ' ') i--; b[i] = 0; }
    wremove(b, L" Processor"); wremove(b, L" CPU");
    wcollapse_spaces(b);
    const wchar_t* g = wfind_ci(b, L"th Gen ");
    if (g && g - b <= 3) { int i = (int)(g - b) + 7, k = 0; while (b[i]) b[k++] = b[i++]; b[k] = 0; }
    wcollapse_spaces(b);
}

// ---------- CPU codenames (best effort; unknown models say so) ----------
struct CpuRow { int amd; u32 family, model; const wchar_t* code; const wchar_t* process; const wchar_t* socket; };
static const CpuRow kCpu[] = {
    {0, 6, 0x5E, L"Skylake",        L"14 nm",            L"LGA1151"},
    {0, 6, 0x8E, L"Kaby/Coffee Lake (mobile)", L"14 nm", L""},
    {0, 6, 0x9E, L"Coffee Lake",    L"14 nm",            L"LGA1151"},
    {0, 6, 0xA5, L"Comet Lake",     L"14 nm",            L"LGA1200"},
    {0, 6, 0xA6, L"Comet Lake (mobile)", L"14 nm",       L""},
    {0, 6, 0xA7, L"Rocket Lake",    L"14 nm",            L"LGA1200"},
    {0, 6, 0x7D, L"Ice Lake",       L"10 nm",            L""},
    {0, 6, 0x7E, L"Ice Lake",       L"10 nm",            L""},
    {0, 6, 0x8C, L"Tiger Lake",     L"10 nm SuperFin",   L""},
    {0, 6, 0x8D, L"Tiger Lake",     L"10 nm SuperFin",   L""},
    {0, 6, 0x97, L"Alder Lake",     L"Intel 7",          L"LGA1700"},
    {0, 6, 0x9A, L"Alder Lake",     L"Intel 7",          L""},
    {0, 6, 0xB7, L"Raptor Lake",    L"Intel 7",          L"LGA1700"},
    {0, 6, 0xBA, L"Raptor Lake",    L"Intel 7",          L""},
    {0, 6, 0xBF, L"Raptor Lake",    L"Intel 7",          L"LGA1700"},
    {0, 6, 0xAA, L"Meteor Lake",    L"Intel 4",          L""},
    {0, 6, 0xAC, L"Meteor Lake",    L"Intel 4",          L""},
    {0, 6, 0xBD, L"Lunar Lake",     L"TSMC N3B",         L""},
    {0, 6, 0xC5, L"Arrow Lake",     L"TSMC N3B",         L""},
    {0, 6, 0xC6, L"Arrow Lake",     L"TSMC N3B",         L"LGA1851"},
    {1, 0x17, 0x01, L"Summit Ridge",  L"14 nm", L"AM4"},
    {1, 0x17, 0x08, L"Pinnacle Ridge",L"12 nm", L"AM4"},
    {1, 0x17, 0x11, L"Raven Ridge",   L"14 nm", L"AM4"},
    {1, 0x17, 0x18, L"Picasso",       L"12 nm", L"AM4"},
    {1, 0x17, 0x31, L"Castle Peak",   L"7 nm",  L"sTRX4"},
    {1, 0x17, 0x60, L"Renoir",        L"7 nm",  L"AM4"},
    {1, 0x17, 0x68, L"Lucienne",      L"7 nm",  L""},
    {1, 0x17, 0x71, L"Matisse",       L"7 nm",  L"AM4"},
    {1, 0x19, 0x08, L"Chagall",       L"7 nm",  L"sWRX8"},
    {1, 0x19, 0x21, L"Vermeer",       L"7 nm",  L"AM4"},
    {1, 0x19, 0x44, L"Rembrandt",     L"6 nm",  L""},
    {1, 0x19, 0x50, L"Cezanne",       L"7 nm",  L"AM4"},
    {1, 0x19, 0x61, L"Raphael",       L"5 nm",  L"AM5"},
    {1, 0x19, 0x74, L"Phoenix",       L"4 nm",  L"AM5"},
    {1, 0x19, 0x75, L"Hawk Point",    L"4 nm",  L"AM5"},
    {1, 0x19, 0x78, L"Phoenix 2",     L"4 nm",  L""},
    {1, 0x1A, 0x24, L"Strix Point",   L"4 nm",  L""},
    {1, 0x1A, 0x44, L"Granite Ridge", L"4 nm",  L"AM5"},
};

// Model numbers ending in a mobile suffix (12700H, 7840HS, 14900HX, 1255U) are soldered (BGA) parts.
static bool brand_is_mobile(const wchar_t* b) {
    int n = wlen(b);
    for (int i = 0; i < n; i++) {
        if (b[i] < '0' || b[i] > '9') continue;
        int j = i; while (j < n && b[j] >= '0' && b[j] <= '9') j++;
        int digits = j - i;
        int k = j; while (k < n && ((b[k] >= 'A' && b[k] <= 'Z') || (b[k] >= 'a' && b[k] <= 'z'))) k++;
        if (digits >= 4 && k > j) {
            wchar_t suf[8]; int sl = 0;
            for (int q = j; q < k && sl < 7; q++) suf[sl++] = b[q];
            suf[sl] = 0;
            if (weq(suf, L"H") || weq(suf, L"HS") || weq(suf, L"HX") || weq(suf, L"HK") ||
                weq(suf, L"U") || weq(suf, L"P") || weq(suf, L"Y") || weq(suf, L"V")) return true;
        }
        i = j;
    }
    return false;
}

void cpu_lookup_codename(CpuInfo& c) {
    c.codename[0] = c.process[0] = c.socket[0] = 0;
    for (const CpuRow& r : kCpu) {
        if ((r.amd == 1) != c.isAmd || r.family != c.family || r.model != c.model) continue;
        wcopy(c.codename, 48, r.code);
        wcopy(c.process, 24, r.process);
        bool mobile = brand_is_mobile(c.brand);
        if (mobile) wcopy(c.socket, 32, L"Soldered (BGA)");
        else wcopy(c.socket, 32, r.socket);
        if (c.isIntel && r.model == 0xB7 && (wfind_ci(c.brand, L"-14") || wfind_ci(c.brand, L" 14"))) wcopy(c.codename, 48, L"Raptor Lake Refresh");
        return;
    }
}

// ---------- SMBIOS ----------
static bool is_placeholder(const wchar_t* s) {
    static const wchar_t* junk[] = { L"To Be Filled By O.E.M.", L"Default string", L"Not Specified", L"Not Available",
                                     L"System Product Name", L"System manufacturer", L"Unknown", L"None", L"N/A", L"0123456789" };
    if (!s[0] || wis_blank(s)) return true;
    for (const wchar_t* j : junk) if (weq(s, j)) return true;
    return false;
}

static bool is_hex_id(const wchar_t* s) {
    int n = wlen(s); if (n < 4) return false;
    for (int i = 0; i < n; i++) {
        wchar_t c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

static void jedec_name(wchar_t* m, int cap) {   // BIOSes often report the JEDEC code instead of a name
    if (!is_hex_id(m)) return;
    struct J { const wchar_t* code; const wchar_t* name; };
    static const J map[] = {
        {L"04CD", L"G.Skill"}, {L"CD04", L"G.Skill"}, {L"029E", L"Corsair"}, {L"9E02", L"Corsair"},
        {L"0198", L"Kingston"}, {L"9801", L"Kingston"}, {L"859B", L"Crucial"}, {L"9B85", L"Crucial"},
        {L"802C", L"Micron"}, {L"2C00", L"Micron"}, {L"80CE", L"Samsung"}, {L"CE00", L"Samsung"},
        {L"80AD", L"SK hynix"}, {L"AD00", L"SK hynix"}, {L"04EF", L"Team Group"}, {L"EF04", L"Team Group"},
        {L"0A8F", L"ADATA"}, {L"8F0A", L"ADATA"}, {L"0783", L"Transcend"}, {L"0443", L"Ramaxel"},
    };
    for (const J& j : map) if (wfind_ci(m, j.code)) { wcopy(m, cap, j.name); return; }
}

static void date_iso(wchar_t* d, int cap) {   // "03/18/2026" -> "2026-03-18"
    if (wlen(d) != 10 || d[2] != '/' || d[5] != '/') return;
    wchar_t t[11] = { d[6], d[7], d[8], d[9], '-', d[0], d[1], '-', d[3], d[4], 0 };
    wcopy(d, cap, t);
}

static u32 rd16(const unsigned char* p) { return (u32)p[0] | ((u32)p[1] << 8); }
static u32 rd32(const unsigned char* p) { return rd16(p) | (rd16(p + 2) << 16); }

bool smbios_parse(const unsigned char* t, u32 len, BoardInfo& b) {
    b.dimmCount = 0; b.slots = 0; b.totalMB = 0; b.chassis = 0;
    u32 off = 0; bool any = false;
    while (off + 4 <= len) {
        const unsigned char* s = t + off;
        u32 type = s[0], flen = s[1];
        if (flen < 4 || off + flen > len) break;
        u32 strStart = off + flen, p = strStart;
        while (p + 1 < len && !(t[p] == 0 && t[p + 1] == 0)) p++;
        u32 next = p + 2;
        auto str = [&](u32 field, wchar_t* out, int cap) {
            out[0] = 0;
            if (field >= flen) return;
            u32 idx = s[field]; if (!idx) return;
            u32 q = strStart, cur = 1;
            while (q < len && t[q]) {
                u32 e = q; while (e < len && t[e]) e++;
                if (cur == idx) { acopy(out, cap, (const char*)(t + q), (int)(e - q)); wtrim(out); return; }
                cur++; q = e + 1;
            }
        };
        any = true;
        if (type == 0) {
            str(0x04, b.biosVendor, 64); str(0x05, b.biosVersion, 64); str(0x08, b.biosDate, 24); date_iso(b.biosDate, 24);
        } else if (type == 1) {
            str(0x04, b.sysMfr, 64); str(0x05, b.sysProduct, 64);
            if (is_placeholder(b.sysMfr)) b.sysMfr[0] = 0;
            if (is_placeholder(b.sysProduct)) b.sysProduct[0] = 0;
        } else if (type == 3 && flen >= 6) {
            b.chassis = s[5] & 0x7F;
        } else if (type == 2) {
            str(0x04, b.boardMfr, 64); str(0x05, b.boardProduct, 64); str(0x06, b.boardVersion, 32);
            if (is_placeholder(b.boardMfr)) b.boardMfr[0] = 0;
            if (is_placeholder(b.boardProduct)) b.boardProduct[0] = 0;
            if (is_placeholder(b.boardVersion)) b.boardVersion[0] = 0;
        } else if (type == 17 && flen >= 0x15) {
            b.slots++;
            u32 sz = rd16(s + 0x0C);
            if (sz == 0 || sz == 0xFFFF) { off = next; continue; }    // empty or unknown socket
            if (b.dimmCount >= MAX_DIMMS) { off = next; continue; }
            Dimm& d = b.dimm[b.dimmCount++];
            mem_zero(&d, sizeof d);
            if (sz == 0x7FFF && flen >= 0x20) d.sizeMB = rd32(s + 0x1C) & 0x7FFFFFFF;
            else if (sz & 0x8000) d.sizeMB = (sz & 0x7FFF) / 1024;
            else d.sizeMB = sz;
            d.formFactor = s[0x0E];
            str(0x10, d.locator, 32); str(0x11, d.bank, 32);
            d.memType = s[0x12];
            if (flen >= 0x17) d.speed = rd16(s + 0x15);
            if (flen >= 0x1B) { str(0x17, d.manufacturer, 48); str(0x18, d.serial, 32); str(0x1A, d.part, 48); }
            if (flen >= 0x1C) d.ranks = s[0x1B] & 0x0F;
            if (flen >= 0x22) d.confSpeed = rd16(s + 0x20);
            if (flen >= 0x28) d.confVoltage_mV = rd16(s + 0x26);
            if (d.speed == 0xFFFF && flen >= 0x58) d.speed = rd32(s + 0x54);
            if (d.confSpeed == 0xFFFF && flen >= 0x5C) d.confSpeed = rd32(s + 0x58);
            if (is_placeholder(d.manufacturer)) d.manufacturer[0] = 0; else jedec_name(d.manufacturer, 48);
            if (is_placeholder(d.part)) d.part[0] = 0;
            if (is_placeholder(d.serial)) d.serial[0] = 0;
            b.totalMB += d.sizeMB;
        } else if (type == 127) break;
        off = next;
    }
    b.smbiosOk = any;
    return any;
}

// Recommended starting window for NVIDIA clock offsets (MSI Afterburner scale, MHz). These are ranges most
// cards of a family hold with stock voltage and cooling, taken conservatively; every chip differs, which is
// why changes are tested and reverted unless confirmed. Laptops get narrower windows: less cooling and power.
GpuRec gpu_recommend(const wchar_t* name, bool laptop) {
    GpuRec r; r.known = true;
    auto has = [&](const wchar_t* s) { return wfind_ci(name, s) != 0; };
    bool g6x = !laptop && (has(L"3070 Ti") || has(L"3080") || has(L"3090"));   // GDDR6X runs hot
    if (has(L"RTX 50")) {
        r.family = L"Blackwell";
        if (laptop) { r.coreLo = 100; r.coreHi = 200; r.memLo = 300; r.memHi = 1000; }
        else { r.coreLo = 150; r.coreHi = 300; r.memLo = 500; r.memHi = 1500; }
    } else if (has(L"RTX 40")) {
        r.family = L"Ada Lovelace";
        if (laptop) { r.coreLo = 75; r.coreHi = 150; r.memLo = 300; r.memHi = 1000; }
        else { r.coreLo = 100; r.coreHi = 200; r.memLo = 500; r.memHi = 1200; }
    } else if (has(L"RTX 30")) {
        r.family = L"Ampere";
        if (laptop) { r.coreLo = 50; r.coreHi = 150; r.memLo = 300; r.memHi = 750; }
        else if (g6x) { r.coreLo = 50; r.coreHi = 150; r.memLo = 200; r.memHi = 600; }
        else { r.coreLo = 50; r.coreHi = 150; r.memLo = 300; r.memHi = 800; }
    } else if (has(L"RTX 20") || has(L"GTX 16")) {
        r.family = L"Turing";
        if (laptop) { r.coreLo = 25; r.coreHi = 100; r.memLo = 200; r.memHi = 600; }
        else { r.coreLo = 50; r.coreHi = 125; r.memLo = 300; r.memHi = 800; }
    } else if (has(L"GTX 10")) {
        r.family = L"Pascal";
        if (laptop) { r.coreLo = 25; r.coreHi = 100; r.memLo = 100; r.memHi = 400; }
        else { r.coreLo = 50; r.coreHi = 125; r.memLo = 200; r.memHi = 500; }
    } else if (has(L"RTX A") || has(L"Quadro") || has(L"RTX PRO")) {
        r.family = L"workstation"; r.coreLo = 0; r.coreHi = 50; r.memLo = 0; r.memHi = 200;
    } else {
        r.known = false; r.family = L"unknown"; r.coreLo = 25; r.coreHi = 75; r.memLo = 100; r.memHi = 300;
    }
    return r;
}
