// Decoding and scoring for the System health tab. Pure functions, no Windows calls, so they can be tested.
// Sources: Windows event log XML (EvtRender), Device Manager problem codes (cfg.h), battery class structures
// (poclass.h), bug check codes (Microsoft's bug check code reference).
#pragma once
#include "util.h"
#include "health.h"

// ---- time: seconds since 1601-01-01 UTC, the Windows epoch
inline i64 hp_days_from_civil(int y, int m, int d) {   // days since 1970-01-01
    y -= m <= 2;
    i64 era = (y >= 0 ? y : y - 399) / 400;
    u32 yoe = (u32)(y - era * 400);
    u32 doy = (u32)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    u32 doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (i64)doe - 719468;
}
inline int hp_digits(const wchar_t*& p, int n) {
    int v = 0;
    for (int i = 0; i < n; i++) { if (*p < '0' || *p > '9') return -1; v = v * 10 + (*p++ - '0'); }
    return v;
}
// "2026-10-29T14:05:09.1234567Z" or "2026-10-29" -> seconds since 1601 (UTC)
inline bool hp_iso_sec(const wchar_t* s, u64& out) {
    if (!s) return false;
    const wchar_t* p = s;
    int y = hp_digits(p, 4); if (y < 1601 || *p++ != '-') return false;
    int mo = hp_digits(p, 2); if (mo < 1 || mo > 12 || *p++ != '-') return false;
    int d = hp_digits(p, 2); if (d < 1 || d > 31) return false;
    int h = 0, mi = 0, se = 0;
    if (*p == 'T' || *p == ' ') {
        p++;
        h = hp_digits(p, 2); if (h < 0 || h > 23 || *p++ != ':') return false;
        mi = hp_digits(p, 2); if (mi < 0 || mi > 59) return false;
        if (*p == ':') { p++; se = hp_digits(p, 2); if (se < 0 || se > 60) return false; }
    }
    i64 sec = hp_days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se + 11644473600ll;
    if (sec < 0) return false;
    out = (u64)sec; return true;
}
// Whole days from an ISO date ("2025-03-18") to now; -1 when it isn't a date.
inline int hp_days_since(const wchar_t* iso, u64 nowSec) {
    u64 t;
    if (!iso || wlen(iso) < 10 || !hp_iso_sec(iso, t) || t > nowSec + 86400) return -1;
    return t >= nowSec ? 0 : (int)((nowSec - t) / 86400);
}
// "just now", "12 minutes ago", "3 hours ago", "yesterday", "5 days ago"
inline void hp_ago(WB& w, u64 nowSec, u64 then) {
    u64 d = then >= nowSec ? 0 : nowSec - then;
    if (d < 60) w.s(L"just now");
    else if (d < 3600) { u64 m = d / 60; w.u(m).s(m == 1 ? L" minute ago" : L" minutes ago"); }
    else if (d < 86400) { u64 h = d / 3600; w.u(h).s(h == 1 ? L" hour ago" : L" hours ago"); }
    else if (d < 2 * 86400) w.s(L"yesterday");
    else w.u(d / 86400).s(L" days ago");
}
// "3 days, 4 hours", "5 hours, 12 minutes", "8 minutes"
inline void hp_duration(WB& w, u64 sec) {
    u64 d = sec / 86400, h = sec % 86400 / 3600, m = sec % 3600 / 60;
    if (d) { w.u(d).s(d == 1 ? L" day" : L" days"); if (h) w.s(L", ").u(h).s(h == 1 ? L" hour" : L" hours"); }
    else if (h) { w.u(h).s(h == 1 ? L" hour" : L" hours"); if (m) w.s(L", ").u(m).s(m == 1 ? L" minute" : L" minutes"); }
    else w.u(m).s(m == 1 ? L" minute" : L" minutes");
}

// ---- event XML (EvtRenderEventXml output)
inline const wchar_t* hp_find(const wchar_t* s, const wchar_t* p) {   // case-sensitive
    if (!s || !p || !*p) return 0;
    for (; *s; s++) { int i = 0; while (p[i] && s[i] == p[i]) i++; if (!p[i]) return s; }
    return 0;
}
// Copies XML text up to `stop`, decoding the five standard entities and numeric references.
inline void hp_xml_copy(const wchar_t* s, wchar_t stop, wchar_t* out, int cap) {
    int k = 0;
    while (*s && *s != stop && k < cap - 1) {
        if (*s == '&') {
            struct { const wchar_t* e; wchar_t c; } ent[] = {{L"&amp;", '&'}, {L"&lt;", '<'}, {L"&gt;", '>'}, {L"&quot;", '"'}, {L"&apos;", '\''}};
            bool done = false;
            for (auto& x : ent) if (wstarts_ci(s, x.e)) { out[k++] = x.c; s += wlen(x.e); done = true; break; }
            if (done) continue;
            if (s[1] == '#') {
                const wchar_t* p = s + 2; u32 v = 0; bool hex = *p == 'x' || *p == 'X'; if (hex) p++;
                for (; *p && *p != ';'; p++) {
                    int dg = *p >= '0' && *p <= '9' ? *p - '0' : hex && *p >= 'a' && *p <= 'f' ? *p - 'a' + 10 : hex && *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
                    if (dg < 0) break;
                    v = v * (hex ? 16 : 10) + (u32)dg;
                }
                if (*p == ';' && v > 0 && v < 0xFFFF) { out[k++] = (wchar_t)v; s = p + 1; continue; }
            }
        }
        out[k++] = *s++;
    }
    out[k] = 0;
    wcollapse_spaces(out);
}
// The start of the first <tag ...> element (not <tagSomethingElse>).
inline const wchar_t* hp_xml_elem(const wchar_t* x, const wchar_t* tag) {
    int n = wlen(tag);
    for (const wchar_t* p = x; (p = hp_find(p, L"<")) != 0; p++) {
        int i = 0; while (i < n && p[1 + i] == tag[i]) i++;
        if (i == n && (p[1 + n] == ' ' || p[1 + n] == '>' || p[1 + n] == '/' || p[1 + n] == '\t' || p[1 + n] == '\n' || p[1 + n] == '\r')) return p;
    }
    return 0;
}
// An attribute of the first <tag> element: <TimeCreated SystemTime='...'/>
inline bool hp_xml_attr(const wchar_t* x, const wchar_t* tag, const wchar_t* attr, wchar_t* out, int cap) {
    out[0] = 0;
    const wchar_t* e = hp_xml_elem(x, tag); if (!e) return false;
    const wchar_t* end = e; while (*end && *end != '>') end++;
    int n = wlen(attr);
    for (const wchar_t* p = e + 1; p < end; p++) {
        if ((p[-1] != ' ' && p[-1] != '\t' && p[-1] != '\n') || !wstarts_ci(p, attr) || p[n] != '=') continue;
        wchar_t q = p[n + 1];
        if (q != '\'' && q != '"') return false;
        hp_xml_copy(p + n + 2, q, out, cap);
        return true;
    }
    return false;
}
// The text of the first <tag>text</tag>.
inline bool hp_xml_text(const wchar_t* x, const wchar_t* tag, wchar_t* out, int cap) {
    out[0] = 0;
    const wchar_t* e = hp_xml_elem(x, tag); if (!e) return false;
    while (*e && *e != '>') e++;
    if (!*e || e[-1] == '/') return true;   // empty element
    hp_xml_copy(e + 1, '<', out, cap);
    return true;
}
// <Data Name='name'>text</Data> inside EventData; name 0: the first Data element, named or not.
inline bool hp_xml_data(const wchar_t* x, const wchar_t* name, wchar_t* out, int cap) {
    out[0] = 0;
    for (const wchar_t* p = x; (p = hp_xml_elem(p, L"Data")) != 0; p++) {
        const wchar_t* end = p; while (*end && *end != '>') end++;
        if (!*end) return false;
        if (name) {
            wchar_t nm[64]; nm[0] = 0;
            const wchar_t* a = hp_find(p, L"Name=");
            if (!a || a > end) continue;
            wchar_t q = a[5]; if (q != '\'' && q != '"') continue;
            hp_xml_copy(a + 6, q, nm, 64);
            if (!weq(nm, name)) continue;
        }
        if (end[-1] == '/') return true;
        hp_xml_copy(end + 1, '<', out, cap);
        return true;
    }
    return false;
}
inline int hp_xml_int(const wchar_t* x, const wchar_t* tag) {   // <EventID Qualifiers='...'>41</EventID> -> 41
    wchar_t t[24]; if (!hp_xml_text(x, tag, t, 24) || !t[0]) return -1;
    int v = 0; for (const wchar_t* p = t; *p >= '0' && *p <= '9'; p++) v = v * 10 + (*p - '0');
    return v;
}
// "0x00000116 (0x..., ...)", "0x116" or a decimal number -> value
inline bool hp_num_parse(const wchar_t* s, u32& v) {
    v = 0; if (!s) return false;
    while (*s == ' ') s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2; int n = 0;
        for (; *s; s++, n++) {
            int dg = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
            if (dg < 0) break;
            v = v * 16 + (u32)dg;
        }
        return n > 0;
    }
    if (*s < '0' || *s > '9') return false;
    for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (u32)(*s - '0');
    return true;
}

// ---- what the events mean
inline const wchar_t* hp_bugcheck_name(u32 c) {
    switch (c) {
    case 0x0A: return L"IRQL_NOT_LESS_OR_EQUAL";              case 0x1A: return L"MEMORY_MANAGEMENT";
    case 0x1E: return L"KMODE_EXCEPTION_NOT_HANDLED";         case 0x19: return L"BAD_POOL_HEADER";
    case 0x3B: return L"SYSTEM_SERVICE_EXCEPTION";            case 0x50: return L"PAGE_FAULT_IN_NONPAGED_AREA";
    case 0x77: return L"KERNEL_STACK_INPAGE_ERROR";           case 0x7A: return L"KERNEL_DATA_INPAGE_ERROR";
    case 0x7E: return L"SYSTEM_THREAD_EXCEPTION_NOT_HANDLED"; case 0x7F: return L"UNEXPECTED_KERNEL_MODE_TRAP";
    case 0x9C: return L"MACHINE_CHECK_EXCEPTION";             case 0x9F: return L"DRIVER_POWER_STATE_FAILURE";
    case 0xA0: return L"INTERNAL_POWER_ERROR";                case 0xC2: return L"BAD_POOL_CALLER";
    case 0xD1: return L"DRIVER_IRQL_NOT_LESS_OR_EQUAL";       case 0xEF: return L"CRITICAL_PROCESS_DIED";
    case 0xF4: return L"CRITICAL_OBJECT_TERMINATION";         case 0x101: return L"CLOCK_WATCHDOG_TIMEOUT";
    case 0x116: return L"VIDEO_TDR_FAILURE";                  case 0x117: return L"VIDEO_TDR_TIMEOUT_DETECTED";
    case 0x119: return L"VIDEO_SCHEDULER_INTERNAL_ERROR";     case 0x124: return L"WHEA_UNCORRECTABLE_ERROR";
    case 0x133: return L"DPC_WATCHDOG_VIOLATION";             case 0x139: return L"KERNEL_SECURITY_CHECK_FAILURE";
    case 0x13A: return L"KERNEL_MODE_HEAP_CORRUPTION";        case 0x154: return L"UNEXPECTED_STORE_EXCEPTION";
    case 0x164: return L"WIN32K_CRITICAL_FAILURE";            case 0x1E0: return L"FATAL_ABNORMAL_RESET_ERROR";
    default: return 0;
    }
}
// What a stop code usually points at, in plain words (0 when there's nothing specific to say).
inline const wchar_t* hp_bugcheck_hint(u32 c) {
    switch (c) {
    case 0x116: case 0x117: case 0x119: return L"usually the graphics driver or an unstable graphics card overclock";
    case 0x124: case 0x9C: case 0x101: return L"a hardware error: often an unstable CPU or memory overclock, too little voltage, or heat";
    case 0x1A: case 0x50: case 0x19: case 0x13A: return L"often memory: an unstable memory overclock (XMP/EXPO) or a failing module, sometimes a driver";
    case 0x7A: case 0x77: case 0x154: return L"often the drive or its cable, or the page file";
    case 0x9F: case 0xA0: return L"a driver that mishandled sleep or wake";
    case 0x133: return L"a driver that took too long, often storage or network";
    case 0xEF: case 0xF4: return L"a critical Windows process ended, often damaged system files or the drive";
    default: return 0;
    }
}
inline const wchar_t* hp_whea_kind(int id) {   // where a hardware error came from
    switch (id) {
    case 17: return L"a PCI Express link";
    case 18: case 19: return L"the processor";
    case 47: return L"memory";
    default: return 0;
    }
}
inline const wchar_t* hp_disk_event(const wchar_t* provider, int id) {
    if (weq(provider, L"disk")) switch (id) {
        case 7: return L"bad block on a disk";        case 11: return L"disk controller error";
        case 51: return L"error during paging";       case 153: return L"read or write had to be retried";
        case 52: return L"drive predicts failure";
    }
    if (weq(provider, L"Ntfs") || weq(provider, L"Microsoft-Windows-Ntfs")) switch (id) {
        case 55: return L"file system corruption found"; case 98: return L"volume needs repair";
        case 137: return L"file system transaction error"; case 140: return L"couldn't write file system log";
    }
    return 0;
}
inline const wchar_t* hp_problem_text(int code) {
    switch (code) {
    case 1: return L"isn't configured correctly";             case 3: return L"its driver may be damaged, or Windows is low on memory";
    case 10: return L"can't start";                            case 12: return L"can't get the resources it needs";
    case 14: return L"needs a restart to work";                case 18: return L"its drivers need reinstalling";
    case 19: return L"its settings in the registry are damaged"; case 21: return L"Windows is removing it";
    case 22: return L"is disabled";                            case 24: return L"isn't present or isn't working";
    case 28: return L"has no driver installed";                case 29: return L"is turned off in the firmware";
    case 31: return L"isn't working: its driver couldn't load"; case 32: return L"its driver is disabled";
    case 33: case 34: case 35: return L"Windows can't set up its resources";
    case 37: return L"its driver failed to start";             case 38: return L"an old copy of its driver is still loaded";
    case 39: return L"its driver is missing or damaged";       case 40: return L"its driver's settings are damaged";
    case 41: return L"its driver loaded but can't find it";    case 42: return L"is listed twice";
    case 43: return L"was stopped after reporting problems";   case 44: return L"was shut down by a program";
    case 47: return L"is prepared for safe removal";           case 48: return L"its driver is blocked for known problems";
    case 49: return L"the registry is too large";              case 50: return L"Windows can't apply all its settings";
    case 51: return L"is waiting on another device";           case 52: return L"its driver isn't signed";
    case 53: return L"is reserved by the kernel debugger";     case 54: return L"failed and is being reset";
    default: return L"has a problem";
    }
}

// ---- battery (BATTERY_INFORMATION, 36 bytes; BATTERY_STATUS, 16 bytes)
// BATTERY_INFORMATION: Capabilities @0, Technology @4, Chemistry[4] @8, DesignedCapacity @12,
// FullChargedCapacity @16, DefaultAlert1 @20, DefaultAlert2 @24, CriticalBias @28, CycleCount @32.
struct HpBatInfo { u32 caps; u8 tech; u8 chem[4]; u32 design, full, alert1, alert2, bias, cycles; };
inline u32 hp_rd32(const u8* b) { return (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24); }
inline bool hp_battery_info(const u8* b, u32 n, HpBatInfo& o) {
    mem_zero(&o, sizeof o);
    if (n < 36) return false;
    o.caps = hp_rd32(b); o.tech = b[4]; for (int i = 0; i < 4; i++) o.chem[i] = b[8 + i];
    o.design = hp_rd32(b + 12); o.full = hp_rd32(b + 16); o.alert1 = hp_rd32(b + 20); o.alert2 = hp_rd32(b + 24);
    o.bias = hp_rd32(b + 28); o.cycles = hp_rd32(b + 32);
    return true;
}
struct HpBatStatus { u32 state, capacity, voltage; int rate; };
inline bool hp_battery_status(const u8* b, u32 n, HpBatStatus& o) {
    mem_zero(&o, sizeof o);
    if (n < 16) return false;
    o.state = hp_rd32(b); o.capacity = hp_rd32(b + 4); o.voltage = hp_rd32(b + 8); o.rate = (int)hp_rd32(b + 12);
    return true;
}
// Chemistry code (four ASCII characters, not terminated) to a name.
inline void hp_chemistry(const u8* c, wchar_t* out, int cap) {
    wchar_t t[5]; int k = 0;
    for (int i = 0; i < 4; i++) if (c[i] > 0x20 && c[i] < 0x7F) t[k++] = (wchar_t)c[i];
    t[k] = 0;
    const wchar_t* name = 0;
    if (wstarts_ci(t, L"LION") || wstarts_ci(t, L"Li-I") || wstarts_ci(t, L"LI-I")) name = L"Lithium-ion";
    else if (wstarts_ci(t, L"LiP") || wstarts_ci(t, L"LIPO")) name = L"Lithium polymer";
    else if (wstarts_ci(t, L"PbAc")) name = L"Lead acid";
    else if (wstarts_ci(t, L"NiCd")) name = L"Nickel cadmium";
    else if (wstarts_ci(t, L"NiMH")) name = L"Nickel metal hydride";
    else if (wstarts_ci(t, L"NiZn")) name = L"Nickel zinc";
    else if (wstarts_ci(t, L"RAM")) name = L"Rechargeable alkaline";
    wcopy(out, cap, name ? name : t);
}

// ---- score
enum { HK_OK, HK_INFO, HK_WARN, HK_BAD };
// 100 minus 12 per problem and 4 per thing to look at; any problem keeps it under 60 and anything to look
// at under 90, so the number never says "fine" while a card says otherwise.
inline int hp_score(int bad, int warn) {
    int s = 100 - 12 * bad - 4 * warn;
    if (bad && s > 59) s = 59;
    if (!bad && warn && s > 89) s = 89;
    return s < 0 ? 0 : s;
}
inline const wchar_t* hp_verdict(int bad, int warn) {
    return bad ? L"Needs attention" : warn ? L"Good, with a few things to look at" : L"Everything looks healthy";
}
