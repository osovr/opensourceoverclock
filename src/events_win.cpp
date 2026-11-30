// Recent critical and error entries from the Windows System and Application logs, plus a count of failed sign-ins
// (Security log, which needs administrator rights), for the dashboard's event page. Read only. Uses the Windows Event
// Log API (wevtapi.dll), whose functions are plain C calls. Results are cached for a few seconds so a phone polling
// doesn't make the PC re-read its logs each time.
#include "win.h"
#include "remoteext.h"

typedef HANDLE (WINAPI *EvtQuery_t)(HANDLE, const wchar_t*, const wchar_t*, DWORD);
typedef BOOL   (WINAPI *EvtNext_t)(HANDLE, DWORD, HANDLE*, DWORD, DWORD, DWORD*);
typedef BOOL   (WINAPI *EvtRender_t)(HANDLE, HANDLE, DWORD, DWORD, void*, DWORD*, DWORD*);
typedef BOOL   (WINAPI *EvtClose_t)(HANDLE);
typedef HANDLE (WINAPI *EvtOpenPublisherMetadata_t)(HANDLE, const wchar_t*, const wchar_t*, DWORD, DWORD);
typedef BOOL   (WINAPI *EvtFormatMessage_t)(HANDLE, HANDLE, DWORD, DWORD, void*, DWORD, DWORD, wchar_t*, DWORD*);
static struct { EvtQuery_t query; EvtNext_t next; EvtRender_t render; EvtClose_t close; EvtOpenPublisherMetadata_t openMeta; EvtFormatMessage_t fmt; bool tried, ok; } E;
enum { EVT_QUERY_CHANNEL = 1, EVT_QUERY_REVERSE = 0x200, EVT_RENDER_XML = 1, EVT_FORMAT_EVENT = 1, KEEP = 15, PER_CHANNEL = 12 };

static int wcmp_(const wchar_t* a, const wchar_t* b) { while (*a && *a == *b) { a++; b++; } return (int)*a - (int)*b; }
static int wcsncmp_(const wchar_t* a, const wchar_t* b, int n) { for (int i = 0; i < n; i++) { if (a[i] != b[i]) return 1; if (!a[i]) return 0; } return 0; }
struct Ev { wchar_t time[32]; wchar_t chan[16]; wchar_t src[64]; wchar_t msg[220]; int id, level; };

static bool load() {
    if (E.tried) return E.ok;
    E.tried = true;
    HMODULE m = LoadLibraryExW(L"wevtapi.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return false;
    E.query = (EvtQuery_t)GetProcAddress(m, "EvtQuery"); E.next = (EvtNext_t)GetProcAddress(m, "EvtNext");
    E.render = (EvtRender_t)GetProcAddress(m, "EvtRender"); E.close = (EvtClose_t)GetProcAddress(m, "EvtClose");
    E.openMeta = (EvtOpenPublisherMetadata_t)GetProcAddress(m, "EvtOpenPublisherMetadata"); E.fmt = (EvtFormatMessage_t)GetProcAddress(m, "EvtFormatMessage");
    E.ok = E.query && E.next && E.render && E.close;
    return E.ok;
}
// the text between <tag...> and </tag>, or an attribute value ('...'), from the event's XML
static bool xml_attr(const wchar_t* x, const wchar_t* tag, const wchar_t* attr, wchar_t* out, int cap) {
    int tl = wlen(tag);
    for (const wchar_t* p = x; *p; p++) {
        if (p[0] != '<' || wcsncmp_(p + 1, tag, tl) || (p[1 + tl] != ' ' && p[1 + tl] != '>' && p[1 + tl] != '/')) continue;
        const wchar_t* e = p; while (*e && *e != '>') e++;
        int al = wlen(attr);
        for (const wchar_t* q = p; q < e; q++) {
            if (q[0] == ' ' && !wcsncmp_(q + 1, attr, al) && q[1 + al] == '=') {
                const wchar_t* v = q + 2 + al; wchar_t quote = *v; if (quote != '\'' && quote != '"') return false; v++;
                int k = 0; while (v < e && *v != quote && k < cap - 1) out[k++] = *v++;
                out[k] = 0; return true;
            }
        }
        return false;
    }
    return false;
}
static bool xml_text(const wchar_t* x, const wchar_t* tag, wchar_t* out, int cap) {
    int tl = wlen(tag);
    for (const wchar_t* p = x; *p; p++) {
        if (p[0] != '<' || wcsncmp_(p + 1, tag, tl) || (p[1 + tl] != ' ' && p[1 + tl] != '>')) continue;
        const wchar_t* v = p; while (*v && *v != '>') v++;
        if (!*v || v[-1] == '/') return false;
        v++; int k = 0; while (*v && *v != '<' && k < cap - 1) out[k++] = *v++;
        out[k] = 0; return true;
    }
    return false;
}
static int to_int(const wchar_t* s) { int v = 0; for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (*s - '0'); return v; }

static int read_channel(const wchar_t* chan, Ev* out, int cap) {
    HANDLE q = E.query(0, chan, L"*[System[(Level=1 or Level=2) and TimeCreated[timediff(@SystemTime) <= 86400000]]]", EVT_QUERY_CHANNEL | EVT_QUERY_REVERSE);
    if (!q) return 0;
    int n = 0;
    static wchar_t xml[8192];
    while (n < cap) {
        HANDLE ev[4]; DWORD got = 0;
        if (!E.next(q, 4, ev, 1500, 0, &got) || !got) break;
        for (DWORD i = 0; i < got; i++) {
            if (n < cap) {
                DWORD used = 0, props = 0;
                if (E.render(0, ev[i], EVT_RENDER_XML, sizeof xml, xml, &used, &props)) {
                    Ev& e = out[n]; mem_zero(&e, sizeof e);
                    wchar_t t[16];
                    xml_attr(xml, L"TimeCreated", L"SystemTime", e.time, 32);
                    xml_attr(xml, L"Provider", L"Name", e.src, 64);
                    if (xml_text(xml, L"EventID", t, 16)) e.id = to_int(t);
                    if (xml_text(xml, L"Level", t, 16)) e.level = to_int(t);
                    wcopy(e.chan, 16, chan);
                    if (E.openMeta && E.fmt && e.src[0]) {   // the readable message needs the program's message table
                        HANDLE meta = E.openMeta(0, e.src, 0, 0, 0);
                        if (meta) {
                            static wchar_t msg[1024]; DWORD mu = 0;
                            if (E.fmt(meta, ev[i], 0, 0, 0, EVT_FORMAT_EVENT, 1024, msg, &mu)) {
                                int k = 0; for (int j = 0; msg[j] && k < 219; j++) { wchar_t c = msg[j]; e.msg[k++] = (c == '\r' || c == '\n' || c == '\t') ? L' ' : c; }
                                e.msg[k] = 0;
                            }
                            E.close(meta);
                        }
                    }
                    if (e.time[0]) n++;
                }
            }
            E.close(ev[i]);
        }
    }
    E.close(q);
    return n;
}
// failed sign-ins (event 4625) in the last 24 hours; -1 when the Security log can't be read (needs administrator)
static int failed_logons() {
    HANDLE q = E.query(0, L"Security", L"*[System[(EventID=4625) and TimeCreated[timediff(@SystemTime) <= 86400000]]]", EVT_QUERY_CHANNEL);
    if (!q) return -1;
    int n = 0;
    for (int guard = 0; guard < 50; guard++) {
        HANDLE ev[16]; DWORD got = 0;
        if (!E.next(q, 16, ev, 1500, 0, &got) || !got) break;
        for (DWORD i = 0; i < got; i++) E.close(ev[i]);
        n += (int)got; if (n >= 500) break;
    }
    E.close(q);
    return n;
}

static char g_cache[24 * 1024]; static int g_cacheN; static u64 g_cacheAt;
bool events_json(OB& b) {
    u64 now = GetTickCount64();
    if (g_cacheN && now - g_cacheAt < 10000) { b.s(g_cache); return true; }
    if (!load()) return false;
    static Ev all[2 * PER_CHANNEL];
    int n = read_channel(L"System", all, PER_CHANNEL);
    n += read_channel(L"Application", all + n, PER_CHANNEL);
    for (int i = 1; i < n; i++) { Ev t = all[i]; int j = i - 1; while (j >= 0 && wcmp_(all[j].time, t.time) < 0) { all[j + 1] = all[j]; j--; } all[j + 1] = t; }   // newest first
    if (n > KEEP) n = KEEP;
    int fl = failed_logons();
    OB c(g_cache, (int)sizeof g_cache);
    c.s("{\"ok\":true,\"failedLogons\":"); if (fl < 0) c.s("null"); else c.i(fl);
    c.s(",\"events\":[");
    for (int i = 0; i < n; i++) {
        if (i) c.c(',');
        c.s("{\"t\":").js(all[i].time).s(",\"ch\":").js(all[i].chan).s(",\"src\":").js(all[i].src).s(",\"id\":").u((u64)all[i].id).s(",\"lvl\":").u((u64)all[i].level).s(",\"msg\":").js(all[i].msg).c('}');
    }
    c.s("]}");
    if (c.over) return false;
    g_cacheN = c.n; g_cacheAt = now;
    b.s(g_cache);
    return true;
}

// ---- hardware errors (WHEA) in the last `secs` seconds, for the stability test. A processor or memory that is pushed too far often
// logs these (corrected or not) before anything visibly breaks. -1 when the log can't be read.
#include "stabrun.h"
int whea_count_recent(int secs) {
    if (!load()) return -1;
    if (secs < 1) secs = 1; if (secs > 86400 * 7) secs = 86400 * 7;
    wchar_t xp[200]; WB w(xp, 200);
    w.s(L"*[System[Provider[@Name='Microsoft-Windows-WHEA-Logger'] and TimeCreated[timediff(@SystemTime) <= ").u((u64)secs * 1000).s(L"]]]");
    HANDLE q = E.query(0, L"System", xp, EVT_QUERY_CHANNEL);
    if (!q) return -1;
    int n = 0;
    for (int guard = 0; guard < 20; guard++) {
        HANDLE ev[16]; DWORD got = 0;
        if (!E.next(q, 16, ev, 1500, 0, &got) || !got) break;
        for (DWORD i = 0; i < got; i++) E.close(ev[i]);
        n += (int)got; if (n >= 200) break;
    }
    E.close(q);
    return n;
}
