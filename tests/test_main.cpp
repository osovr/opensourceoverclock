// Linux unit tests for the portable code. Build: clang++ -fshort-wchar -std=c++17 -I../src ...
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hwdata.h"
#include "fanlogic.h"
#include "cpuregs.h"
#include "spd.h"
#include "stress.h"
#include "fwparse.h"
#include "emiparse.h"
#include "templog.h"
#include "storparse.h"
#include "healthparse.h"
#include "netparse.h"
#include "tbparse.h"
#include "live.h"
#include "qr.h"
#include "funnelparse.h"
#include "ovparse.h"
#include "handheld.h"
#include "sysperf.h"
#include "perfparse.h"
#include "gpuvendor.h"
#include "dramparse.h"
#include "fpsparse.h"
#include "dashparse.h"
#include "laptopparse.h"
#include "binparse.h"
#include "guardparse.h"
#include "smuparse.h"
#include "sioparse.h"
#include "peerproto.h"
#include "mediaparse.h"
#include "dropname.h"
#include "sha256.h"
#include "bench.h"
#include "stab.h"
#include "autotune.h"
#include "hist.h"
#include "slow.h"
#include "memguide.h"
#include "frame.h"
#include "msiec.h"
#include "playproto.h"
#include "padlayout.h"
#include "streamx.h"
#include "padmap.h"

void* mem_alloc(usize n) { return calloc(1, n ? n : 1); }
void* mem_realloc(void* p, usize n) { return realloc(p, n); }
void mem_free(void* p) { free(p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }

static int fails = 0, checks = 0;
static const char* narrow(const wchar_t* w) { static char b[8][256]; static int k; char* o = b[k++ & 7]; int i = 0; for (; w && w[i] && i < 255; i++) o[i] = (char)w[i]; o[i] = 0; return o; }
#define EQW(a, b) do { checks++; if (!weq(a, b)) { fails++; printf("FAIL %s:%d  got \"%s\" want \"%s\"\n", __FILE__, __LINE__, narrow(a), narrow(b)); } } while (0)
#define EQ(a, b) do { checks++; long long _a = (long long)(a), _b = (long long)(b); if (_a != _b) { fails++; printf("FAIL %s:%d  got %lld want %lld\n", __FILE__, __LINE__, _a, _b); } } while (0)

// --- SMBIOS builder ---
struct Tb { unsigned char d[4096]; int n = 0;
    void struct_(int type, int flen, const unsigned char* body, const char* const* strs, int ns) {
        int start = n; d[n++] = (unsigned char)type; d[n++] = (unsigned char)flen; d[n++] = 0; d[n++] = 0;
        for (int i = 4; i < flen; i++) d[n++] = body ? body[i] : 0;
        if (!ns) { d[n++] = 0; d[n++] = 0; return; }
        for (int i = 0; i < ns; i++) { int l = (int)strlen(strs[i]); memcpy(d + n, strs[i], l + 1); n += l + 1; }
        d[n++] = 0; (void)start;
    }
};

static void test_smbios() {
    Tb t;
    unsigned char b0[0x18] = {0}; b0[4] = 1; b0[5] = 2; b0[8] = 3;
    const char* s0[] = {"American Megatrends International, LLC.", "1.H0", "03/18/2026"};
    t.struct_(0, 0x18, b0, s0, 3);
    unsigned char b1[0x1B] = {0}; b1[4] = 1; b1[5] = 2;
    const char* s1[] = {"To Be Filled By O.E.M.", "MS-7D91"};
    t.struct_(1, 0x1B, b1, s1, 2);
    unsigned char b2[0x0F] = {0}; b2[4] = 1; b2[5] = 2; b2[6] = 3;
    const char* s2[] = {"Micro-Star International Co., Ltd.", "MAG Z790 TOMAHAWK WIFI (MS-7D91)", "1.0  "};
    t.struct_(2, 0x0F, b2, s2, 3);
    // empty slot
    unsigned char e[0x28] = {0}; e[0x10] = 1; const char* se[] = {"DIMMA1"};
    t.struct_(17, 0x28, e, se, 1);
    // DDR5 16 GB, 4800 rated, 6000 configured, 1350 mV, rank 1
    unsigned char m[0x28] = {0};
    m[0x0C] = 0x00; m[0x0D] = 0x40;               // 16384 MB
    m[0x0E] = 0x09; m[0x10] = 1; m[0x11] = 2; m[0x12] = 0x22;
    m[0x15] = 0xC0; m[0x16] = 0x12;               // 4800
    m[0x17] = 3; m[0x18] = 4; m[0x1A] = 5; m[0x1B] = 0x01;
    m[0x20] = 0x70; m[0x21] = 0x17;               // 6000
    m[0x26] = 0x46; m[0x27] = 0x05;               // 1350 mV
    const char* sm[] = {"DIMMA2", "BANK 0", "04CD", "0A41C7E2", "F5-6000J3038F16G   "};
    t.struct_(17, 0x28, m, sm, 5);
    t.struct_(127, 4, 0, 0, 0);

    BoardInfo b; mem_zero(&b, sizeof b);
    EQ(smbios_parse(t.d, (u32)t.n, b), 1);
    EQW(b.biosVendor, L"American Megatrends International, LLC.");
    EQW(b.biosDate, L"2026-03-18");
    EQW(b.sysMfr, L"");
    EQW(b.sysProduct, L"MS-7D91");
    EQW(b.boardProduct, L"MAG Z790 TOMAHAWK WIFI (MS-7D91)");
    EQW(b.boardVersion, L"1.0");
    EQ(b.slots, 2); EQ(b.dimmCount, 1); EQ(b.totalMB, 16384);
    EQW(b.dimm[0].locator, L"DIMMA2"); EQW(b.dimm[0].manufacturer, L"G.Skill");
    EQW(b.dimm[0].part, L"F5-6000J3038F16G");
    EQ(b.dimm[0].speed, 4800); EQ(b.dimm[0].confSpeed, 6000); EQ(b.dimm[0].confVoltage_mV, 1350); EQ(b.dimm[0].ranks, 1);
    EQW(mem_type_name(b.dimm[0].memType), L"DDR5");

    BoardInfo bad; mem_zero(&bad, sizeof bad);
    unsigned char junk[3] = {1, 2, 3};
    EQ(smbios_parse(junk, 3, bad), 0);
    unsigned char trunc[6] = {17, 0x40, 0, 0, 0, 0};   // claims a longer structure than the buffer
    EQ(smbios_parse(trunc, 6, bad), 0);
}

static void test_format() {
    wchar_t b[64];
    { WB w(b, 64); w.th(15840); EQW(b, L"15,840"); }
    { WB w(b, 64); w.th(0); EQW(b, L"0"); }
    { WB w(b, 64); w.th(1000000); EQW(b, L"1,000,000"); }
    { WB w(b, 64); w.f(5586.45, 1, true); EQW(b, L"5,586.5"); }
    { WB w(b, 64); w.f(1.3125, 3); EQW(b, L"1.313"); }
    { WB w(b, 64); w.f(-0.5, 0); EQW(b, L"-1"); }
    { WB w(b, 64); w.signed_(120).s(L" / ").signed_(-40).s(L" / ").signed_(0); EQW(b, L"+120 / \x2212" L"40 / 0"); }
    { WB w(b, 64); w.hex(0xB7, 1); EQW(b, L"B7"); }
    { WB w(b, 64); w.hex(0x2783, 4); EQW(b, L"2783"); }
    { WB w(b, 8); w.s(L"overflowing text"); EQW(b, L"overflo"); }
}

static void test_brand() {
    struct C { const char* in; const char* out; };
    C cases[] = {
        {"12th Gen Intel(R) Core(TM) i7-12700K", "Intel Core i7-12700K"},
        {"Intel(R) Core(TM) i7-14700K", "Intel Core i7-14700K"},
        {"Intel(R) Core(TM) i7-9700K CPU @ 3.60GHz", "Intel Core i7-9700K"},
        {"AMD Ryzen 7 7800X3D 8-Core Processor           ", "AMD Ryzen 7 7800X3D"},
        {"AMD Ryzen 9 7940HS w/ Radeon 780M Graphics", "AMD Ryzen 9 7940HS"},
        {"Intel(R) Core(TM) Ultra 9 285K", "Intel Core Ultra 9 285K"},
    };
    for (C& c : cases) { wchar_t w[80]; acopy(w, 80, c.in); cpu_clean_brand(w); wchar_t e[80]; acopy(e, 80, c.out); EQW(w, e); }

    CpuInfo ci; mem_zero(&ci, sizeof ci); ci.isIntel = true; ci.family = 6; ci.model = 0xB7;
    wcopy(ci.brand, 80, L"Intel Core i7-14700K"); cpu_lookup_codename(ci);
    EQW(ci.codename, L"Raptor Lake Refresh"); EQW(ci.socket, L"LGA1700"); EQW(ci.process, L"Intel 7");
    wcopy(ci.brand, 80, L"Intel Core i7-13700K"); cpu_lookup_codename(ci); EQW(ci.codename, L"Raptor Lake");
    ci.model = 0xBA; wcopy(ci.brand, 80, L"Intel Core i7-13700H"); cpu_lookup_codename(ci); EQW(ci.socket, L"Soldered (BGA)");
    CpuInfo a; mem_zero(&a, sizeof a); a.isAmd = true; a.family = 0x19; a.model = 0x61;
    wcopy(a.brand, 80, L"AMD Ryzen 7 7800X3D"); cpu_lookup_codename(a); EQW(a.codename, L"Raphael"); EQW(a.socket, L"AM5");
    a.family = 0x1A; a.model = 0x99; cpu_lookup_codename(a); EQW(a.codename, L"");
}

static void test_fans() {
    FanCurve c = {{30, 50, 65, 80, 90}, {25, 35, 55, 85, 100}};
    EQ(iround(curve_eval(c, 20)), 25); EQ(iround(curve_eval(c, 40)), 30); EQ(iround(curve_eval(c, 72.5)), 70);
    EQ(iround(curve_eval(c, 95)), 100);

    FanSettings s; mem_zero(&s, sizeof s); s.mode = FAN_CURVE; s.curve = c; s.hysteresisC = 3; s.downStep = 5;
    FanState st = {-1, 0, 0};
    EQ(fan_step(s, st, true, 40, 90, 30, 1), 30);             // clamps to card minimum
    EQ(fan_step(s, st, true, 72.5, 90, 30, 1), 70);           // speeds up immediately
    EQ(fan_step(s, st, true, 71, 90, 30, 1), 70);             // within hysteresis: holds
    EQ(fan_step(s, st, true, 60, 90, 30, 1), 65);             // past hysteresis: steps down 5%/s
    EQ(fan_step(s, st, true, 60, 90, 30, 1), 60);
    EQ(fan_step(s, st, true, 91, 90, 30, 1), 100);            // full-speed override
    EQ(fan_step(s, st, false, 0, 90, 30, 1), 100);            // lost reading keeps last speed
    FanState st2 = {50, 60, 0};
    EQ(fan_step(s, st2, false, 0, 90, 30, 1), 50);
    EQ(fan_step(s, st2, false, 0, 90, 30, 1), 50);
    EQ(fan_step(s, st2, false, 0, 90, 30, 1), 100);           // 3 s without a reading: full speed
    s.mode = FAN_AUTO; EQ(fan_step(s, st2, true, 50, 90, 30, 1), -1);
    s.mode = FAN_FIXED; s.fixedPct = 10; FanState st3 = {-1, 0, 0};
    EQ(fan_step(s, st3, true, 50, 90, 30, 1), 30);            // fixed below card minimum is raised

    FanCurve bad = {{50, 40, 40, 120, 130}, {10, 20, 200, 50, 60}};
    curve_fix(bad, 30);
    for (int i = 1; i < CURVE_PTS; i++) { checks++; if (bad.t[i] <= bad.t[i - 1]) { fails++; printf("FAIL curve order %d\n", i); } }
    EQ(bad.p[0], 30); EQ(bad.p[2], 100); EQ(bad.t[4], 100);
    FanCurve q; curve_preset(q, 0, 45); EQ(q.p[0], 45);
}


#define NEAR(a, b) do { checks++; double _a = (a), _b = (b); if (_a - _b > 1e-6 || _b - _a > 1e-6) { fails++; printf("FAIL %s:%d  got %.6f want %.6f\n", __FILE__, __LINE__, _a, _b); } } while (0)
static void test_cpuregs() {
    // Intel: TjMax 100 in bits 23:16 (0x64), TCC offset bits 29:24 ignored
    EQ(intel_tjmax(0x0A640000ull), 100);
    double t = 0;
    EQ(intel_dts_temp(0x88280000ull, 100, &t), 1); NEAR(t, 100 - 0x28);           // valid, 40 below TjMax -> 60
    EQ(intel_dts_temp(0x08280000ull, 100, &t), 0);                                 // valid bit clear
    EQ(intel_dts_temp(0x88280000ull, 0, &t), 0);                                   // no TjMax
    // IA32_PERF_STATUS: ratio 0x2D (45) -> 4500 MHz, VID 0x2666 / 8192 = 1.2
    u64 ps = (0x2666ull << 32) | (0x2D << 8);
    NEAR(intel_ratio_mhz(ps, 100.0), 4500); NEAR(intel_vid_volts(ps), 0x2666 / 8192.0);
    // RAPL units: typical 0xA0E03 -> power 1/8 W, energy 1/2^14 J
    NEAR(rapl_power_unit(0xA0E03), 0.125); NEAR(rapl_energy_unit(0xA0E03), 1.0 / 16384);
    NEAR(rapl_delta_joules(0xFFFFFFF0u, 0x10u, 1.0), 32);                         // counter wrapped
    // Power limits: PL1 45 W enabled, PL2 115 W enabled, unit 1/8 W, lock clear
    u64 lim = (u64)(45 * 8) | (1ull << 15) | ((u64)(115 * 8) << 32) | (1ull << 47) | (0x5Aull << 17);
    PowerLimits pl = intel_decode_limits(lim, 0.125);
    NEAR(pl.pl1W, 45); NEAR(pl.pl2W, 115); EQ(pl.pl1On, 1); EQ(pl.pl2On, 1); EQ(pl.locked, 0);
    u64 enc = intel_encode_limits(lim, 0.125, 35, 90);
    pl = intel_decode_limits(enc, 0.125);
    NEAR(pl.pl1W, 35); NEAR(pl.pl2W, 90);
    EQ((enc >> 17) & 0x7F, 0x5A);                                                   // time window kept
    EQ(intel_decode_limits(enc | (1ull << 63), 0.125).locked, 1);
    pl = intel_decode_limits(intel_encode_limits(0, 0.125, 5000, 5000), 0.125);   // clamps to the field
    NEAR(pl.pl1W, 0x7FFF * 0.125);
    // AMD Tctl: raw 0x0A000000 >> 21 = 80 -> 10 degrees; with range select bit 19 -> 10 - 49
    NEAR(amd_tctl(0x0A000000u), 10.0);
    NEAR(amd_tctl(0x50000000u), 640 * 0.125);                                       // 80 degrees
    NEAR(amd_tctl(0x50000000u | (1u << 19)), 80 - 49.0);
    NEAR(amd_tctl(0x50000000u | (3u << 16)), 80 - 49.0);
    EQ(amd_tctl_offset(L"AMD Ryzen 7 1800X Eight-Core Processor"), 20);
    EQ(amd_tctl_offset(L"AMD Ryzen 7 7800X3D 8-Core Processor"), 0);
    // CCD: valid bit 11, raw 0x3C0 = 960 * 0.125 - 49 = 71
    EQ(amd_ccd_temp(0x3C0u, &t), 0);
    EQ(amd_ccd_temp(0x800u | 0x3C0u, &t), 1); NEAR(t, 71);
    EQ(amd_ccd_temp_base(0x19, 0x21), 0x59954); EQ(amd_ccd_temp_base(0x19, 0x61), 0x59B08);
    EQ(amd_ccd_temp_base(0x19, 0x44), 0x59B00); EQ(amd_ccd_temp_base(0x17, 0x18), 0); EQ(amd_ccd_temp_base(0x1A, 0x44), 0x59B08);
    // Zen clock: FID 0x88 (136), DID 8 -> 3400 MHz; FID 0x8C, DID 0x0A -> 140/10*200 = 2800
    NEAR(amd_pstate_mhz(0x0888, 0x19), 3400); NEAR(amd_pstate_mhz(0x0A8C, 0x17), 2800);
    NEAR(amd_pstate_mhz(0x3E8, 0x1A), 5000);                                       // Zen 5: 1000 * 5 MHz
    // VID 0x20 -> 1.55 - 32 * 0.00625 = 1.35 V
    NEAR(amd_vid_volts(0x20ull << 14), 1.35);
    EQ(amd_vid_is_svi2(0x17, 0x71), 1); EQ(amd_vid_is_svi2(0x19, 0x21), 1); EQ(amd_vid_is_svi2(0x19, 0x61), 0);
}

static void test_gpu_rec() {
    GpuRec r = gpu_recommend(L"NVIDIA GeForce RTX 3060 Laptop GPU", true);
    EQ(r.known, 1); EQW(r.family, L"Ampere"); EQ(r.coreLo, 50); EQ(r.coreHi, 150); EQ(r.memLo, 300); EQ(r.memHi, 750);
    r = gpu_recommend(L"NVIDIA GeForce RTX 3080", false); EQ(r.memHi, 600);          // GDDR6X
    r = gpu_recommend(L"NVIDIA GeForce RTX 4070 SUPER", false); EQW(r.family, L"Ada Lovelace"); EQ(r.coreHi, 200);
    r = gpu_recommend(L"NVIDIA GeForce RTX 5090", false); EQ(r.coreLo, 150);
    r = gpu_recommend(L"NVIDIA GeForce GTX 1650", false); EQW(r.family, L"Turing");
    r = gpu_recommend(L"NVIDIA GeForce GTX 1080 Ti", false); EQW(r.family, L"Pascal");
    r = gpu_recommend(L"NVIDIA RTX A2000", false); EQW(r.family, L"workstation");
    r = gpu_recommend(L"NVIDIA TITAN V", false); EQ(r.known, 0); EQ(r.coreHi, 75);
}

// DDR5 SPD base fields (JESD400-5 layout) on a synthetic image.
static void test_spd_temp() {
    double c = 0;
    EQ(spd5_temp_c(0x64, 0x01, &c), 1); EQ((int)(c * 4), 89);   // 0x0164 >> 2 = 89 -> 22.25 C
    EQ(spd5_temp_c(0x00, 0x00, &c), 1); EQ((int)(c * 4), 0);
    EQ(spd5_temp_c(0xFC, 0x1F, &c), 1); EQ((int)(c * 4), -1);   // all ones in the 11 bits = -0.25 C
    EQ(spd5_temp_c(0x00, 0x1C, &c), 0);                         // -64 C: not a real reading
}
static void test_spd() {
    u8 b[640]; memset(b, 0, sizeof b);
    b[0] = 0x20; b[2] = 0x12; b[3] = 0x03; b[4] = 0x04; b[5] = (1 << 5) | 0x02; b[6] = 0x20; b[7] = (2 << 5) | 1;
    b[20] = 0xA0; b[21] = 0x01; b[24] = 0x3C; b[30] = 0xB6; b[31] = 0x35; b[234] = 1 << 3; b[235] = 0x01;
    b[512] = 0xAD; b[513] = 0x80; b[515] = 0x24; b[516] = 0x18; b[517] = 1; b[518] = 2; b[519] = 3; b[520] = 4;
    memcpy(&b[521], "ABCDEF", 6); for (int i = 527; i < 551; i++) b[i] = ' ';
    SpdInfo s; EQ(spd5_decode(b, 640, s), 1);
    EQ(s.sizeBytes, 512); EQ(s.moduleType, 3); EQ(s.densityGb, 16); EQ(s.ioWidth, 8);
    EQ(s.bankGroups, 4); EQ(s.banksPerGroup, 2); EQ(s.rowBits, 18); EQ(s.colBits, 11); EQ(s.ranks, 2); EQ(s.busWidth, 16);
    EQ(s.baseMTs, 4800); EQ(s.casMin, 24); EQ(s.casMax, 30); EQ(s.tAAps, 13750); EQ(s.year, 2024); EQ(s.week, 18);
    EQ(s.serial, 0x04030201u); EQ(s.moduleMfgId, 0x80AD); EQ(strcmp(s.part, "ABCDEF"), 0);
    b[2] = 0x0C; SpdInfo d; EQ(spd5_decode(b, 640, d), 0);   // DDR4 is not decoded as DDR5
    EQ(spd5_decode(b, 500, d), 0);                            // too short
}

// Stress test protective stop: sustained heat only, package and cores must agree.
static int stress_run(const double* pkg, const double* core, int n, bool hp, bool hc, double dt, StressHot* out = 0) {
    StressHot h; memset(&h, 0, sizeof h);
    for (int i = 0; i < n; i++) if (stress_hot_step(h, hp, pkg[i], hc, core[i], 95, dt, 5)) { if (out) *out = h; return i + 1; }
    if (out) *out = h; return 0;
}
static void test_stress_stop() {
    { double p[] = {100, 85, 86, 84}, c[] = {99, 84, 85, 83}; EQ(stress_run(p, c, 4, true, true, 1), 0); }
    { double p[] = {100, 100, 100, 86, 85, 85}, c[] = {98, 99, 97, 84, 84, 83}; EQ(stress_run(p, c, 6, true, true, 1), 0); }
    { double p[] = {97, 97, 98, 97, 96, 97}, c[] = {96, 95, 97, 96, 95, 96}; EQ(stress_run(p, c, 6, true, true, 1), 5); }
    { double p[10], c[10]; for (int i = 0; i < 10; i++) { p[i] = 100; c[i] = 70; }
      StressHot h; EQ(stress_run(p, c, 10, true, true, 1, &h), 0); EQ(h.spikes, 10); EQ((int)h.spikeCore, 70); }
    { double p[] = {96, 96, 96, 96, 96}, c[5] = {0}; EQ(stress_run(p, c, 5, true, false, 1), 5); }
    { double p[] = {0, 0, 0, 0, 0}, c[] = {96, 96, 96, 96, 96}; EQ(stress_run(p, c, 5, false, true, 1), 5); }
    { double p[] = {97, 97, 97}, c[] = {96, 96, 96}; EQ(stress_run(p, c, 3, true, true, 5), 2); }
    { double p[] = {97, 97, 97, 97, 90, 97, 97, 97, 97}, c[] = {96, 96, 96, 96, 89, 96, 96, 96, 96}; EQ(stress_run(p, c, 9, true, true, 1), 0); }
}

// Dell DDV fan and thermal buffers, AWCC argument packing and mode names.
static void test_dell_fw() {
    const u8 fans[] = {0x00, 0x10, 0x0E, 0x02, 0xB8, 0x0B, 0x00, 0x00, 0x00, 0xFF};   // CPU 3600, video 3000, CPU 0
    BoardFan f[8]; EQ(ddv_parse_fans(fans, sizeof fans, f, 8), 3);
    EQW(f[0].label, L"CPU fan"); EQ(f[0].rpm, 3600); EQW(f[1].label, L"Video fan"); EQ(f[1].rpm, 3000); EQW(f[2].label, L"CPU fan 2");
    const u8 bad[] = {0x00, 0x10, 0x0E, 0x02};                                       // no terminator
    EQ(ddv_parse_fans(bad, sizeof bad, f, 8), -1);
    const u8 temps[] = {0x00, 55, 30, 90, 0, 0x11, 48, 30, 80, 0, 0x52, 0, 0, 0, 0, 0x99, 41, 20, 60, 0, 0xFF};
    BoardTemp t[16]; EQ(ddv_parse_temps(temps, sizeof temps, t, 16), 3);   // the SODIMM sensor reads 0 and is skipped
    EQW(t[0].label, L"CPU"); EQ(t[0].c, 55); EQW(t[1].label, L"Video"); EQW(t[2].label, L"Sensor"); EQ(t[2].c, 41);
    const u8 neg[] = {0x44, 0xF6, 0, 0, 0, 0xFF};                                    // -10 C: not a reading
    EQ(ddv_parse_temps(neg, sizeof neg, t, 16), 0);
    EQ(awcc_arg(AWCC_SET_MODE, 0xA0), 0xA001); EQ(awcc_arg(AWCC_FAN_SENSOR_ID, 0x32, 1), 0x013202);
    EQ(awcc_failed(0xFFFFFFFFu), 1); EQ(awcc_failed(0xFFFFFFFEu), 1); EQ(awcc_failed(0xA4), 0);
    AwccDesc d; EQ(awcc_desc(0x05000402u, d), 1); EQ(d.fans, 2); EQ(d.temps, 4); EQ(d.unknown, 0); EQ(d.modes, 5);
    EQ(awcc_desc(0x00004002u, d), 0);                                               // 64 temperature sensors: malformed
    EQW(awcc_mode_name(0xA4), L"Performance"); EQW(awcc_mode_name(0x97), L"Balanced"); EQ(awcc_mode_name(0x00) == 0, 1); EQ(awcc_mode_name(0xAB) == 0, 1);
}

// Energy Meter Interface metadata: V2 channel walk with odd-length names, V1, and the power formula.
static void put16(u8* p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8* p, u32 v) { for (int i = 0; i < 4; i++) p[i] = (u8)(v >> (8 * i)); }
static u32 put_ch(u8* md, u32 off, u32 unit, const char* name, int extra) {
    int n = (int)strlen(name); u16 bytes = (u16)(2 * n + 2 + extra);
    put32(md + off, unit); put16(md + off + 4, bytes);
    for (int i = 0; i < n; i++) put16(md + off + 6 + 2 * i, (u16)name[i]);
    put16(md + off + 6 + 2 * n, 0);
    return off + 6 + bytes;
}
static void test_emi() {
    u8 md[512]; memset(md, 0, sizeof md);
    put16(md + 66, 3);
    u32 off = put_ch(md, 68, 0, "RAPL_Package0_PP0", 1);   // odd byte count pushes the next channel off alignment
    off = put_ch(md, off, 0, "RAPL_Package0_PKG", 0);
    off = put_ch(md, off, 0, "RAPL_Package0_DRAM", 0);
    int count = 0; EQ(emi_pkg_channel(md, off, 2, &count), 1); EQ(count, 3);
    EQ(emi_pkg_channel(md, off - 10, 2, &count), 1); EQ(count, 3);           // metadata cut short: still 3 measurements
    EQ(emi_pkg_channel(md, 68 + 6 + 36 + 1, 2, &count), -1);              // cut before the package channel
    u8 m2[512]; memset(m2, 0, sizeof m2); put16(m2 + 66, 1); u32 o2 = put_ch(m2, 68, 0, "Battery", 0);
    EQ(emi_pkg_channel(m2, o2, 2, &count), -1);
    u8 v1[256]; memset(v1, 0, sizeof v1); put32(v1, 0); put16(v1 + 70, 36);
    const char* nm = "RAPL_Package0_PKG"; for (int i = 0; nm[i]; i++) put16(v1 + 72 + 2 * i, (u16)nm[i]);
    EQ(emi_pkg_channel(v1, 72 + 36, 1, &count), 0); EQ(count, 1);
    double w = 0;
    // 1 s apart (10,000,000 x 100 ns), 25 W = 25 J = 25 / 3.6e-9 pWh
    EQ(emi_watts(1000, 0, 1000 + 6944444444ull, 10000000, &w), 1); NEAR(w, 6944444444.0 * 3.6e-9);
    EQ(emi_watts(5, 10, 4, 20, &w), 0); EQ(emi_watts(5, 10, 6, 10, &w), 0);
}

// Whole-session temperature history: raw samples, merged buckets, gaps and stats.
static TempHistory g_th;
static void test_templog() {
    TempHistory& h = g_th; th_reset(h);
    h.warn[TS_CPU] = 90;
    for (int i = 0; i < 100; i++) {                      // 100 s at 1 s; graphics card missing for 20 s
        float v[TS_N] = {60.0f + (i == 50 ? 35 : 0), 70, 50}; u8 ok = 7;
        if (i >= 40 && i < 60) ok &= ~(1 << TS_GPU);
        th_add(h, (float)i, v, ok, 1);
    }
    ThPt pts[2000];
    EQ(th_query(h, TS_CPU, 0, 99, pts, 2000), 100);
    EQ(th_query(h, TS_GPU, 0, 99, pts, 2000), 80);       // the gap has no points
    EQ(th_query(h, TS_CPU, 0, 99, pts, 10), 10);         // one per column
    ThStat st; th_stats(h, TS_CPU, 0, 99, st);
    EQ(st.any, 1); EQ(st.nowOk, 1); EQ((int)st.now, 60); EQ((int)st.hi, 95); EQ((int)st.hiT, 50); EQ((int)st.aboveSec, 1);
    EQ((int)(st.avg * 100 + 0.5f), 6035);
    th_stats(h, TS_CORE, 0, 99, st); EQ((int)st.hi, 70); EQ((int)st.aboveSec, 0);
    // A 30-hour session at 5 s: buckets merge, memory stays fixed, the early spike is still found.
    th_reset(h); h.warn[TS_CPU] = 90;
    int n = 30 * 3600 / 5;
    for (int i = 0; i < n; i++) {
        float t = i * 5.0f; float v[TS_N] = {t == 500 ? 99.0f : 55.0f, 0, 0};
        th_add(h, t, v, 1, 5);
    }
    EQ(h.bN <= TH_BUCKETS, 1); EQ(h.bucketSec > 5, 1); EQ(h.rawN, TH_RAW);
    EQ(th_raw_covers(h, 0), 0); EQ(th_raw_covers(h, h.lastT - 3600), 1);
    int q = th_query(h, TS_CPU, 0, h.lastT, pts, 800);
    EQ(q > 700 && q <= 800, 1);
    th_stats(h, TS_CPU, 0, h.lastT, st);
    EQ((int)st.hi, 99); EQ(st.hiT < 600 + h.bucketSec, 1); EQ((int)st.aboveSec, 5); NEAR(st.avg, 55.0 + 44.0 / n);
    th_stats(h, TS_CPU, h.lastT - 300, h.lastT, st);     // a recent window comes from the raw samples
    EQ((int)st.hi, 55); EQ(st.nowOk, 1);
    // Stress test spans
    th_span_begin(h, 10); th_span_begin(h, 12); EQ(h.spanN, 1); th_span_end(h, 20); EQ((int)h.span[0].t1, 20);
}

// Storage: descriptors, NVMe and ATA identify data, health logs, SMART, partitions, activity counters.
static void put16(unsigned char* b, int o, unsigned v) { b[o] = (unsigned char)v; b[o + 1] = (unsigned char)(v >> 8); }
static void put32(unsigned char* b, int o, unsigned v) { put16(b, o, v & 0xFFFF); put16(b, o + 2, v >> 16); }
static void put64(unsigned char* b, int o, unsigned long long v) { put32(b, o, (unsigned)v); put32(b, o + 4, (unsigned)(v >> 32)); }
static void putstr(unsigned char* b, int o, const char* s, int n, bool swap = false) {   // space padded
    for (int i = 0; i < n; i++) { int k = swap ? (i ^ 1) : i; b[o + k] = (unsigned char)(i < (int)strlen(s) ? s[i] : ' '); }
}
static StorDisk g_sd;
static void test_storage() {
    // STORAGE_DEVICE_DESCRIPTOR
    unsigned char d[512]; memset(d, 0, sizeof d);
    put32(d, 0, 40); put32(d, 4, 200); d[10] = 0; put32(d, 28, 17);
    put32(d, 12, 40); memcpy(d + 40, "NVMe", 5);
    put32(d, 16, 48); memcpy(d + 48, "Samsung SSD 990 PRO 2TB", 24);
    put32(d, 20, 80); memcpy(d + 80, "4B2QJXD7", 9);
    put32(d, 24, 96); memcpy(d + 96, "  0025_38B1_31A2_3C4D.", 23);
    SpDesc ds; EQ(sp_device_desc(d, sizeof d, ds), 1);
    EQ(ds.bus, 17); EQW(ds.vendor, L""); EQW(ds.product, L"Samsung SSD 990 PRO 2TB"); EQW(ds.rev, L"4B2QJXD7"); EQW(ds.serial, L"0025_38B1_31A2_3C4D.");
    wchar_t model[64]; sp_model(ds, model, 64); EQW(model, L"Samsung SSD 990 PRO 2TB");
    wcopy(ds.vendor, 24, L"WD"); wcopy(ds.product, 64, L"Elements 25A2"); sp_model(ds, model, 64); EQW(model, L"WD Elements 25A2");
    wcopy(ds.vendor, 24, L"Samsung"); wcopy(ds.product, 64, L"Samsung Portable SSD T7"); sp_model(ds, model, 64); EQW(model, L"Samsung Portable SSD T7");
    put32(d, 4, 20); EQ(sp_device_desc(d, sizeof d, ds), 0);          // implausible size
    // protocol-specific reply
    unsigned char pr[48 + 512]; memset(pr, 0, sizeof pr);
    put32(pr, 0, 48); put32(pr, 4, 48); put32(pr, 8 + 16, 40); put32(pr, 8 + 20, 512);
    EQ(sp_proto_data(pr, sizeof pr, 512) == pr + 48, 1);
    EQ(sp_proto_data(pr, sizeof pr, 1024) == 0, 1);                  // asked for more than was returned
    put32(pr, 8 + 16, 100); EQ(sp_proto_data(pr, sizeof pr, 512) == 0, 1);   // data would run past the buffer
    put32(pr, 8 + 16, 40); put32(pr, 0, 40); EQ(sp_proto_data(pr, sizeof pr, 512) == 0, 1);

    // NVMe Identify Controller
    static unsigned char id[4096]; memset(id, 0, sizeof id);
    put16(id, 0, 0x144D); put16(id, 2, 0x144D);
    putstr(id, 4, "S6Z2NJ0W123456X", 20); putstr(id, 24, "Samsung SSD 990 PRO 2TB", 40); putstr(id, 64, "4B2QJXD7", 8);
    put32(id, 80, 0x00020000); put16(id, 266, 355); put16(id, 268, 358); put64(id, 280, 2000398934016ull); put32(id, 516, 1);
    SpNvmeId ni; EQ(sp_nvme_identify(id, ni), 1);
    EQW(ni.model, L"Samsung SSD 990 PRO 2TB"); EQW(ni.serial, L"S6Z2NJ0W123456X"); EQW(ni.fw, L"4B2QJXD7");
    EQ(ni.vid, 0x144D); EQ(ni.ver, 0x00020000); EQ(ni.wcK - 273, 82); EQ(ni.ccK - 273, 85); EQ(ni.cap, 2000398934016ull); EQ(ni.nn, 1);
    wchar_t vb[16]; { WB w(vb, 16); sp_nvme_version(w, 0x00010400); } EQW(vb, L"1.4");
    { WB w(vb, 16); sp_nvme_version(w, 0x00010201); } EQW(vb, L"1.2.1");
    EQW(sp_pci_vendor(0x144D), L"Samsung"); EQ(sp_pci_vendor(0x1234) == 0, 1);

    // NVMe health log
    unsigned char hl[512]; memset(hl, 0, sizeof hl);
    hl[1] = 0x40; hl[2] = 0x01;                                       // 320 K
    hl[3] = 100; hl[4] = 10; hl[5] = 3;
    put64(hl, 32, 12345678); put64(hl, 48, 23456789); put64(hl, 112, 567); put64(hl, 128, 1234); put64(hl, 144, 21);
    put64(hl, 176, 3); put32(hl, 192, 5); put32(hl, 196, 1); put16(hl, 200, 320); put16(hl, 202, 330);
    SpNvmeHealth h; sp_nvme_health(hl, h);
    EQ(h.tempK, 320); EQ(h.spare, 100); EQ(h.pctUsed, 3); EQ(h.poh, 1234); EQ(h.powerCycles, 567); EQ(h.unsafe, 21);
    EQ(h.errLog, 3); EQ(h.warnMin, 5); EQ(h.critMin, 1); EQ(h.sensK[0], 320); EQ(h.sensK[1], 330); EQ(h.sensK[2], 0);
    EQ(sp_nvme_units_bytes(h.unitsRead), 12345678ull * 512000); EQ(sp_kelvin_ok(h.sensK[2]), 0);
    wchar_t why[200];
    EQ(sp_nvme_verdict(h, why, 200), SH_GOOD); EQW(why, L"");
    h.critWarn = 0x02; EQ(sp_nvme_verdict(h, why, 200), SH_CAUTION); EQW(why, L"its temperature is over the drive's limit");
    h.critWarn = 0x04; h.mediaErr = 2; EQ(sp_nvme_verdict(h, why, 200), SH_BAD); EQW(why, L"the drive reports its reliability is degraded; 2 uncorrected media errors");
    h.critWarn = 0; h.mediaErr = 0; h.pctUsed = 95; EQ(sp_nvme_verdict(h, why, 200), SH_CAUTION);
    hl[40] = 1; sp_nvme_health(hl, h); EQ(h.unitsRead == ~0ull, 1);   // a 128-bit count past 64 bits saturates

    // ATA IDENTIFY DEVICE
    unsigned char a[512]; memset(a, 0, sizeof a);
    put16(a, 0, 0x0040);
    putstr(a, 20, "S3Z9NB0K123456A", 20, true); putstr(a, 46, "RVT04B6Q", 8, true); putstr(a, 54, "Samsung SSD 860 EVO 1TB", 40, true);
    put16(a, 2 * 60, 0xFFFF); put16(a, 2 * 61, 0x0FFF);
    put16(a, 2 * 82, 0x0021); put16(a, 2 * 83, 0x4400); put16(a, 2 * 85, 0x0021); put16(a, 2 * 87, 0x4000);
    put16(a, 2 * 100, 0x6DB0); put16(a, 2 * 101, 0x7470);
    put16(a, 2 * 106, 0x6003); put16(a, 2 * 76, 0x010E); put16(a, 2 * 77, 0x0006); put16(a, 2 * 80, 0x07FE);
    put16(a, 2 * 222, 0x10FF); put16(a, 2 * 169, 1); put16(a, 2 * 217, 1); put16(a, 2 * 168, 3);
    SpAtaId ai; EQ(sp_ata_identify(a, ai), 1);
    EQW(ai.model, L"Samsung SSD 860 EVO 1TB"); EQW(ai.serial, L"S3Z9NB0K123456A"); EQW(ai.fw, L"RVT04B6Q");
    EQ(ai.sectors, 1953525168ull); EQ(ai.logSector, 512); EQ(ai.physSector, 4096); EQ(ai.rpm, 1); EQ(ai.formFactor, 3);
    EQ(ai.sataMax, 3); EQ(ai.sataCur, 3); EQ(ai.ncq, 1); EQ(ai.trim, 1); EQ(ai.smartSup, 1); EQ(ai.smartOn, 1); EQ(ai.wcOn, 1);
    EQW(sp_sata_version(ai.w222), L"SATA 3.2"); EQW(sp_ata_standard(ai.w80), L"ACS-3"); EQW(sp_sata_speed(ai.sataCur), L"6.0 Gb/s");
    EQW(sp_form_factor(ai.formFactor), L"2.5 inch");
    put16(a, 2 * 217, 7200); put16(a, 2 * 83, 0x4000); sp_ata_identify(a, ai); EQ(ai.rpm, 7200); EQ(ai.sectors, 268435455ull);
    put16(a, 0, 0x8580); EQ(sp_ata_identify(a, ai), 0);              // ATAPI device
    memset(a, 0, sizeof a); EQ(sp_ata_identify(a, ai), 0);           // nothing returned

    // SMART attributes and thresholds
    unsigned char v[512], t[512]; memset(v, 0, sizeof v); memset(t, 0, sizeof t);
    put16(v, 0, 0x10); put16(t, 0, 0x10);
    struct { int id, flags, cur, worst; unsigned long long raw; } at[] = {
        {5, 0x33, 100, 100, 0}, {9, 0x32, 99, 99, 0x550004D2ull}, {12, 0x32, 99, 99, 567}, {177, 0x13, 97, 97, 42},
        {194, 0x22, 59, 45, 0x003400140029ull}, {197, 0x32, 100, 100, 2}, {241, 0x32, 99, 99, 123456789}};
    for (int i = 0; i < 7; i++) {
        unsigned char* e = v + 2 + i * 12; e[0] = (unsigned char)at[i].id; put16(e, 1, at[i].flags); e[3] = (unsigned char)at[i].cur; e[4] = (unsigned char)at[i].worst;
        for (int k = 0; k < 6; k++) e[5 + k] = (unsigned char)(at[i].raw >> (8 * k));
    }
    t[2] = 5; t[3] = 10; t[14] = 177; t[15] = 0;
    { unsigned char s = 0; for (int i = 0; i < 511; i++) s = (unsigned char)(s + v[i]); v[511] = (unsigned char)(0 - s); }
    EQ(sp_sum_ok(v), 1);
    StorAttr sa[SA_MAX]; int n = sp_smart_attrs(v, t, sa, SA_MAX);
    EQ(n, 7); EQ(sa[0].id, 5); EQ(sa[0].thresh, 10); EQ(sa[1].thresh, 0); EQ(sp_raw48(sa[6]), 123456789);
    EQ(sp_ata_temp(sa, n), 41);
    int la = 0; EQ(sp_ata_life(sa, n, &la), 97); EQ(la, 177);
    EQ(sp_attr_count(sa, n, 197), 2); EQ(sp_attr_count(sa, n, 199), -1);
    wchar_t rt[32]; { WB w(rt, 32); sp_attr_raw_text(w, sa[1]); } EQW(rt, L"1,234");
    { WB w(rt, 32); sp_attr_raw_text(w, sa[4]); } EQW(rt, L"41 \x00B0" L"C");
    EQW(sp_attr_name(5, true), L"Reallocated sectors"); EQW(sp_attr_name(231, true), L"SSD life left"); EQW(sp_attr_name(231, false), L"Temperature");
    EQW(sp_attr_name(3, true), L"Vendor specific"); EQW(sp_attr_name(99, false), L"Vendor specific");
    EQ(sp_ata_verdict(sa, n, true, false, 97, why, 200), SH_CAUTION); EQW(why, L"2 sectors waiting to be reallocated");
    EQ(sp_ata_verdict(sa, n, true, true, 97, why, 200), SH_BAD);
    sa[0].cur = 9; EQ(sp_ata_verdict(sa, n, true, false, 97, why, 200), SH_BAD);   // pre-failure attribute at its threshold
    EQW(why, L"attribute 05 is at its threshold; 2 sectors waiting to be reallocated");
    EQ(sp_ata_verdict(sa, n, false, false, 97, why, 200), SH_CAUTION);              // without thresholds, only the counts
    EQ(sp_ata_verdict(sa, 0, false, false, -1, why, 200), SH_UNKNOWN);

    // partitions: GPT
    static unsigned char ly[48 + 6 * 144]; memset(ly, 0, sizeof ly);
    put32(ly, 0, 1); put32(ly, 4, 4);
    struct { unsigned d1; unsigned d2, d3; unsigned long long d4; unsigned long long off, len; const char* name; } gp[] = {
        {0xC12A7328, 0xF81F, 0x11D2, 0xBA4B00A0C93EC93Bull, 1048576, 104857600, "EFI system partition"},
        {0xE3C9E316, 0x0B5C, 0x4DB8, 0x817DF92DF00215AEull, 105906176, 16777216, "Microsoft reserved partition"},
        {0xEBD0A0A2, 0xB9E5, 0x4433, 0x87C068B6B72699C7ull, 122683392, 1999000000000ull, "Basic data partition"},
        {0x12345678, 0x1111, 0x2222, 0x3333444455556666ull, 1999122683392ull, 700000000, "Vendor tools"}};
    for (int i = 0; i < 4; i++) {
        unsigned char* e = ly + 48 + i * 144; put32(e, 0, 1); put64(e, 8, gp[i].off); put64(e, 16, gp[i].len); put32(e, 24, (unsigned)i + 1);
        put32(e, 32, gp[i].d1); put16(e, 36, gp[i].d2); put16(e, 38, gp[i].d3); for (int k = 0; k < 8; k++) e[40 + k] = (unsigned char)(gp[i].d4 >> (56 - 8 * k));
        for (int k = 0; gp[i].name[k]; k++) put16(e, 72 + 2 * k, (unsigned char)gp[i].name[k]);
    }
    StorPart parts[SP_MAX]; int style = 0, total = 0;
    n = sp_layout(ly, 48 + 4 * 144, style, parts, SP_MAX, total);
    EQ(style, 1); EQ(n, 4); EQ(total, 4); EQ(parts[2].offset, 122683392); EQ(parts[2].length, 1999000000000ull);
    EQW(sp_part_type(parts[0]), L"EFI system"); EQW(sp_part_type(parts[1]), L"Microsoft reserved"); EQW(sp_part_type(parts[2]), L"Basic data");
    EQ(sp_part_type(parts[3]) == 0, 1); EQW(parts[3].name, L"Vendor tools");
    EQ(sp_layout(ly, 48 + 2 * 144, style, parts, SP_MAX, total), 2);   // a short reply: only whole entries
    // partitions: MBR with an extended container and unused slots
    memset(ly, 0, sizeof ly); put32(ly, 0, 0); put32(ly, 4, 6);
    struct { int type, num; unsigned long long len; } mp[] = {{0x07, 1, 500000000}, {0x05, 0, 900000000}, {0, 0, 0}, {0, 0, 0}, {0x83, 5, 400000000}, {0x0B, 6, 300000000}};
    for (int i = 0; i < 6; i++) { unsigned char* e = ly + 48 + i * 144; put64(e, 8, 1048576ull * (i + 1)); put64(e, 16, mp[i].len); put32(e, 24, (unsigned)mp[i].num); e[32] = (unsigned char)mp[i].type; }
    n = sp_layout(ly, sizeof ly, style, parts, SP_MAX, total);
    EQ(style, 0); EQ(n, 3); EQ(total, 3); EQW(sp_part_type(parts[0]), L"NTFS or exFAT"); EQW(sp_part_type(parts[1]), L"Linux file system"); EQW(sp_part_type(parts[2]), L"FAT32");
    n = sp_layout(ly, sizeof ly, style, parts, 2, total); EQ(n, 2); EQ(total, 3);

    // activity counters
    unsigned char pa[88], pb[88]; memset(pa, 0, sizeof pa); memset(pb, 0, sizeof pb);
    put64(pa, 0, 1000000); put64(pa, 8, 500000); put64(pa, 16, 0); put64(pa, 24, 0); put64(pa, 32, 50000000); put32(pa, 40, 10); put32(pa, 44, 5); put64(pa, 56, 100000000);
    put64(pb, 0, 11000000); put64(pb, 8, 2500000); put64(pb, 16, 100000); put64(pb, 24, 50000); put64(pb, 32, 57500000); put32(pb, 40, 110); put32(pb, 44, 55); put32(pb, 48, 2); put64(pb, 56, 110000000);
    SpPerf A, B; EQ(sp_perf_parse(pa, 88, A), 1); EQ(sp_perf_parse(pb, 88, B), 1); EQ(sp_perf_parse(pb, 40, B), 0); sp_perf_parse(pb, 88, B);
    SpRates r; EQ(sp_perf_rates(A, B, r), 1);
    EQ((long long)r.rdBps, 10000000); EQ((long long)r.wrBps, 2000000); EQ((long long)r.rdIops, 100); EQ((long long)r.wrIops, 50);
    EQ((long long)(r.activePct + 0.5), 25); EQ((long long)(r.respMs * 1000 + 0.5), 100); EQ(B.queue, 2);
    EQ(sp_perf_rates(B, A, r), 0);                                    // time went backwards: no rates
    put64(pb, 0, 10); sp_perf_parse(pb, 88, B); sp_perf_rates(A, B, r); EQ((long long)r.rdBps, 0);   // counter restarted

    // other helpers
    wchar_t ub[16]; EQ(sp_usb_ids(L"USB\\VID_152D&PID_0583\\0123456789ABCDEF", ub, 16), 1); EQW(ub, L"152D:0583");
    EQ(sp_usb_ids(L"PCI\\VEN_144D&DEV_A80C", ub, 16), 0);
    EQW(sp_pcie_rate(4), L"16 GT/s"); EQ(sp_pcie_rate(0) == 0, 1);
    EQ(sp_sig(L"A", L"1", 10) != sp_sig(L"A", L"2", 10), 1); EQ(sp_sig(L"A", L"1", 10) == sp_sig(L"A", L"1", 10), 1);
    wchar_t fb[32];
    { WB w(fb, 32); sp_fmt_size(w, 2000398934016ull, false); } EQW(fb, L"2.00 TB");
    { WB w(fb, 32); sp_fmt_size(w, 512110190592ull, false); } EQW(fb, L"512 GB");
    { WB w(fb, 32); sp_fmt_size(w, 64000000000ull, false); } EQW(fb, L"64.0 GB");
    { WB w(fb, 32); sp_fmt_size(w, 1000204886016ull, true); } EQW(fb, L"931 GB");
    { WB w(fb, 32); sp_fmt_size(w, 2000398934016ull, true); } EQW(fb, L"1.81 TB");
    { WB w(fb, 32); sp_fmt_size(w, 104857600ull, true); } EQW(fb, L"100 MB");
    { WB w(fb, 32); sp_fmt_size(w, 512, true); } EQW(fb, L"512 bytes");
    { WB w(fb, 32); sp_fmt_rate(w, 12400000); } EQW(fb, L"12.4 MB/s");
    { WB w(fb, 32); sp_fmt_rate(w, 999); } EQW(fb, L"999 B/s");
    { WB w(fb, 32); sp_fmt_rate(w, 999600); } EQW(fb, L"1.00 MB/s");
    { WB w(fb, 32); sp_fmt_rate(w, 1250000000); } EQW(fb, L"1.25 GB/s");
    StorDisk& sd = g_sd; memset(&sd, 0, sizeof sd); sd.seekPenalty = -1;
    sd.bus = BUS_NVME; EQW(sp_kind(sd), L"NVMe SSD");
    sd.bus = BUS_SATA; sd.seekPenalty = 0; EQW(sp_kind(sd), L"SATA SSD");
    sd.seekPenalty = 1; EQW(sp_kind(sd), L"Hard drive");
    sd.rpm = 1; EQW(sp_kind(sd), L"SATA SSD");                         // identify data beats the seek-penalty guess
    sd.bus = BUS_USB; sd.rpm = 0; sd.seekPenalty = -1; EQW(sp_kind(sd), L"USB drive");
    sd.rpm = 5400; EQW(sp_kind(sd), L"External hard drive");
    sd.rpm = 1; sd.ataId = true; EQW(sp_kind(sd), L"External SSD");
    sd.bus = BUS_SD; EQW(sp_kind(sd), L"Memory card");
    EQ(sp_bus_external(BUS_USB), 1); EQ(sp_bus_external(BUS_SATA), 0);
    wchar_t sn[64]; wcopy(sn, 64, L"575837324441394C35363336"); sp_unhex_serial(sn); EQW(sn, L"WX72DA9L5636");
    wcopy(sn, 64, L"0123456789ABCDEF0123"); sp_unhex_serial(sn); EQW(sn, L"0123456789ABCDEF0123");   // real hex serial: kept
    wcopy(sn, 64, L"S3Z9NB0K123456A"); sp_unhex_serial(sn); EQW(sn, L"S3Z9NB0K123456A");
    wcopy(sn, 64, L"41424344"); sp_unhex_serial(sn); EQW(sn, L"41424344");                           // too short to tell
    EQW(sp_ata_maker(L"WDC WD40EZAZ-00SF3B0"), L"Western Digital"); EQW(sp_ata_maker(L"ST4000DM004-2CV104"), L"Seagate");
    EQW(sp_ata_maker(L"CT1000MX500SSD1"), L"Crucial"); EQ(sp_ata_maker(L"Generic SSD") == 0, 1);
}

// System health: time, event XML, stop codes, battery structures, score.
static void test_health() {
    u64 t = 0;
    EQ(hp_iso_sec(L"1970-01-01T00:00:00Z", t), 1); EQ(t, 11644473600ull);
    EQ(hp_iso_sec(L"2026-10-29T14:05:09.1234567Z", t), 1); EQ(t, 11644473600ull + 1793282709ull);
    EQ(hp_iso_sec(L"2024-02-29", t), 1); EQ(t, 11644473600ull + 1709164800ull);
    EQ(hp_iso_sec(L"2026-13-01", t), 0); EQ(hp_iso_sec(L"garbage", t), 0); EQ(hp_iso_sec(L"2026-10-29T25:00", t), 0);
    u64 now = 11644473600ull + 1793282709ull;                          // 2026-10-29 14:05:09 UTC
    EQ(hp_days_since(L"2026-10-19", now), 10); EQ(hp_days_since(L"2025-10-29", now), 365); EQ(hp_days_since(L"", now), -1);
    EQ(hp_days_since(L"2026-11-30", now), -1);
    wchar_t b[64];
    { WB w(b, 64); hp_ago(w, now, now - 30); } EQW(b, L"just now");
    { WB w(b, 64); hp_ago(w, now, now - 60); } EQW(b, L"1 minute ago");
    { WB w(b, 64); hp_ago(w, now, now - 7200); } EQW(b, L"2 hours ago");
    { WB w(b, 64); hp_ago(w, now, now - 90000); } EQW(b, L"yesterday");
    { WB w(b, 64); hp_ago(w, now, now - 5 * 86400 - 10); } EQW(b, L"5 days ago");
    { WB w(b, 64); hp_duration(w, 3 * 86400 + 4 * 3600 + 59); } EQW(b, L"3 days, 4 hours");
    { WB w(b, 64); hp_duration(w, 3600 + 120); } EQW(b, L"1 hour, 2 minutes");
    { WB w(b, 64); hp_duration(w, 59); } EQW(b, L"0 minutes");

    const wchar_t* bsod = L"<Event xmlns='http://schemas.microsoft.com/win/2004/08/events/event'><System>"
        L"<Provider Name='Microsoft-Windows-WER-SystemErrorReporting' Guid='{abce23e7-de45-4366-8631-84fa6c525952}' EventSourceName='BugCheck'/>"
        L"<EventID Qualifiers='16384'>1001</EventID><Version>0</Version><Level>2</Level>"
        L"<TimeCreated SystemTime='2026-10-27T13:14:55.1699608Z'/><EventRecordID>380238</EventRecordID><Correlation/>"
        L"<Channel>System</Channel><Computer>PC</Computer><Security/></System><EventData>"
        L"<Data Name='param1'>0x00000116 (0xffffc00a1b2c3d40, 0xfffff80123456789, 0xffffffffc000009a, 0x0000000000000004)</Data>"
        L"<Data Name='param2'>C:\\WINDOWS\\Minidump\\102726-12345-01.dmp</Data></EventData></Event>";
    wchar_t v[160];
    EQ(hp_xml_attr(bsod, L"TimeCreated", L"SystemTime", v, 64), 1); EQW(v, L"2026-10-27T13:14:55.1699608Z");
    EQ(hp_xml_attr(bsod, L"Provider", L"Name", v, 64), 1); EQW(v, L"Microsoft-Windows-WER-SystemErrorReporting");
    EQ(hp_xml_attr(bsod, L"Provider", L"EventSourceName", v, 64), 1); EQW(v, L"BugCheck");
    EQ(hp_xml_int(bsod, L"EventID"), 1001); EQ(hp_xml_int(bsod, L"EventRecordID"), 380238); EQ(hp_xml_int(bsod, L"Opcode"), -1);
    EQ(hp_xml_data(bsod, L"param2", v, 160), 1); EQW(v, L"C:\\WINDOWS\\Minidump\\102726-12345-01.dmp");
    EQ(hp_xml_data(bsod, L"param1", v, 160), 1);
    u32 code = 0; EQ(hp_num_parse(v, code), 1); EQ(code, 0x116); EQW(hp_bugcheck_name(code), L"VIDEO_TDR_FAILURE");
    EQ(hp_bugcheck_hint(0x124) != 0, 1); EQ(hp_bugcheck_name(0x12345) == 0, 1);
    EQ(hp_num_parse(L"278", code), 1); EQ(code, 278); EQ(hp_num_parse(L"abc", code), 0);
    EQ(hp_xml_data(bsod, L"param9", v, 160), 0);
    EQ(hp_xml_text(bsod, L"Correlation", v, 64), 1); EQW(v, L"");
    const wchar_t* app = L"<Event><System><Provider Name='Application Error'/><EventID Qualifiers='0'>1000</EventID></System>"
        L"<EventData><Data>Tom &amp; Jerry&#39;s.exe</Data><Data>1.0.0.0</Data></EventData></Event>";
    EQ(hp_xml_data(app, 0, v, 64), 1); EQW(v, L"Tom & Jerry's.exe");
    EQ(hp_xml_data(app, L"AppName", v, 64), 0);
    const wchar_t* named = L"<Event><EventData><Data Name=\"AppName\">game.exe</Data><DataItem>x</DataItem></EventData></Event>";
    EQ(hp_xml_data(named, L"AppName", v, 64), 1); EQW(v, L"game.exe");
    EQW(hp_whea_kind(19), L"the processor"); EQ(hp_whea_kind(5) == 0, 1);
    EQW(hp_disk_event(L"disk", 153), L"read or write had to be retried"); EQW(hp_disk_event(L"Microsoft-Windows-Ntfs", 55), L"file system corruption found");
    EQ(hp_disk_event(L"stornvme", 11) == 0, 1);
    EQW(hp_problem_text(28), L"has no driver installed"); EQW(hp_problem_text(999), L"has a problem");

    // battery: BATTERY_INFORMATION and BATTERY_STATUS
    unsigned char bi[36]; memset(bi, 0, sizeof bi);
    put32(bi, 0, 0x80000000u | 0x1); bi[4] = 1; memcpy(bi + 8, "LION", 4); put32(bi, 12, 57000); put32(bi, 16, 48230);
    put32(bi, 20, 2850); put32(bi, 24, 570); put32(bi, 28, 0); put32(bi, 32, 213);
    HpBatInfo inf; EQ(hp_battery_info(bi, 36, inf), 1); EQ(hp_battery_info(bi, 32, inf), 0); hp_battery_info(bi, 36, inf);
    EQ(inf.design, 57000); EQ(inf.full, 48230); EQ(inf.cycles, 213); EQ(inf.caps >> 31, 1);
    wchar_t ch[16]; hp_chemistry(inf.chem, ch, 16); EQW(ch, L"Lithium-ion");
    const unsigned char lip[4] = {'L', 'i', 'P', 0}; hp_chemistry(lip, ch, 16); EQW(ch, L"Lithium polymer");
    const unsigned char odd[4] = {'X', 'Y', 'Z', ' '}; hp_chemistry(odd, ch, 16); EQW(ch, L"XYZ");
    unsigned char bs[16]; put32(bs, 0, 2); put32(bs, 4, 35120); put32(bs, 8, 11870); put32(bs, 12, (unsigned)-9750);
    HpBatStatus st; EQ(hp_battery_status(bs, 16, st), 1); EQ(st.state, 2); EQ(st.capacity, 35120); EQ(st.rate, -9750);
    // score
    EQ(hp_score(0, 0), 100); EQ(hp_score(0, 1), 89); EQ(hp_score(0, 4), 84); EQ(hp_score(1, 0), 59); EQ(hp_score(3, 4), 48); EQ(hp_score(9, 9), 0);
    EQW(hp_verdict(0, 0), L"Everything looks healthy"); EQW(hp_verdict(1, 3), L"Needs attention");
}

static void putp(unsigned char* b, int o, const void* ptr) { memcpy(b + o, &ptr, 8); }
static void test_network() {
    wchar_t t[64];
    // addresses, RFC 5952
    const u8 v4[4] = {192, 168, 1, 23}; nf_ipv4(v4, t, 64); EQW(t, L"192.168.1.23");
    u8 a6[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}; nf_ipv6(a6, t, 64); EQW(t, L"2001:db8::1");
    u8 z6[16] = {0}; nf_ipv6(z6, t, 64); EQW(t, L"::");
    u8 l6[16] = {0}; l6[15] = 1; nf_ipv6(l6, t, 64); EQW(t, L"::1");
    u8 ll[16] = {0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0x1c, 0x2a, 0x00, 0xff, 0xfe, 0x3b, 0x00, 0x0c}; nf_ipv6(ll, t, 64); EQW(t, L"fe80::1c2a:ff:fe3b:c");
    u8 one0[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1}; nf_ipv6(one0, t, 64); EQW(t, L"2001:db8:0:1:1:1:1:1");   // a single zero group stays
    u8 tie[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1}; nf_ipv6(tie, t, 64); EQW(t, L"2001:db8::1:0:0:1");       // first of equal runs
    u8 end0[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; nf_ipv6(end0, t, 64); EQW(t, L"2001:db8:1::");
    nf_mask(24, t, 64); EQW(t, L"255.255.255.0"); nf_mask(0, t, 64); EQW(t, L"0.0.0.0"); nf_mask(32, t, 64); EQW(t, L"255.255.255.255"); nf_mask(20, t, 64); EQW(t, L"255.255.240.0");
    const u8 mac[6] = {0xA4, 0x5E, 0x60, 0x0B, 0xC1, 0x7F}; nf_mac(mac, 6, t, 64); EQW(t, L"A4-5E-60-0B-C1-7F");
    EQ(nf_mac_local(mac, 6), 0); const u8 rnd[6] = {0x7A, 1, 2, 3, 4, 5}; EQ(nf_mac_local(rnd, 6), 1);
    const u8 apipa[4] = {169, 254, 3, 9}; EQ(nf_ip_kind(apipa, false, 0), NK_V4_AUTO); EQ(nf_ip_kind(v4, false, 0), NK_V4);
    EQ(nf_ip_kind(ll, true, 4), NK_V6_LINK); EQ(nf_ip_kind(a6, true, 5), NK_V6_TEMP); EQ(nf_ip_kind(a6, true, 4), NK_V6_GLOBAL);
    u8 ula[16] = {0xfd, 0x12}; EQ(nf_ip_kind(ula, true, 4), NK_V6_ULA);
    EQW(nf_origin(3, 3), L"DHCP"); EQW(nf_origin(1, 1), L"Set manually"); EQW(nf_origin(4, 5), L"Router, random"); EQW(nf_origin(4, 4), L"Router"); EQW(nf_origin(2, 4), L"Automatic");
    EQ(nf_rssi_quality(-52), 96); EQ(nf_rssi_quality(-30), 100); EQ(nf_rssi_quality(-110), 0);
    { WB w(t, 64); nf_lifetime(w, 0xFFFFFFFFu); EQW(t, L"forever"); }
    { WB w(t, 64); nf_lifetime(w, 86400 * 6 + 5); EQW(t, L"6 days"); }
    { WB w(t, 64); nf_lifetime(w, 3600 * 23); EQW(t, L"23 hours"); }
    { WB w(t, 64); nf_lifetime(w, 2400); EQW(t, L"40 minutes"); }
    const u8 g[16] = {0x40, 0xFC, 0x29, 0x6B, 0x47, 0xCA, 0x67, 0x10, 0xB3, 0x1D, 0x00, 0xDD, 0x01, 0x06, 0x62, 0xDA};
    nf_guid(g, t, 64); EQW(t, L"{6B29FC40-CA47-1067-B31D-00DD010662DA}");
    // speeds and words
    { WB w(t, 64); nf_speed(w, 1000000000ull); EQW(t, L"1 Gbps"); }
    { WB w(t, 64); nf_speed(w, 866700000ull); EQW(t, L"866.7 Mbps"); }
    { WB w(t, 64); nf_speed(w, 2500000000ull); EQW(t, L"2.5 Gbps"); }
    { WB w(t, 64); nf_speed(w, 0); EQW(t, L"Unknown"); }
    EQW(nf_connectivity(NLM_V4_INTERNET | NLM_V6_INTERNET), L"Internet over IPv4 and IPv6"); EQW(nf_connectivity(NLM_V4_LOCAL), L"Local network only, no internet");
    EQW(nf_connectivity(0), L"None"); EQW(nf_category(1), L"Private"); EQW(nf_category(-1), L"Unknown");
    // Wi-Fi
    EQ(nf_band(2437000), 24); EQ(nf_band(5180000), 5); EQ(nf_band(5955000), 6); EQ(nf_band(900000), 0);
    EQ(nf_channel(2412000), 1); EQ(nf_channel(2484000), 14); EQ(nf_channel(5180000), 36); EQ(nf_channel(5825000), 165); EQ(nf_channel(5955000), 1); EQ(nf_channel(6115000), 33);
    EQW(nf_wifi_standard(10, 5180000), L"Wi-Fi 6 (802.11ax)"); EQW(nf_wifi_standard(10, 6115000), L"Wi-Fi 6E (802.11ax)"); EQW(nf_wifi_standard(8, 0), L"Wi-Fi 5 (802.11ac)");
    EQ(nf_wifi_standard(1, 0) == 0, 1);
    EQW(nf_auth(7), L"WPA2-Personal"); EQW(nf_auth(9), L"WPA3-Personal"); EQW(nf_cipher(4), L"AES (CCMP)");
    EQ(nf_wifi_risk(7, 4), 0); EQ(nf_wifi_risk(1, 0), 2); EQ(nf_wifi_risk(4, 2), 1); EQ(nf_wifi_risk(10, 4), 0);
    EQW(nf_signal_word(-50, true, 20), L"Excellent"); EQW(nf_signal_word(-70, true, 99), L"Fair"); EQW(nf_signal_word(0, false, 65), L"Good");
    EQ(nf_bars(100), 4); EQ(nf_bars(45), 2); EQ(nf_bars(0), 0);
    EQ(nf_freq_guess(6, 7), 2437000); EQ(nf_freq_guess(36, 8), 5180000); EQ(nf_freq_guess(37, 10), 0); EQ(nf_freq_guess(0, 7), 0);
    // driver
    nf_driver_date(L"3-8-2026", t, 16); EQW(t, L"2026-03-08"); nf_driver_date(L"11-23-2025", t, 16); EQW(t, L"2025-11-23"); nf_driver_date(L"junk", t, 16); EQW(t, L"");
    EQW(nf_bus(L"PCI\\VEN_8086&DEV_2725&SUBSYS_00248086"), L"PCI Express"); EQW(nf_bus(L"usb\\vid_0bda&pid_8153"), L"USB"); EQ(nf_bus(L"root\\vwifimp") == 0, 1);
    EQ(nf_hw_ids(L"pci\\ven_8086&dev_2725&subsys_00248086", t, 16), 1); EQW(t, L"8086:2725");
    EQ(nf_hw_ids(L"usb\\vid_0bda&pid_8153", t, 16), 1); EQW(t, L"0BDA:8153"); EQ(nf_hw_ids(L"ms_ndiswanip", t, 16), 0);
    // UTF-8 network names
    const u8 cafe[] = {'C', 'a', 'f', 0xC3, 0xA9, ' ', 0xF0, 0x9F, 0x93, 0xB6}; nf_utf8(cafe, sizeof cafe, t, 64);
    EQ(t[3], 0xE9); EQ(t[5], 0xD83D); EQ(t[6], 0xDCF6); EQ(wlen(t), 7);
    const u8 bad[] = {'A', 0xFF, 'B', 0xC3}; nf_utf8(bad, sizeof bad, t, 64); EQ(t[1], 0xFFFD); EQ(t[2], 'B'); EQ(t[3], 0xFFFD); EQ(wlen(t), 4);

    // MIB_IF_ROW2
    static unsigned char row[1352]; memset(row, 0, sizeof row);
    put64(row, 0, 0x0006000000000011ull); put32(row, 8, 17); memcpy(row + 12, g, 16);
    const char* al = "Wi-Fi"; for (int i = 0; al[i]; i++) put16(row, 28 + 2 * i, (unsigned)al[i]);
    const char* de = "Intel(R) Wi-Fi 6E AX211 160MHz"; for (int i = 0; de[i]; i++) put16(row, 542 + 2 * i, (unsigned)de[i]);
    put32(row, 1056, 6); memcpy(row + 1060, rnd, 6); memcpy(row + 1092, mac, 6);
    put32(row, 1124, 1500); put32(row, 1128, 71); put32(row, 1140, 9); row[1152] = NFF_HARDWARE | NFF_CONNECTOR;
    put32(row, 1156, 1); put32(row, 1160, 1); put32(row, 1164, 1); put64(row, 1192, 1201000000ull); put64(row, 1200, 864800000ull);
    put64(row, 1208, 123456789); put64(row, 1240, 3); put64(row, 1280, 4567890); put64(row, 1304, 2);
    NfRow r; EQ(nf_row(row, 1351, r), 0); EQ(nf_row(row, 1352, r), 1);
    EQ(r.index, 17); EQ(r.luid, 0x0006000000000011ull); EQW(r.alias, L"Wi-Fi"); EQW(r.desc, L"Intel(R) Wi-Fi 6E AX211 160MHz");
    EQ(r.macLen, 6); EQ(r.mac[0], 0x7A); EQ(r.permMac[0], 0xA4); EQ(r.type, 71); EQ(r.medium, 9); EQ(r.flags & NFF_HARDWARE, 1);
    EQ(r.oper, 1); EQ(r.tx, 1201000000ull); EQ(r.rx, 864800000ull); EQ(r.inOctets, 123456789); EQ(r.inErrors, 3); EQ(r.outOctets, 4567890); EQ(r.outDiscards, 2);

    // IP_ADAPTER_ADDRESSES_LH with two unicast addresses (v6 link-local listed first, v4 second), a gateway and DNS
    static unsigned char ad[448], u1[64], u2[64], gw1[32], dn1[32], dn2[32], sa4[16], sa6[28], sgw[16], sdn[16], sdn6[28], sdh[16];
    memset(ad, 0, sizeof ad);
    static const char* nm = "{6B29FC40-CA47-1067-B31D-00DD010662DA}";
    static unsigned short fr[8] = {'W', 'i', '-', 'F', 'i', 0}, ds[8] = {'I', 'n', 't', 'e', 'l', 0}, sf[8] = {'l', 'a', 'n', 0};
    put32(ad, 0, 448); put32(ad, 4, 17); putp(ad, 16, nm); putp(ad, 56, sf); putp(ad, 64, ds); putp(ad, 72, fr);
    memcpy(ad + 80, mac, 6); put32(ad, 88, 6); put32(ad, 92, GAA_DHCP | GAA_V4 | GAA_V6); put32(ad, 96, 1500); put32(ad, 100, 71); put32(ad, 104, 1);
    put64(ad, 184, 1201000000ull); put64(ad, 192, 864800000ull); put32(ad, 216, 35); put32(ad, 220, 45); put64(ad, 224, 0x0006000000000011ull);
    memset(sa6, 0, 28); put16(sa6, 0, 23); memcpy(sa6 + 8, ll, 16);
    memset(sa4, 0, 16); put16(sa4, 0, 2); memcpy(sa4 + 4, v4, 4);
    memset(u1, 0, 64); putp(u1, 16, sa6); put32(u1, 24, 28); put32(u1, 32, 2); put32(u1, 36, 4); put32(u1, 40, 4); put32(u1, 44, 0xFFFFFFFFu); u1[56] = 64; putp(u1, 8, u2);
    memset(u2, 0, 64); putp(u2, 16, sa4); put32(u2, 24, 16); put32(u2, 32, 3); put32(u2, 36, 3); put32(u2, 40, 4); put32(u2, 44, 86400); u2[56] = 24;
    putp(ad, 24, u1);
    const u8 gwb[4] = {192, 168, 1, 1}; memset(sgw, 0, 16); put16(sgw, 0, 2); memcpy(sgw + 4, gwb, 4);
    memset(gw1, 0, 32); putp(gw1, 16, sgw); put32(gw1, 24, 16); putp(ad, 208, gw1);
    memset(sdn6, 0, 28); put16(sdn6, 0, 23); u8 fec[16] = {0xfe, 0xc0, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 1}; memcpy(sdn6 + 8, fec, 16);
    memset(dn1, 0, 32); putp(dn1, 16, sdn6); put32(dn1, 24, 28); putp(dn1, 8, dn2);
    const u8 dnb[4] = {1, 1, 1, 1}; memset(sdn, 0, 16); put16(sdn, 0, 2); memcpy(sdn + 4, dnb, 4);
    memset(dn2, 0, 32); putp(dn2, 16, sdn); put32(dn2, 24, 16); putp(ad, 48, dn1);
    memset(sdh, 0, 16); put16(sdh, 0, 2); memcpy(sdh + 4, gwb, 4); putp(ad, 232, sdh); put32(ad, 240, 16);
    static NetAdapter na; memset(&na, 0, sizeof na);
    EQ(nf_gaa_one(ad, na), 1);
    EQ(na.ifIndex, 17); EQW(na.guidStr, L"{6B29FC40-CA47-1067-B31D-00DD010662DA}"); EQW(na.alias, L"Wi-Fi"); EQW(na.desc, L"Intel"); EQW(na.dnsSuffix, L"lan");
    EQ(na.dhcp, 1); EQ(na.ipv4On, 1); EQ(na.mtu, 1500); EQ(na.ifType, 71); EQ(na.luid, 0x0006000000000011ull); EQ(na.ipv4Metric, 35);
    EQ(na.ipN, 2); EQW(na.ip[0].addr, L"192.168.1.23"); EQ(na.ip[0].prefix, 24); EQ(na.ip[0].v6, 0); EQ(na.ip[0].kind, NK_V4); EQ(na.ip[0].validSec, 86400);
    EQW(na.ip[1].addr, L"fe80::1c2a:ff:fe3b:c"); EQ(na.ip[1].prefix, 64); EQ(na.ip[1].kind, NK_V6_LINK);
    EQ(na.gwN, 1); EQW(na.gw[0], L"192.168.1.1"); EQ(na.gw4Ok, 1); EQ(na.gw4, 0x0101A8C0u);
    EQ(na.dnsN, 1); EQW(na.dns[0], L"1.1.1.1"); EQW(na.dhcpServer, L"192.168.1.1");
    put32(ad, 0, 376); EQ(nf_gaa_one(ad, na), 0);

    // WLAN_CONNECTION_ATTRIBUTES
    static unsigned char wc[604]; memset(wc, 0, sizeof wc);
    put32(wc, 0, 1); const char* pf = "HomeNet"; for (int i = 0; pf[i]; i++) put16(wc, 8 + 2 * i, (unsigned)pf[i]);
    put32(wc, 520, 7); memcpy(wc + 524, "HomeNet", 7); put32(wc, 556, 1); const u8 bss[6] = {0x9C, 0x53, 0x22, 0x10, 0x20, 0x30}; memcpy(wc + 560, bss, 6);
    put32(wc, 568, 10); put32(wc, 576, 88); put32(wc, 580, 1200950); put32(wc, 584, 1080000); put32(wc, 588, 1); put32(wc, 596, 9); put32(wc, 600, 4);
    memset(&na, 0, sizeof na);
    EQ(nf_wlan_conn(wc, 603, na), 0); EQ(nf_wlan_conn(wc, 604, na), 1);
    EQ(na.wlanConn, 1); EQW(na.ssid, L"HomeNet"); EQW(na.profile, L"HomeNet"); EQ(na.bssidOk, 1); EQ(na.bssid[0], 0x9C); EQ(na.phy, 10); EQ(na.signal, 88);
    EQ(na.rxKbps, 1200950); EQ(na.auth, 9); EQ(na.cipher, 4); EQ(na.oneX, 0);
    // WLAN_BSS_LIST
    static unsigned char bl[8 + 2 * 360]; memset(bl, 0, sizeof bl);
    put32(bl, 0, sizeof bl); put32(bl, 4, 2);
    const u8 other[6] = {1, 2, 3, 4, 5, 6}; memcpy(bl + 8 + 40, other, 6); put32(bl, 8 + 92, 2437000);
    memcpy(bl + 368 + 40, bss, 6); put32(bl, 368 + 56, (unsigned)-58); put32(bl, 368 + 92, 6115000);
    u32 f = 0; int rs = 0; EQ(nf_bss_find(bl, sizeof bl, bss, f, rs), 1); EQ(f, 6115000); EQ(rs, -58);
    EQ(nf_bss_find(bl, 8 + 360, bss, f, rs), 0);

    // ping summary, history
    const short ph[6] = {4, 6, -1, 5, 9, 4}; NfPing ps = nf_ping_stats(ph, 6);
    EQ(ps.got, 5); EQ(ps.lost, 1); EQ(ps.avg, 6); EQ(ps.lo, 4); EQ(ps.hi, 9); EQ(ps.jitter, 3);
    float hh[3]; int hn = 0; nf_push(hh, hn, 3, 1); nf_push(hh, hn, 3, 2); nf_push(hh, hn, 3, 3); nf_push(hh, hn, 3, 4); EQ(hn, 3); EQ((int)hh[0], 2); EQ((int)hh[2], 4);
    EQ((int)nf_rate(1000, 3000, 2.0), 1000); EQ((int)nf_rate(3000, 1000, 1.0), 0);
    // ordering and names
    static NetAdapter x, y; memset(&x, 0, sizeof x); memset(&y, 0, sizeof y);
    x.oper = OPER_UP; x.hardware = false; wcopy(x.alias, 64, L"vEthernet"); wcopy(x.desc, 96, L"Hyper-V Virtual Ethernet Adapter"); x.ifType = IFT_ETHERNET;
    y.oper = OPER_UP; y.hardware = true; wcopy(y.alias, 64, L"Wi-Fi"); y.ifType = IFT_WIFI;
    EQ(nf_before(y, x), 1); EQ(nf_before(x, y), 0); y.oper = OPER_DOWN; EQ(nf_before(x, y), 1);
    EQW(nf_kind(x), L"Virtual"); EQW(nf_kind(y), L"Wi-Fi"); y.hardware = false; EQW(nf_kind(y), L"Virtual Wi-Fi"); y.hardware = true; wcopy(x.desc, 96, L"WireGuard Tunnel"); EQW(nf_kind(x), L"VPN");
    x.hardware = true; EQW(nf_kind(x), L"Ethernet"); EQW(nf_status(y), L"Disconnected"); y.admin = 2; EQW(nf_status(y), L"Turned off");
}

static void test_taskbar() {
    wchar_t t[32];
    { WB w(t, 32); tb_value(w, TB_CPU, 27.6f); EQW(t, L"28%"); }
    { WB w(t, 32); tb_value(w, TB_RAM, 140.0f); EQW(t, L"100%"); }
    { WB w(t, 32); tb_value(w, TB_CPUTEMP, 61.2f); EQW(t, L"61\x00B0" L"C"); }
    { WB w(t, 32); tb_rate(w, 387000); EQW(t, L"387 KB/s"); }
    { WB w(t, 32); tb_rate(w, 4250000); EQW(t, L"4.3 MB/s"); }
    { WB w(t, 32); tb_rate(w, 999400); EQW(t, L"999 KB/s"); }
    { WB w(t, 32); tb_rate(w, 999600); EQW(t, L"1.0 MB/s"); }
    { WB w(t, 32); tb_rate(w, 120); EQW(t, L"0.1 KB/s"); }
    { WB w(t, 32); tb_rate(w, 1.25e9); EQW(t, L"1.3 GB/s"); }
    // history
    static TbHist h; h.n = 0;
    for (int i = 0; i < TB_HIST + 5; i++) tb_push(h, (float)i);
    EQ(h.n, TB_HIST); EQ((int)h.v[0], 5); EQ((int)h.v[TB_HIST - 1], TB_HIST + 4);
    // scales
    float lo, hi;
    tb_scale(TB_CPU, h, 0, lo, hi); EQ((int)lo, 0); EQ((int)hi, 100);
    static TbHist tt; tt.n = 0; tb_push(tt, 60); tb_push(tt, 62); tb_push(tt, 61);
    tb_scale(TB_CPUTEMP, tt, 0, lo, hi); EQ((int)lo, 51); EQ((int)hi, 71);        // a 2 degree wobble gets a 20 degree window
    tb_push(tt, 95); tb_scale(TB_CPUTEMP, tt, 0, lo, hi); EQ((int)lo, 57); EQ((int)hi, 98);
    static TbHist dn, up; dn.n = up.n = 0; tb_push(dn, 1000); tb_push(up, 500);
    tb_scale(TB_NET, dn, &up, lo, hi); EQ((int)lo, 0); EQ((int)hi, 55000);          // idle stays near the bottom
    tb_push(up, 2000000); tb_scale(TB_NET, dn, &up, lo, hi); EQ((int)hi, 2200000);
    // colours
    TbTheme d = tb_theme(false), li = tb_theme(true);
    EQ(d.light, 0); EQ(li.light, 1); EQ(d.acc[TB_CPU], TB_RGB(70, 211, 154));
    EQ(tb_value_color(d, TB_CPUTEMP, 80, 90, 85), d.value); EQ(tb_value_color(d, TB_CPUTEMP, 91, 90, 85), d.warn);
    EQ(tb_value_color(d, TB_CPUTEMP, 99, 90, 85), d.bad); EQ(tb_value_color(d, TB_GPUTEMP, 86, 90, 85), d.warn);
    EQ(tb_value_color(d, TB_RAM, 92, 90, 85), d.warn); EQ(tb_value_color(d, TB_CPU, 100, 90, 85), d.value);
    EQ(tb_mix(TB_RGB(0, 0, 0), TB_RGB(200, 100, 50), 0.5f), TB_RGB(100, 50, 25));
    // layout
    TbLayout L; tb_layout(L, (1u << TB_CPU) | (1u << TB_RAM) | (1u << TB_NET), 40, 56, 84, 4, 5);
    EQ(L.n, 3); EQ(L.sec[0], TB_CPU); EQ(L.sec[1], TB_RAM); EQ(L.sec[2], TB_NET);
    EQ(L.x[1], 60); EQ(L.x[2], 120); EQ(L.w[2], 84); EQ(L.width, 204); EQ(L.height, 40);
    tb_layout(L, 0, 40, 56, 84, 4, 5); EQ(L.n, 0); EQ(L.width, 0);
    TbMetrics m = tb_metrics(40, 1.0f);   // Windows 11 at 100%: 8 px label capitals, 11 px values, 8 px graph
    EQ(m.labelH, 8); EQ(m.valueH, 11); EQ(m.netH, 8); EQ(m.labelCap, 4); EQ(m.valueCap, 14);
    EQ(m.graphTop, 29); EQ(m.graphBot, 37); EQ(m.net1Cap, 4); EQ(m.net2Cap, 17);
    EQ(m.labelPx, 13); EQ(m.valuePx, 18); EQ(m.netPx, 13); EQ(tb_em(750), 1230); EQ(tb_cell_top(14, 18), 10);
    TbMetrics m2 = tb_metrics(34, 1.0f); EQ(m2.valueCap, 11); EQ(m2.graphBot - m2.graphTop, 7);   // Windows 10
    TbMetrics m3 = tb_metrics(60, 1.5f); EQ(m3.valueH, 17); EQ(m3.valuePx, 28); EQ(m3.graphBot - m3.graphTop, 12);
    TbMetrics m4 = tb_metrics(24, 1.0f); EQ(m4.graphBot - m4.graphTop >= 4, 1); EQ(m4.valueH >= m4.labelH, 1);   // a very low taskbar
    EQ(tb_arrow_w(8), 10); EQ(tb_arrow_w(4) >= 7, 1);
    EQ(tb_points(50, 1, 128), 51); EQ(tb_points(50, 2, 128), 26); EQ(tb_points(50, 1, 10), 10);
    EQW(tb_label(TB_DISK), L"DISK"); EQW(tb_menu_name(TB_NET), L"Network"); EQ(tb_is_temp(TB_GPUTEMP), 1); EQ(tb_is_temp(TB_GPU), 0);
}

static void test_remote() {
    // HTTP requests
    HttpReq r;
    const char* q1 = "GET /api/live?k=abc%32def&h=1 HTTP/1.1\r\nHost: 192.168.1.5:8770\r\nAuthorization: Bearer  ignored\r\n\r\n";
    EQ(rp_parse(q1, (int)strlen(q1), r), 1); EQ(strcmp(r.method, "GET"), 0); EQ(strcmp(r.path, "/api/live"), 0);
    EQ(strcmp(r.query, "k=abc%32def&h=1"), 0); EQ(strcmp(r.auth, " ignored"), 0);
    char v[64];
    EQ(rp_param(r.query, "k", v, 64), 1); EQ(strcmp(v, "abc2def"), 0);
    EQ(rp_param(r.query, "h", v, 64), 1); EQ(strcmp(v, "1"), 0);
    EQ(rp_param(r.query, "x", v, 64), 0); EQ(v[0], 0);
    EQ(rp_param("kk=1&k=2", "k", v, 64), 1); EQ(strcmp(v, "2"), 0);           // a longer name isn't a match
    const char* q2 = "GET /metrics HTTP/1.1\r\nauthorization: bearer abcdefghij\r\n\r\n";
    EQ(rp_parse(q2, (int)strlen(q2), r), 1); EQ(strcmp(r.path, "/metrics"), 0); EQ(r.query[0], 0); EQ(strcmp(r.auth, "abcdefghij"), 0);
    EQ(r.fwd, 0);
    const char* q3 = "GET /api/live?k=x HTTP/1.1\r\nHost: steve-laptop.tail9f3c2.ts.net\r\nX-Forwarded-For: 203.0.113.9\r\n\r\n";
    EQ(rp_parse(q3, (int)strlen(q3), r), 1); EQ(r.fwd, 1);
    const char* q4 = "GET / HTTP/1.1\r\ntailscale-funnel-request: ?1\r\n\r\n";
    EQ(rp_parse(q4, (int)strlen(q4), r), 1); EQ(r.fwd, 1);
    EQ(rp_complete(q2, (int)strlen(q2)), 1); EQ(rp_complete(q2, (int)strlen(q2) - 2), 0);
    EQ(rp_parse("GARBAGE", 7, r), 0); EQ(rp_parse("GET nopath HTTP/1.1\r\n\r\n", 23, r), 0);
    char longp[300]; strcpy(longp, "GET /"); for (int i = 0; i < 200; i++) strcat(longp, "a"); strcat(longp, " HTTP/1.1\r\n\r\n");
    EQ(rp_parse(longp, (int)strlen(longp), r), 1); EQ((int)strlen(r.path), 63);    // cut, never overrun
    // access key
    u8 kb[16]; for (int i = 0; i < 16; i++) kb[i] = (u8)(i * 37 + 11);
    char key[32]; rp_key_text(kb, 16, key);
    EQ((int)strlen(key), 26); EQ(rp_key_valid(key), 1);
    u8 z[5] = {0, 0, 0, 0, 0}; char zk[16]; rp_key_text(z, 5, zk); EQ(strcmp(zk, "aaaaaaaa"), 0);
    u8 ff[5] = {255, 255, 255, 255, 255}; rp_key_text(ff, 5, zk); EQ(strcmp(zk, "77777777"), 0);
    EQ(rp_key_ok(key, key), 1); char k2[32]; strcpy(k2, key); k2[25] ^= 1; EQ(rp_key_ok(k2, key), 0);
    k2[25] = 0; EQ(rp_key_ok(k2, key), 0); EQ(rp_key_ok("", key), 0); EQ(rp_key_ok("", ""), 0);
    EQ(rp_key_valid("ABCDEFGHIJKLMNOPQRSTUV"), 0); EQ(rp_key_valid("abc"), 0); EQ(rp_key_valid("abcdefghij1lmnopqrstuv"), 0);
    // who may connect
    u8 a1[4] = {192, 168, 1, 20}, a2[4] = {10, 0, 0, 1}, a3[4] = {172, 20, 0, 1}, a4[4] = {172, 32, 0, 1}, a5[4] = {8, 8, 8, 8},
       a6[4] = {100, 101, 2, 3}, a7[4] = {100, 128, 0, 1}, a8[4] = {127, 0, 0, 1}, a9[4] = {169, 254, 9, 9};
    EQ(rp_peer_ok(a1), 1); EQ(rp_peer_ok(a2), 1); EQ(rp_peer_ok(a3), 1); EQ(rp_peer_ok(a4), 0); EQ(rp_peer_ok(a5), 0);
    EQ(rp_peer_ok(a6), 1); EQ(rp_peer_ok(a7), 0); EQ(rp_peer_ok(a8), 1); EQ(rp_peer_ok(a9), 1);
    // output buffer
    char ob[256];
    { OB o(ob, 256); o.js(L"a\"b\\c\n\x00B0\xD83D\xDE00"); EQ(strcmp(ob, "\"a\\\"b\\\\c\\u000a\xC2\xB0\xF0\x9F\x98\x80\""), 0); }
    { OB o(ob, 256); o.f(12.345, 1).c(' ').f(-0.04, 1).c(' ').f(7, 0).c(' ').f(lv_nan(), 1).c(' ').i(-42); EQ(strcmp(ob, "12.3 -0.0 7 0.0 -42"), 0); }
    { OB o(ob, 256); o.pl(L"Intel \"Core\"\\i7\n"); EQ(strcmp(ob, "\"Intel \\\"Core\\\"\\\\i7\\n\""), 0); }
    { OB o(ob, 8); o.s("0123456789"); EQ(o.over, 1); EQ(strcmp(ob, "0123456"), 0); }
    // alert rules: 60 s over the limit alerts once, then a 30 minute quiet time
    AlTemp t; mem_zero(&t, sizeof t);
    const u64 S = 1000, MIN = 60 * S;
    EQ(al_temp_step(t, true, 96, 95, 10 * S, MIN, 30 * MIN), 0);
    EQ(al_temp_step(t, true, 97, 95, 69 * S, MIN, 30 * MIN), 0);
    EQ(al_temp_step(t, true, 97, 95, 70 * S, MIN, 30 * MIN), 1);
    EQ(al_temp_step(t, true, 99, 95, 80 * S, MIN, 30 * MIN), 0);           // still hot: no second alert
    EQ(al_temp_step(t, true, 92, 95, 90 * S, MIN, 30 * MIN), 0); EQ(t.active, 1);   // 3 below: not cooled down yet
    EQ(al_temp_step(t, true, 89, 95, 100 * S, MIN, 30 * MIN), 0); EQ(t.active, 0);
    EQ(al_temp_step(t, true, 96, 95, 200 * S, MIN, 30 * MIN), 0);
    EQ(al_temp_step(t, true, 96, 95, 260 * S, MIN, 30 * MIN), 0); EQ(t.active, 1);   // hot again, but within the quiet time
    EQ(al_temp_step(t, true, 80, 95, 300 * S, MIN, 30 * MIN), 0);
    EQ(al_temp_step(t, true, 96, 95, 40 * MIN, MIN, 30 * MIN), 0);
    EQ(al_temp_step(t, true, 96, 95, 41 * MIN, MIN, 30 * MIN), 1);
    AlTemp t2; mem_zero(&t2, sizeof t2);
    EQ(al_temp_step(t2, true, 96, 95, 0, MIN, 30 * MIN), 0); EQ(al_temp_step(t2, false, 0, 95, 30 * S, MIN, 30 * MIN), 0);
    EQ(al_temp_step(t2, true, 96, 95, 70 * S, MIN, 30 * MIN), 0);           // a gap in readings restarts the minute
    EQ(al_temp_step(t2, true, 96, 95, 130 * S, MIN, 30 * MIN), 1);
    AlSpace sp; mem_zero(&sp, sizeof sp);
    const u64 GB = 1000000000ull;
    EQ(al_space_step(sp, 100 * GB, 500 * GB, 0, 60 * MIN), 0);
    EQ(al_space_step(sp, 20 * GB, 500 * GB, S, 60 * MIN), 1);              // 4% free
    EQ(al_space_step(sp, 19 * GB, 500 * GB, 2 * S, 60 * MIN), 0);
    EQ(al_space_step(sp, 30 * GB, 500 * GB, 3 * S, 60 * MIN), 0); EQ(sp.active, 1);   // 6%: not clear yet
    EQ(al_space_step(sp, 50 * GB, 500 * GB, 4 * S, 60 * MIN), 0); EQ(sp.active, 0);
    EQ(al_space_step(sp, 4 * GB, 50 * GB, 5 * S, 60 * MIN), 0);              // low again within the hour: quiet
    AlSpace sp2; mem_zero(&sp2, sizeof sp2);
    EQ(al_space_step(sp2, 4 * GB, 2000 * GB, 0, 60 * MIN), 1);             // under 5 GB on a big drive
    EQ(al_space_step(sp2, 0, 0, S, 60 * MIN), 0);
    EQ((int)al_cpu_limit(100), 99); EQ((int)al_cpu_limit(0), 95); EQ((int)al_cpu_limit(150), 95);
    AlLog lg; mem_zero(&lg, sizeof lg);
    for (int i = 0; i < AL_LOG + 3; i++) { wchar_t tt[16]; WB w(tt, 16); w.u((u64)i); al_log_add(lg, (u64)i, AL_SPACE, tt, L"x"); }
    EQ(lg.n, AL_LOG); EQ((int)lg.e[0].timeMs, 3); EQW(lg.e[AL_LOG - 1].title, L"14");
    EQ((long long)al_unix_ms(116444736000000000ull + 10000ull * 1730000000000ull), 1730000000000ll); EQ((int)al_unix_ms(5), 0);
    EQ(al_discord_url(L"https://discord.com/api/webhooks/123/abc"), 1); EQ(al_discord_url(L"https://evil.com/api/webhooks/1"), 0);
    EQ(al_discord_url(L"http://discord.com/api/webhooks/1"), 0); EQ(al_topic_ok("osovr-ab12_CD"), 1); EQ(al_topic_ok("a b"), 0); EQ(al_topic_ok(""), 0);
    { int b = 0; EQ(al_drop_step(b, 90, 5), false); EQ(b, 90); EQ(al_drop_step(b, 87, 5), false); EQ(b, 90); EQ(al_drop_step(b, 85, 5), true); EQ(b, 85);
      EQ(al_drop_step(b, 95, 5), false); EQ(b, 95); EQ(al_drop_step(b, 0, 5), false); EQ(b, 95); }
    { u64 l = 0; EQ(al_trend_step(l, false, 1000, 100), false); EQ(al_trend_step(l, true, 1000, 100), true); EQ(al_trend_step(l, true, 1050, 100), false); EQ(al_trend_step(l, true, 1100, 100), true); }
    EQ(strcmp(al_key(AL_TREND), "trend"), 0); EQ(strcmp(al_key(AL_WEAR), "wear"), 0); EQW(al_name(AL_WEAR), L"Drive wear");
    EQW(al_name(AL_CRASH), L"Crash or blue screen"); EQ(strcmp(al_key(AL_GPU_HOT), "gpu_hot"), 0); EQ(strcmp(al_key(-1), "test"), 0);
    // the snapshot as JSON and as Prometheus text
    static LiveSnap s; mem_zero(&s, sizeof s);
    wcopy(s.pc, 64, L"GAMING-PC"); wcopy(s.version, 16, L"0.11.0"); wcopy(s.cpuName, 64, L"AMD Ryzen 7 7800X3D"); wcopy(s.gpuName, 64, L"NVIDIA GeForce RTX 4070");
    s.timeMs = 1730000000000ull; s.uptimeSec = 3600; s.interval = 1;
    s.have = (1u << LV_CPU) | (1u << LV_RAM) | (1u << LV_GPU) | (1u << LV_GPUTEMP) | (1u << LV_DOWN) | (1u << LV_UP);
    s.v[LV_CPU] = 12.34f; s.v[LV_RAM] = 41.0f; s.v[LV_GPU] = 3; s.v[LV_GPUTEMP] = 44.6f; s.v[LV_DOWN] = 1234.4f; s.v[LV_UP] = 56;
    s.notes = LVN_CPUTEMP_FULL; s.memUsed = 13000000000ull; s.memTotal = 32000000000ull; s.cpuWarn = 90; s.gpuWarn = 85;
    s.spaceOk = true; wcopy(s.spaceDrive, 4, L"C:"); s.spaceFree = 100; s.spaceTotal = 1000;
    s.driveN = 1; wcopy(s.drive[0].name, 64, L"Samsung SSD 990 PRO 2TB"); s.drive[0].health = SH_GOOD; s.drive[0].tempOk = true; s.drive[0].tempC = 41; s.drive[0].life = 99;
    s.alertsOn = true; s.alertsTotal = 2;
    al_log_add(s.alerts, 1, AL_GPU_HOT, L"GPU too hot", L"89 \x00B0" L"C"); al_log_add(s.alerts, 2, AL_SPACE, L"Low disk space", L"C: 4% free");
    static char js[8192];
    { OB o(js, 8192); lv_json(o, s, 0); EQ(o.over, 0);
      const char* want = "{\"app\":\"OSOVR\",\"version\":\"0.11.0\",\"pc\":\"GAMING-PC\",\"time\":1730000000000,\"uptime\":3600,\"interval\":1,"
          "\"cpu\":{\"name\":\"AMD Ryzen 7 7800X3D\",\"load\":12.3,\"temp\":null,\"warn\":90,\"tempNeedsFullMode\":true},"
          "\"memory\":{\"load\":41.0,\"used\":13000000000,\"total\":32000000000},"
          "\"gpu\":{\"name\":\"NVIDIA GeForce RTX 4070\",\"load\":3.0,\"temp\":44.6,\"warn\":85,\"asleepOnBattery\":false},"
          "\"disk\":{\"active\":null},\"network\":{\"down\":1234,\"up\":56},\"battery\":null,"
          "\"space\":{\"drive\":\"C:\",\"free\":100,\"total\":1000},"
          "\"drives\":[{\"name\":\"Samsung SSD 990 PRO 2TB\",\"health\":\"good\",\"temp\":41,\"life\":99}],"
          "\"alertsOn\":true,\"alertsTotal\":2,\"alerts\":[{\"time\":2,\"kind\":\"space\",\"title\":\"Low disk space\",\"text\":\"C: 4% free\"},"
          "{\"time\":1,\"kind\":\"gpu_hot\",\"title\":\"GPU too hot\",\"text\":\"89 \xC2\xB0" "C\"}],\"act\":{\"allowed\":false},"
          "\"fps\":{\"state\":0},\"watts\":{\"cpu\":null,\"gpu\":null,\"battery\":null},\"boardFans\":[],\"ping\":null,\"mix\":{\"allowed\":false},\"pin\":false,\"scr\":false,\"play\":{\"on\":false,\"ctl\":false,\"pad\":false,\"audio\":false},\"lap\":null}";
      EQ(strcmp(js, want), 0); if (strcmp(js, want)) printf("%s\n", js); }
    static LiveHist hh; mem_zero(&hh, sizeof hh);
    for (int i = 0; i < LV_HIST + 2; i++) { s.v[LV_CPU] = (float)i; lv_push(hh, s); }
    EQ(hh.n, LV_HIST); EQ((int)hh.v[LV_CPU][0], 2); EQ(hh.v[LV_CPUTEMP][5] != hh.v[LV_CPUTEMP][5], 1);
    hh.n = 2;
    { OB o(js, 8192); lv_json(o, s, &hh);
      EQ(strstr(js, ",\"history\":{\"step\":1,\"cpu\":[2.0,3.0],\"cpuTemp\":[null,null],\"ram\":[41.0,41.0],") != 0, 1);
      EQ(strstr(js, "\"down\":[1234,1234],\"up\":[56,56]}}") != 0, 1); }
    s.gpuName[0] = 0; s.batOk = true; s.batPct = 77; s.batCharging = true; s.batAc = true;
    { OB o(js, 8192); lv_json(o, s, 0); EQ(strstr(js, "\"lay\"") == 0, 1);   // the default controller adds nothing
      const char* ln = "1|50|0A0A0E|\"x\\"; int i = 0; for (; ln[i]; i++) s.playLay[i] = ln[i]; s.playLay[i] = 0;
      OB p(js, 8192); lv_json(p, s, 0); EQ(strstr(js, "\"audio\":true,\"lay\":\"1|50|0A0A0E|x\"}") != 0 || strstr(js, "\"audio\":false,\"lay\":\"1|50|0A0A0E|x\"}") != 0, 1);   // quotes and backslashes can't break out
      s.playLay[0] = 0;
      { const char* ml = "m1|2|0,0,0,0,0,8"; int i = 0; for (; ml[i]; i++) s.playMap[i] = ml[i]; s.playMap[i] = 0; s.profUsed[1] = true; wcopy(s.profName[1], 24, L"Racing \"pro\""); s.profActive = 1;
        OB q(js, 8192); lv_json(q, s, 0); EQ(strstr(js, "\"map\":\"m1|2|0,0,0,0,0,8\",\"profs\":[null,\"Racing \\\"pro\\\"\",null,null,null],\"prof\":1") != 0, 1);
        s.playMap[0] = 0; s.profUsed[1] = false; }
      s.wakeOk = true; s.wakeWired = true; u8 mm[6] = {0xD8, 0xBB, 0xC1, 0x01, 0x02, 0x0A}, bb[4] = {192, 168, 1, 255}; memcpy(s.wakeMac, mm, 6); memcpy(s.wakeBc, bb, 4);
      OB q(js, 8192); lv_json(q, s, 0); EQ(strstr(js, "\"wake\":{\"mac\":\"D8:BB:C1:01:02:0A\",\"bc\":\"192.168.1.255\",\"wired\":true}") != 0, 1); s.wakeOk = false; }
    { OB o(js, 8192); lv_json(o, s, 0); EQ(strstr(js, "\"gpu\":null") != 0, 1); EQ(strstr(js, "\"battery\":{\"percent\":77,\"charging\":true,\"plugged\":true}") != 0, 1); }
    wcopy(s.gpuName, 64, L"NVIDIA GeForce RTX 4070");
    // fans: listed only when there's a card to drive; "allowed" follows the switch in OSOVR
    { OB o(js, 8192); lv_json(o, s, 0); EQ(strstr(js, "\"fans\"") == 0, 1);
      s.fanN = 1; s.fanAllowed = true; s.fan[0].gpu = 0; wcopy(s.fan[0].name, 64, L"RTX 4070"); s.fan[0].mode = 1; s.fan[0].fixed = 60; s.fan[0].minPct = 30; s.fan[0].speed = 58;
      OB p(js, 8192); lv_json(p, s, 0);
      EQ(strstr(js, ",\"fans\":{\"allowed\":true,\"gpus\":[{\"gpu\":0,\"name\":\"RTX 4070\",\"mode\":\"fixed\",\"fixed\":60,\"min\":30,\"speed\":58,\"curve\":[[0,0],[0,0],[0,0],[0,0],[0,0]]}]},\"alertsOn\"") != 0, 1);
      s.fan[0].speed = -1; s.fanAllowed = false; OB q(js, 8192); lv_json(q, s, 0);
      EQ(strstr(js, "\"allowed\":false,\"gpus\":[{\"gpu\":0,\"name\":\"RTX 4070\",\"mode\":\"fixed\",\"fixed\":60,\"min\":30,\"speed\":null,\"curve\":[[0,0],[0,0],[0,0],[0,0],[0,0]]}]") != 0, 1);
      s.fanN = 0; }
    { int g, m, pc;
      EQ(lv_fan_parse("gpu=0&mode=fixed&pct=60", g, m, pc), 1); EQ(g, 0); EQ(m, 1); EQ(pc, 60);
      EQ(lv_fan_parse("mode=auto&gpu=1", g, m, pc), 1); EQ(g, 1); EQ(m, 0);
      EQ(lv_fan_parse("gpu=0&mode=curve&k=abc", g, m, pc), 1); EQ(m, 2);
      { int ct[5], cp[5]; EQ(lv_fan_curve_parse("gpu=0&c=40:35,50:45,60:65,70:80,80:100", ct, cp), 1); EQ(ct[1], 50); EQ(cp[4], 100);
        EQ(lv_fan_curve_parse("c=40:35,40:45,60:65,70:80,80:100", ct, cp), 0); EQ(lv_fan_curve_parse("c=40:35,50:45", ct, cp), 0); EQ(lv_fan_curve_parse("c=10:35,50:45,60:65,70:80,80:100", ct, cp), 0); EQ(lv_fan_curve_parse("c=40:35,50:145,60:65,70:80,80:100", ct, cp), 0); }
      EQ(lv_fan_parse("gpu=0&mode=fixed", g, m, pc), 0);               // fixed needs a speed
      EQ(lv_fan_parse("gpu=0&mode=fixed&pct=101", g, m, pc), 0);
      EQ(lv_fan_parse("gpu=0&mode=fixed&pct=-5", g, m, pc), 0);
      EQ(lv_fan_parse("gpu=x&mode=auto", g, m, pc), 0);
      EQ(lv_fan_parse("gpu=0&mode=turbo", g, m, pc), 0);
      EQ(lv_fan_parse("mode=auto", g, m, pc), 0); }
    { int k, v;   // one-tap actions
      EQ(lv_act_parse("do=profile&v=3&k=abc", k, v), 1); EQ(k, LA_PROFILE); EQ(v, 2);
      EQ(lv_act_parse("do=profile&v=0", k, v), 0); EQ(lv_act_parse("do=profile&v=7", k, v), 0); EQ(lv_act_parse("do=profile", k, v), 0);
      EQ(lv_act_parse("v=1&do=power", k, v), 1); EQ(k, LA_POWER); EQ(v, 1); EQ(lv_act_parse("do=power&v=3", k, v), 0);
      EQ(lv_act_parse("do=overlay&v=1", k, v), 1); EQ(k, LA_OVERLAY); EQ(v, 1); EQ(lv_act_parse("do=overlay&v=2", k, v), 0);
      EQ(lv_act_parse("do=compact", k, v), 1); EQ(k, LA_COMPACT); EQ(lv_act_parse("do=lock", k, v), 1); EQ(k, LA_LOCK);
      EQ(lv_act_parse("do=sleep", k, v), 1); EQ(k, LA_SLEEP); EQ(lv_act_parse("do=abort", k, v), 1); EQ(k, LA_ABORT);
      EQ(lv_act_parse("do=restart", k, v), 0); EQ(lv_act_parse("do=restart&c=0", k, v), 0);           // restart and shut down need the confirmation
      EQ(lv_act_parse("do=restart&c=1", k, v), 1); EQ(k, LA_RESTART); EQ(lv_act_parse("do=shutdown&c=1", k, v), 1); EQ(k, LA_SHUTDOWN);
      EQ(lv_act_parse("do=media&v=1", k, v), 1); EQ(k, LA_MEDIA); EQ(v, 1); EQ(lv_act_parse("do=media&v=4", k, v), 0); EQ(lv_act_parse("do=media", k, v), 0); EQ(lv_act_is_power(LA_MEDIA), 0);
      EQ(lv_act_parse("do=format", k, v), 0); EQ(lv_act_parse("", k, v), 0); EQ(lv_act_parse("c=1", k, v), 0);
      EQ(lv_act_is_power(LA_RESTART), 1); EQ(lv_act_is_power(LA_ABORT), 1); EQ(lv_act_is_power(LA_PROFILE), 0); EQ(lv_act_is_power(LA_COMPACT), 0);
      LiveSnap a; mem_zero(&a, sizeof a); { OB q(js, 8192); lv_json(q, a, 0); } EQ(strstr(js, "\"act\":{\"allowed\":false}") != 0, 1);   // off: nothing else is said
      a.actAllowed = true; a.actPower = true; a.actPowerMode = 2; a.actOverlay = true; a.actProfile = 1; a.actProf[1].used = true; wcopy(a.actProf[1].sum, 120, L"Quiet \"night\"");
      a.actPendingKind = LA_RESTART; a.actPendingSecs = 9; { OB q(js, 8192); lv_json(q, a, 0); }
      EQ(strstr(js, "\"act\":{\"allowed\":true,\"power\":true,\"powerMode\":2,\"overlay\":true,\"profile\":1,\"profiles\":[{\"slot\":2,\"detail\":\"Quiet \\\"night\\\"\"}],\"pending\":{\"kind\":\"restart\",\"secs\":9}}") != 0, 1); }
    { OB o(js, 8192); lv_metrics(o, s); EQ(o.over, 0);
      EQ(strstr(js, "osovr_info{pc=\"GAMING-PC\",version=\"0.11.0\",cpu=\"AMD Ryzen 7 7800X3D\",gpu=\"NVIDIA GeForce RTX 4070\"} 1\n") != 0, 1);
      EQ(strstr(js, "# TYPE osovr_cpu_load_percent gauge\nosovr_cpu_load_percent 121.0\n") != 0, 1);
      EQ(strstr(js, "osovr_cpu_temperature_celsius") == 0, 1);                // not read: left out
      EQ(strstr(js, "osovr_gpu_temperature_celsius{gpu=\"NVIDIA GeForce RTX 4070\"} 44.6\n") != 0, 1);
      EQ(strstr(js, "osovr_drive_health{drive=\"Samsung SSD 990 PRO 2TB\",index=\"0\"} 0\n") != 0, 1);
      EQ(strstr(js, "osovr_volume_free_bytes{volume=\"C:\"} 100\n") != 0, 1);
      EQ(strstr(js, "# TYPE osovr_alerts_total counter\nosovr_alerts_total 2\n") != 0, 1);
      EQ(strstr(js, "osovr_battery_percent 77\n") != 0, 1); }
    // QR codes (decoding is checked separately by tests/qr/run_qr_check.sh)
    static QrCode qc;
    EQ(qr_encode("A", 1, qc), 1); EQ(qc.version, 1); EQ(qc.size, 21);
    EQ(qr_dark(qc, 0, 0), 1); EQ(qr_dark(qc, 6, 6), 1); EQ(qr_dark(qc, 1, 1), 0); EQ(qr_dark(qc, 7, 7), 0); EQ(qr_dark(qc, 8, 13), 1);   // finder, separator, dark module
    for (int i = 8; i < 13; i++) EQ(qr_dark(qc, i, 6), (i & 1) == 0);          // timing pattern
    const char* url = "http://192.168.1.23:8770/#k3n4x7q2abcdefghijklmnopqr";
    EQ(qr_encode(url, (int)strlen(url), qc), 1); EQ(qc.version, 4); EQ(qc.size, 33);
    static char big[260]; memset(big, 'x', 213); big[213] = 0; EQ(qr_encode(big, 213, qc), 1); EQ(qc.version, 10);
    memset(big, 'x', 214); big[214] = 0; EQ(qr_encode(big, 214, qc), 0);       // too long for version 10
    EQ(qr_dark(qc, -1, 0), 0);
}

static void test_funnel() {
    // tailscale status --json (shortened; real output has many more fields)
    const char* st = "{\n  \"Version\": \"1.90.6-t\",\n  \"TUN\": true,\n  \"BackendState\": \"Running\",\n  \"TailscaleIPs\": [\"100.101.24.7\", \"fd7a:115c:a1e0::1\"],\n"
        "  \"Self\": {\"ID\": \"n123\", \"HostName\": \"STEVE-LAPTOP\", \"DNSName\": \"steve-laptop.tail9f3c2.ts.net.\", \"OS\": \"windows\",\n"
        "    \"CapMap\": {\"funnel\": null, \"https\": null}, \"Online\": true, \"Tags\": [\"tag:a\"], \"Relay\": \"chi\", \"RxBytes\": 0, \"Escaped\": \"a\\\"b\\u00e9\"},\n"
        "  \"Peer\": {\"nodekey:1\": {\"DNSName\": \"phone.tail9f3c2.ts.net.\", \"Online\": false}},\n  \"MagicDNSSuffix\": \"tail9f3c2.ts.net\"\n}\n";
    TsStatus ts;
    EQ(ts_status_parse(st, (int)strlen(st), ts), 1); EQ(strcmp(ts.state, "Running"), 0);
    EQ(strcmp(ts.dnsName, "steve-laptop.tail9f3c2.ts.net"), 0); EQ(ts.online, 1);
    const char* st2 = "{\"BackendState\":\"NeedsLogin\",\"Self\":{\"DNSName\":\"\",\"Online\":false}}";
    EQ(ts_status_parse(st2, (int)strlen(st2), ts), 1); EQ(strcmp(ts.state, "NeedsLogin"), 0); EQ(ts.dnsName[0], 0); EQ(ts.online, 0);
    EQ(ts_status_parse("Tailscale is stopped.\n", 22, ts), 0);
    EQ(ts_status_parse("{\"BackendState\":\"Running\"", 25, ts), 0);   // cut off
    // tailscale funnel status --json
    TsServe sv;
    EQ(ts_serve_parse("{}\n", 3, sv), 1); EQ(sv.proxyPort, 0); EQ(sv.funnel, 0); EQ(sv.other443, 0);
    EQ(ts_serve_parse("", 0, sv), 1); EQ(sv.proxyPort, 0);
    const char* mine = "{\n  \"TCP\": {\n    \"443\": {\n      \"HTTPS\": true\n    }\n  },\n  \"Web\": {\n    \"steve-laptop.tail9f3c2.ts.net:443\": {\n"
        "      \"Handlers\": {\n        \"/\": {\n          \"Proxy\": \"http://127.0.0.1:8770\"\n        }\n      }\n    }\n  },\n"
        "  \"AllowFunnel\": {\n    \"steve-laptop.tail9f3c2.ts.net:443\": true\n  }\n}\n";
    EQ(ts_serve_parse(mine, (int)strlen(mine), sv), 1); EQ(sv.proxyPort, 8770); EQ(sv.funnel, 1); EQ(sv.other443, 0);
    const char* serveOnly = "{\"TCP\":{\"443\":{\"HTTPS\":true}},\"Web\":{\"h.ts.net:443\":{\"Handlers\":{\"/\":{\"Proxy\":\"http://127.0.0.1:8772\"}}}}}";
    EQ(ts_serve_parse(serveOnly, (int)strlen(serveOnly), sv), 1); EQ(sv.proxyPort, 8772); EQ(sv.funnel, 0); EQ(sv.other443, 0);
    const char* other = "{\"TCP\":{\"443\":{\"HTTPS\":true}},\"Web\":{\"h.ts.net:443\":{\"Handlers\":{\"/\":{\"Proxy\":\"http://127.0.0.1:3000\"}}}},\"AllowFunnel\":{\"h.ts.net:443\":true}}";
    EQ(ts_serve_parse(other, (int)strlen(other), sv), 1); EQ(sv.proxyPort, -1); EQ(sv.other443, 1); EQ(strcmp(sv.proxy, "http://127.0.0.1:3000"), 0);
    const char* folder = "{\"Web\":{\"h.ts.net:443\":{\"Handlers\":{\"/\":{\"Path\":\"C:\\\\Users\\\\me\\\\site\"}}}}}";
    EQ(ts_serve_parse(folder, (int)strlen(folder), sv), 1); EQ(sv.other443, 1);
    const char* other8443 = "{\"Web\":{\"h.ts.net:8443\":{\"Handlers\":{\"/\":{\"Proxy\":\"http://127.0.0.1:3000\"}}}},\"AllowFunnel\":{\"h.ts.net:8443\":true}}";
    EQ(ts_serve_parse(other8443, (int)strlen(other8443), sv), 1); EQ(sv.other443, 0); EQ(sv.funnel, 0); EQ(sv.proxyPort, 0);   // another port: fine
    const char* fg = "{\"Foreground\":{\"abc\":{\"Web\":{\"h.ts.net:443\":{\"Handlers\":{\"/\":{\"Proxy\":\"http://127.0.0.1:3000\"}}}}}}}";
    EQ(ts_serve_parse(fg, (int)strlen(fg), sv), 1); EQ(sv.proxyPort, 0); EQ(sv.other443, 0);   // a session someone runs in a terminal
    const char* tcp = "{\"TCP\":{\"443\":{\"TCPForward\":\"127.0.0.1:22\"}}}";
    EQ(ts_serve_parse(tcp, (int)strlen(tcp), sv), 1); EQ(sv.other443, 1);
    EQ(ts_serve_parse("{\"Web\":", 7, sv), 0);
    EQ(ts_local_port("http://127.0.0.1:8770"), 8770); EQ(ts_local_port("http://localhost:8771/"), 8771); EQ(ts_local_port("127.0.0.1:9000"), 9000);
    EQ(ts_local_port("https+insecure://127.0.0.1:8772"), 8772); EQ(ts_local_port("http://192.168.1.5:8770"), 0); EQ(ts_local_port("http://127.0.0.1:8770/x"), 0);
    // what the funnel command prints
    char u[200];
    EQ(ts_line("Funnel is not enabled on your tailnet.", u, 200), TL_NONE);
    EQ(ts_line("         https://login.tailscale.com/f/funnel?node=nAbCdEf1234", u, 200), TL_APPROVE); EQ(strcmp(u, "https://login.tailscale.com/f/funnel?node=nAbCdEf1234"), 0);
    EQ(ts_line("https://steve-laptop.tail9f3c2.ts.net/\r", u, 200), TL_PUBLIC); EQ(strcmp(u, "https://steve-laptop.tail9f3c2.ts.net/"), 0);
    EQ(ts_line("Available on the internet: https://steve-laptop.tail9f3c2.ts.net.", u, 200), TL_PUBLIC); EQ(strcmp(u, "https://steve-laptop.tail9f3c2.ts.net"), 0);
    EQ(ts_line("|-- / proxy http://127.0.0.1:8770", u, 200), TL_NONE);
    EQ(ts_line("see https://tailscale.com/kb/1223/funnel", u, 200), TL_NONE);
    char why[64];
    ts_tail("Available on the internet:\n\nerror: listener already exists for port 443\r\n\n  \n", why, 64); EQ(strcmp(why, "error: listener already exists for port 443"), 0);
    ts_tail("", why, 64); EQ(why[0], 0);
    // arrays and nesting
    struct C { int n; char last[32]; } c; mem_zero(&c, sizeof c);
    auto v = [](void* x, const FjPath& p, char t, const char* val) { C& c = *(C*)x; c.n++; if (p.depth == 2 && t == 's') { int i = 0; for (; val[i] && i < 31; i++) c.last[i] = val[i]; c.last[i] = 0; } };
    const char* arr = "{\"a\":[1,\"x\",{\"b\":null}],\"c\":-2.5e3}";
    EQ(fj_walk(arr, (int)strlen(arr), v, &c), 1); EQ(c.n, 4); EQ(strcmp(c.last, "x"), 0);
    EQ(fj_walk("[1,2,]", 6, v, &c), 0); EQ(fj_walk("{\"a\" 1}", 7, v, &c), 0); EQ(fj_walk("tru", 3, v, &c), 0);
}

// A fake raster for layout tests: every character is 10 x px/2 wide, capitals from 2 to 12 (numbers) / 1 to 6 (labels).
struct FakeRas { int px[2]; int sp[2]; };
static void fr_select(void* c, int which, const OvFont& f, int px, bool) { FakeRas& r = *(FakeRas*)c; r.px[which] = px; r.sp[which] = f.spacing; }
static int fr_width(void* c, int which, const wchar_t* s) { FakeRas& r = *(FakeRas*)c; return wlen(s) * (r.px[which] / 2 + r.sp[which]); }
static void fr_metrics(void* c, int which, int* top, int* base) { FakeRas& r = *(FakeRas*)c; *top = which ? 1 : r.px[0] / 10; *base = which ? 1 + r.px[1] * 7 / 8 : r.px[0] * 7 / 10; }
static void fr_mask(void* c, int which, const wchar_t* s, u8* cov, int w, int h, int x, int y) {
    FakeRas& r = *(FakeRas*)c; int top = 0, base = 0; fr_metrics(c, which, &top, &base);
    int cw = r.px[which] / 2 + r.sp[which];
    for (int i = 0; s[i]; i++) for (int yy = y + top; yy < y + base; yy++) for (int xx = x + i * cw + 1; xx < x + i * cw + cw - 1; xx++)
        if (xx >= 0 && yy >= 0 && xx < w && yy < h) cov[yy * w + xx] = 255;
}
static void test_overlay() {
    OvSettings s; ov_defaults(s);
    EQW(s.num.face, L"Jersey 25"); EQW(s.lab.face, L"Press Start 2P"); EQ(s.num.size, 30); EQ(s.lab.size, 8);
    EQ(s.num.color, OV_RGB(255, 255, 255)); EQ(s.num.border, 2); EQ(s.num.borderColor, 0); EQ(s.lab.color, 0); EQ(s.corner, OVC_TR);
    EQ(ov_items_of(s.show), (1u << OV_FPS) | (1u << OV_CPUTEMP) | (1u << OV_GPUTEMP));
    EQ(ov_items_of(1u << OVS_NET), (1u << OV_DOWN) | (1u << OV_UP));
    OvFeed f; mem_zero(&f, sizeof f);
    f.have = (1u << OV_N) - 1; f.fps = 143.6f; f.cpuT = 45.2f; f.gpuT = 99; f.cpu = 37.4f; f.gpu = 104; f.down = 4250000; f.up = 310000;
    OvItem it[OV_N]; int n = ov_items(s, f, it);
    EQ(n, 3); EQW(it[0].num, L"144"); EQW(it[0].lab, L"FPS"); EQ(it[0].color, OV_RGB(255, 255, 255));
    EQW(it[1].num, L"45\x00B0"); EQW(it[1].lab, L"CPU"); EQ(it[1].color, s.tempGood);
    EQW(it[2].num, L"99\x00B0"); EQW(it[2].lab, L"GPU"); EQ(it[2].color, s.tempHigh);
    s.show = (1u << OVS_N) - 1; n = ov_items(s, f, it);
    EQ(n, 10); EQW(it[2].num, L"37%"); EQW(it[4].num, L"100%"); EQW(it[5].num, L"4.3M"); EQW(it[5].lab, L"DOWN"); EQW(it[6].num, L"310K"); EQW(it[6].lab, L"UP");
    f.cpuT = 84.4f; n = ov_items(s, f, it); EQ(it[1].color, s.tempGood); f.cpuT = 84.6f; n = ov_items(s, f, it); EQ(it[1].color, s.tempHigh);   // 85 shown: high
    f.have &= ~(1u << OV_FPS); n = ov_items(s, f, it); EQW(it[0].num, L"\x2014"); EQ(it[0].color, s.num.color);
    { wchar_t t[16]; WB w(t, 16); ov_rate(w, 400); EQW(t, L"0.4K"); }
    { wchar_t t[16]; WB w(t, 16); ov_rate(w, 999600); EQW(t, L"1.0M"); }
    { wchar_t t[16]; WB w(t, 16); ov_rate(w, 1.25e9); EQW(t, L"1.3G"); }
    // settings from a file are kept in range
    OvSettings b; ov_defaults(b); b.num.size = 999; b.num.border = 30; b.corner = 9; b.lab.face[0] = 0; b.cpuHigh = 5; ov_sanitize(b);
    EQ(b.num.size, 200); EQ(b.num.border, 10); EQ(b.corner, 3); EQW(b.lab.face, L"Press Start 2P"); EQ(b.cpuHigh, 40);
    // counter order: swapping two moves them on screen, and a damaged saved order falls back to the usual one
    { OvSettings c; ov_defaults(c); c.show = (1u << OVS_N) - 1; c.order[0] = OV_GPUTEMP; c.order[3] = OV_FPS;
      OvItem ci[OV_N]; int cn = ov_items(c, f, ci); EQ(cn, 10); EQ(ci[0].kind, OV_GPUTEMP); EQ(ci[3].kind, OV_FPS); EQ(ci[1].kind, OV_CPUTEMP);
      OvSettings d; ov_defaults(d); ov_order_unpack(d, ov_order_pack(c)); EQ(d.order[0], OV_GPUTEMP); EQ(d.order[3], OV_FPS);
      ov_order_unpack(d, 0x1111111); EQ(d.order[0], 0); EQ(d.order[6], 6);   // repeated entries
      ov_order_unpack(d, 0xF876543210ull); EQ(d.order[6], 6); EQ(d.order[9], 9);                      // out of range
      ov_order_unpack(d, 0); EQ(d.order[2], 2); }
    // Handheld mode: recognising handhelds, the battery estimator, the compact overlay
    EQ(hh_known_handheld(L"ASUSTeK COMPUTER INC.", L"ROG Ally RC71L_RC71L", L"ASUSTeK COMPUTER INC.", L"RC71L"), 1);
    EQ(hh_known_handheld(L"LENOVO", L"83E1", L"LENOVO", L"LNVNB161216"), 1);
    EQ(hh_known_handheld(L"Valve", L"Jupiter", L"Valve", L"Jupiter"), 1);
    EQ(hh_known_handheld(L"Acme", L"Jupiter", L"Acme", L"Jupiter"), 0);               // Jupiter alone isn't a Steam Deck
    EQ(hh_known_handheld(L"Micro-Star International", L"Claw A1M", L"MSI", L"MS-1T41"), 1);
    EQ(hh_known_handheld(L"Dell Inc.", L"XPS 15 9520", L"Dell Inc.", L"0X1234"), 0);
    EQ(hh_known_handheld(0, 0, 0, 0), 0);
    { HhEst e; mem_zero(&e, sizeof e);
      // 40 Wh left, steady 10 W draw: four hours
      for (int i = 0; i < 5; i++) hh_step(e, true, -10000, 40000, 50000, 80, -1, false, false, 1000 + i * 1000);
      NEAR(e.mW, 10000); EQ(e.pct, 80); EQ(e.leftMin, 240); EQ(e.state, 1); EQ(e.haveW, 1);
      // a game starts: 25 W. The estimate moves toward it without jumping to it
      hh_step(e, true, -25000, 40000, 50000, 80, -1, false, false, 6000);
      EQ(e.mW > 10000 && e.mW < 16000, 1);
      for (int i = 0; i < 120; i++) hh_step(e, true, -25000, 40000, 50000, 80, -1, false, false, 7000 + i * 1000);
      EQ(e.mW > 24900, 1); EQ(e.leftMin, 96);
      // the cable goes in: state changes, estimate restarts from the charge rate; time to full
      hh_step(e, true, 30000, 40000, 50000, 80, -1, true, true, 200000);
      EQ(e.state, 2); NEAR(e.mW, 30000); EQ(e.leftMin, -1); EQ(e.fullMin, 20);
      // a stale discharge reading while Windows says charging is ignored rather than shown as a discharge
      hh_step(e, true, -5000, 40000, 50000, 80, -1, true, true, 201000); EQ(e.mW < 30000 && e.mW >= 0, 1);
      // full on AC
      hh_step(e, true, 0, 50000, 50000, 100, -1, false, true, 300000); EQ(e.state, 3); EQ(e.pct, 100); EQ(e.leftMin, -1); EQ(e.fullMin, -1);
    }
    { HhEst e; mem_zero(&e, sizeof e);
      // no rate from the battery: fall back to Windows' own estimate and percent
      hh_step(e, false, 0, 0, 0, 55, 5400, false, false, 1000);
      EQ(e.haveW, 0); EQ(e.pct, 55); EQ(e.leftMin, 90);
      // a trickle under half a watt is too small to divide by: falls back too
      hh_step(e, true, -200, 40000, 50000, 80, 600, false, false, 2000); EQ(e.leftMin, 10);
      // clock going backwards doesn't poison the average
      hh_step(e, true, -10000, 40000, 50000, 80, -1, false, false, 500); NEAR(e.mW, 10000);
    }
    { wchar_t t[24]; WB w(t, 24); hh_time(w, 134, false); EQW(t, L"2h 14m");
      WB w2(t, 24); hh_time(w2, 45, false); EQW(t, L"45m"); WB w3(t, 24); hh_time(w3, 0, false); EQW(t, L"<1m");
      WB w4(t, 24); hh_time(w4, 134, true); EQW(t, L"2:14"); WB w5(t, 24); hh_time(w5, 125, true); EQW(t, L"2:05"); WB w6(t, 24); hh_time(w6, -1, false); EQW(t, L"\x2014");
      WB w7(t, 24); hh_watts(w7, 11400); EQW(t, L"11.4 W"); WB w8(t, 24); hh_watts(w8, 105000); EQW(t, L"105 W"); }
    { OvSettings o; ov_defaults(o); OvFeed f; mem_zero(&f, sizeof f);
      o.show = 1u << OVS_BATT; EQ(ov_items_of(o.show), (1u << OV_BATT) | (1u << OV_WATTS) | (1u << OV_LEFT));
      f.have = (1u << OV_N) - 1; f.batPct = 78; f.watts = 11.4f; f.leftMin = 134;
      OvItem it[OV_N]; int n = ov_items(o, f, it); EQ(n, 3);
      EQ(it[0].kind, OV_BATT); EQW(it[0].num, L"78%"); EQW(it[0].lab, L"BATT"); EQ(it[0].color, o.num.color);
      EQW(it[1].num, L"11.4W"); EQW(it[1].lab, L"WATTS"); EQW(it[2].num, L"2:14"); EQW(it[2].lab, L"LEFT");
      f.batPct = 15; n = ov_items(o, f, it); EQ(it[0].color, o.tempHigh);          // low battery is the high colour
      f.charging = true; f.leftMin = 20; n = ov_items(o, f, it); EQW(it[0].lab, L"CHRG"); EQW(it[2].lab, L"FULL"); EQW(it[2].num, L"20m");
      f.have &= ~(1u << OV_LEFT); n = ov_items(o, f, it); EQW(it[2].num, L"\x2014");
      ov_handheld_preset(o); EQ(o.on, 1); EQ(o.corner, OVC_TL); EQ(o.when, OVW_FULLSCREEN);
      EQ(ov_items_of(o.show), (1u << OV_FPS) | (1u << OV_CPUTEMP) | (1u << OV_BATT) | (1u << OV_WATTS) | (1u << OV_LEFT));
      OvSettings chk = o; ov_sanitize(chk); for (int i = 0; i < OV_N; i++) EQ(chk.order[i], o.order[i]);   // still a full permutation
      EQ(o.order[0], OV_FPS); EQ(o.order[2], OV_WATTS);
      // 64-bit order round trip
      OvSettings r; ov_defaults(r); ov_order_unpack(r, ov_order_pack(o)); for (int i = 0; i < OV_N; i++) EQ(r.order[i], o.order[i]); }
    // gaming performance killers
    { PkRes r;
      EQ(pk_ram(0x22, 6000, 4800, L"F5-6000J3038F16GX2-TZ5RK", false, r), 1); EQ(r.state, HK_WARN); EQW(r.value, L"4,800 MT/s, modules rated for 6,000");   // rated above running
      EQ(pk_ram(0x1A, 3600, 2133, L"x", false, r), 1); EQ(r.state, HK_WARN);
      EQ(pk_ram(0x22, 4800, 4800, L"CMK32GX5M2B6000C30", false, r), 1); EQ(r.state, HK_WARN);   // modules report base speed, part number says 6000
      EQ(pk_ram(0x22, 4800, 4800, L"M425R1GB4BB0-CQKOL", false, r), 1); EQ(r.state, HK_INFO);
      EQ(pk_ram(0x22, 4800, 4800, L"M425R1GB4BB0-CQKOL", true, r), 1); EQ(r.state, HK_OK);       // laptop memory: nothing to turn on
      EQ(pk_ram(0x22, 6000, 6000, L"F5-6000J3038F16GX2", false, r), 1); EQ(r.state, HK_OK); EQW(r.value, L"6,000 MT/s, at its rated speed");
      EQ(pk_ram(0x1A, 3600, 3600, L"F4-3600C16D", false, r), 1); EQ(r.state, HK_OK);
      EQ(pk_ram(0x18, 1600, 1333, L"", false, r), 0); EQ(pk_ram(0x22, 0, 0, L"", false, r), 0);   // DDR3 / nothing read: not applicable
      EQ(pk_part_speed(0x22, L"KF560C40-16", 4800), 0); EQ(pk_part_speed(0x1A, L"CMK16GX4M2B3200C16", 2400), 3200);
      // Resizable BAR
      EQ(pk_bar(16ull << 30, 256ull << 20, false, r), 1); EQ(r.state, HK_WARN); EQW(r.value, L"Off, the processor sees 256 MB of the card's 16 GB");
      EQ(pk_bar(16ull << 30, 16ull << 30, false, r), 1); EQ(r.state, HK_OK); EQW(r.value, L"On, a window of 16 GB");
      EQ(pk_bar(12ull << 30, 16ull << 30, false, r), 1); EQ(r.state, HK_OK);                  // a 12 GB card maps a 16 GB window
      EQ(pk_bar(16ull << 30, 8ull << 30, false, r), 1); EQ(r.state, HK_INFO);
      EQ(pk_bar(16ull << 30, 256ull << 20, true, r), 0); EQ(pk_bar(512ull << 20, 256ull << 20, false, r), 0); EQ(pk_bar(16ull << 30, 0, false, r), 0);
      { u8 d[32]; mem_zero(d, 32); d[8 + 5] = 0x04; d[16] = 0xFF; d[16 + 7] = 0; // base 0x0400_0000_0000, end ...FF
        u64 end = 0x0400000000FFull + 0x3FFFFFF00ull; for (int i = 0; i < 8; i++) d[16 + i] = (u8)(end >> (8 * i));
        u64 b = 0; EQ(pk_mem_res_bytes(d, 32, b), 1); EQ(b, end - 0x040000000000ull + 1); EQ(pk_mem_res_bytes(d, 31, b), 0); }
      // PCIe link
      EQ(pk_pcie(4, 8, 4, 16, 90, r), 1); EQ(r.state, HK_WARN); EQW(r.value, L"PCIe Gen 4 x8, card supports x16");
      EQ(pk_pcie(1, 8, 4, 16, 2, r), 1); EQ(r.state, HK_INFO);                                  // idle: the link is saving power
      EQ(pk_pcie(4, 16, 4, 16, 90, r), 1); EQ(r.state, HK_OK); EQW(r.value, L"PCIe Gen 4 x16");
      EQ(pk_pcie(4, 8, 4, 8, 90, r), 1); EQ(r.state, HK_OK);                                    // an x8 card in a full link
      EQ(pk_pcie(3, 16, 4, 16, 90, r), 1); EQ(r.state, HK_INFO);
      EQ(pk_pcie(0, 0, 4, 16, 90, r), 0);
      // refresh rate
      EQ(pk_refresh(60, 144, 2560, 1440, r), 1); EQ(r.state, HK_WARN); EQW(r.value, L"2560\x00D7" L"1440 at 60 Hz, up to 144 Hz available");
      EQ(pk_refresh(144, 144, 2560, 1440, r), 1); EQ(r.state, HK_OK);
      EQ(pk_refresh(60, 60, 1920, 1080, r), 1); EQ(r.state, HK_OK);
      EQ(pk_refresh(60, 75, 1920, 1080, r), 1); EQ(r.state, HK_INFO);
      EQ(pk_refresh(75, 165, 2560, 1440, r), 1); EQ(r.state, HK_INFO);
      EQ(pk_refresh(0, 0, 0, 0, r), 0);
      // power plan
      EQ(pk_power(100, 2, 0, 33, 1, r), 1); EQ(r.state, HK_OK); EQW(r.value, L"Not holding the processor back");
      EQ(pk_power(80, 0, 0, 33, 1, r), 1); EQ(r.state, HK_WARN); EQW(r.value, L"max processor state 80%, boost off");
      EQ(pk_power(100, 2, 3600, 80, 0, r), 1); EQ(r.state, HK_WARN); EQW(r.value, L"clock capped at 3600 MHz, leans to power saving, mode: Best power efficiency");
      EQ(pk_power(-1, -1, 0, -1, -1, r), 0); }
    // layout
    ov_defaults(s); FakeRas fr = {{0, 0}, {0, 0}};
    OvRaster r = {&fr, fr_select, fr_width, fr_metrics, fr_mask};
    f.have = (1u << OV_N) - 1; f.fps = 144; f.cpuT = 45; f.gpuT = 99;
    n = ov_items(s, f, it);
    OvLayout L; ov_layout(s, it, n, r, 1.0f, L);
    EQ(L.numPx, 30); EQ(L.labPx, 8); EQ(L.bN, 2); EQ(L.bL, 0); EQ(L.n, 3);
    // number "144": 3 x 15 = 45 wide, plus the outline on both sides; "45°" also 45
    EQ(L.p[0].x0, 0); EQ(L.p[0].x1, 49); EQ(L.p[0].numX, 2); EQ(L.p[1].x0, 57); EQ(L.w, 49 * 3 + 8 * 2);
    // capitals: numbers 3..21 in a 30 px font -> 18 tall; outline 2 above; labels 7 tall below the outline and a 1 px gap
    EQ(L.p[0].numY, 2 - 3); EQ(L.p[0].labY, 2 + 18 + 2 + 1 - 1); EQ(L.h, 2 + 18 + 2 + 1 + 7);
    EQ(L.p[0].labX, (49 - 12) / 2);   // "FPS": 3 x 4, centred
    s.labels = false; ov_layout(s, it, n, r, 1.0f, L); EQ(L.h, 2 + 18 + 2);
    s.labels = true; ov_layout(s, it, n, r, 1.5f, L); EQ(L.numPx, 45); EQ(L.labPx, 12); EQ(L.bN, 3);
    // the picture
    ov_defaults(s); OvImage im; mem_zero(&im, sizeof im);
    EQ(ov_render(s, f, r, 1.0f, im, L), 1); EQ(im.w, L.w); EQ(im.h, L.h);
    // inside a "1" of "144": white; 1 px outside it: black outline; far away: clear
    int cx = L.p[0].numX + 5, cy = L.p[0].numY + 10;
    EQ(im.px[cy * im.w + cx], 0xFFFFFFFFu);
    EQ(im.px[cy * im.w + L.p[0].numX], 0xFF000000u);
    EQ(im.px[(im.h - 1) * im.w + im.w - 1], 0u);
    int gx = L.p[2].numX + 5;   // "99°" in the high colour
    EQ(im.px[cy * im.w + gx] & 0xFFFFFF, 0xFF6868u);
    ov_free(im);
    // the outline brush: radius 1 is the full 3x3 square, radius 2 leaves out only the far corners
    EQ(ov_reach(1, 0), 1); EQ(ov_reach(1, 1), 1); EQ(ov_reach(2, 0), 2); EQ(ov_reach(2, 1), 2); EQ(ov_reach(2, 2), 1); EQ(ov_reach(10, 10), 3);
    static u8 src[20 * 20], dst[20 * 20], tmp[20 * 20]; mem_zero(src, sizeof src); src[10 * 20 + 10] = 255;
    ov_dilate(src, dst, tmp, 20, 20, 2, 0, 0, 20, 20);
    int cnt = 0; for (int i = 0; i < 400; i++) if (dst[i]) cnt++;
    EQ(cnt, 21); EQ(dst[8 * 20 + 9], 255); EQ(dst[8 * 20 + 8], 0); EQ(dst[12 * 20 + 12], 0); EQ(dst[10 * 20 + 12], 255);
    // blending: half-covered white over clear, then black over it
    u32 px[1] = {0}; u8 a[1] = {128};
    ov_over(px, a, 1, 0, 0, 1, 1, OV_RGB(255, 255, 255)); EQ(px[0], 0x80808080u);
    a[0] = 255; ov_over(px, a, 1, 0, 0, 1, 1, OV_RGB(0, 0, 0)); EQ(px[0], 0xFF000000u);
    // placement on a 1920 x 1080 monitor
    int x, y;
    ov_place(OVC_TR, 2, 2, 4, 1.0f, 0, 0, 1920, 1080, 163, 30, x, y); EQ(x, 1920 - 4 - 163); EQ(y, 2);
    ov_place(OVC_BL, 2, 10, 4, 1.0f, 0, 0, 1920, 1080, 163, 30, x, y); EQ(x, 4); EQ(y, 1080 - 10 - 30);
    ov_place(OVC_BR, 0, 0, 0, 1.5f, -1920, 0, 0, 1080, 100, 50, x, y); EQ(x, -100); EQ(y, 1030);
    ov_place(OVC_TR, 5, 0, 5, 2.0f, 0, 0, 100, 100, 300, 50, x, y); EQ(x, 0); EQ(y, 10);   // wider than the screen: its left edge
}

static void test_fps() {
    EQ(fps_kind(kFpsDxgi, 42), FPS_RUNTIME); EQ(fps_kind(kFpsDxgi, 55), FPS_RUNTIME); EQ(fps_kind(kFpsDxgi, 43), FPS_NONE);
    EQ(fps_kind(kFpsD3d9, 1), FPS_RUNTIME); EQ(fps_kind(kFpsDxgKrnl, 184), FPS_KERNEL); EQ(fps_kind(kFpsDxgKrnl, 42), FPS_NONE);
    u8 other[16] = {1}; EQ(fps_kind(other, 42), FPS_NONE);
    static FpsTable T; mem_zero(&T, sizeof T);
    const u64 F = 10000000;   // QPC ticks per second
    for (int i = 0; i <= 144; i++) fps_add(T, 1234, FPS_RUNTIME, 5 * F + (u64)i * F / 144);   // 144 fps for a second
    for (int i = 0; i <= 300; i++) fps_add(T, 1234, FPS_KERNEL, 5 * F + (u64)i * F / 300);    // its kernel presents don't count
    float v = 0;
    EQ(fps_rate(T, 1234, 6 * F, F, v), 1); EQ((int)(v + 0.5f), 144);
    EQ(fps_rate(T, 1234, 9 * F, F, v), 0);                                                      // 3 s quiet: no reading
    for (int i = 0; i <= 60; i++) fps_add(T, 777, FPS_KERNEL, 2 * F + (u64)i * F / 60);       // an OpenGL game: kernel presents only
    EQ(fps_rate(T, 777, 3 * F, F, v), 1); EQ((int)(v + 0.5f), 60);
    EQ(fps_rate(T, 999, 3 * F, F, v), 0); EQ(fps_rate(T, 0, 3 * F, F, v), 0);
    // over the last second only, even with more in the ring
    static FpsTable U; mem_zero(&U, sizeof U);
    for (int i = 0; i < 100; i++) fps_add(U, 5, FPS_RUNTIME, (u64)i * F / 30);                 // 30 fps for 3.3 s...
    for (int i = 1; i <= 120; i++) fps_add(U, 5, FPS_RUNTIME, 99 * F / 30 + (u64)i * F / 120); // ...then 120 fps for a second
    EQ(fps_rate(U, 5, 99 * F / 30 + F, F, v), 1); EQ((int)(v + 0.5f), 120);
    // a ring that wraps: 1000 fps keeps the newest 512
    static FpsTable W; mem_zero(&W, sizeof W);
    for (int i = 0; i < 3000; i++) fps_add(W, 9, FPS_RUNTIME, (u64)i * F / 1000);
    EQ(W.p[0].rt.n, FPS_RING); EQ(fps_rate(W, 9, 3 * F, F, v), 1); EQ((int)(v + 0.5f), 1000);
    // more programs than slots: the quietest goes
    static FpsTable X; mem_zero(&X, sizeof X);
    for (u32 p = 1; p <= FPS_PROCS + 1; p++) fps_add(X, p, FPS_RUNTIME, (u64)p * F);
    int has1 = 0, hasLast = 0; for (int i = 0; i < FPS_PROCS; i++) { if (X.p[i].pid == 1) has1 = 1; if (X.p[i].pid == FPS_PROCS + 1) hasLast = 1; }
    EQ(has1, 0); EQ(hasLast, 1);
}

static void test_vendor() {
    // Intel: power limit units both ways
    EQ((int)igcl_to_mw(150.0, IGCL_UNITS_WATTS), 150000); EQ((int)igcl_to_mw(150000.0, IGCL_UNITS_MILLIWATTS), 150000);
    EQ((int)igcl_to_mw(-5.0, IGCL_UNITS_WATTS), 0); EQ((int)igcl_to_mw(10.0, IGCL_UNITS_PERCENT), 0);
    EQ((int)igcl_from_mw(150000, IGCL_UNITS_WATTS), 150); EQ((int)igcl_from_mw(150000, IGCL_UNITS_MILLIWATTS), 150000);
    // Intel flat fan table
    static IgclFanTable ft; igcl_flat_table(ft, 55, sizeof ft);
    EQ(ft.numPoints, 2); EQ((int)ft.Size, (int)sizeof ft); EQ(ft.table[0].speed.speed, 55); EQ(ft.table[1].speed.speed, 55);
    EQ((int)ft.table[0].temperature, 20); EQ((int)ft.table[1].temperature, 100); EQ(ft.table[1].speed.units, IGCL_FAN_UNITS_PERCENT);
    EQ((int)ft.table[1].Size, (int)sizeof(IgclFanPoint)); EQ((int)ft.table[1].speed.Size, (int)sizeof(IgclFanSpeed));
    // AMD: Overdrive8 stores absolute limits, the page works in offsets
    EQ(od8_to_offset(2600, 2500), 100); EQ(od8_to_offset(2400, 2500), -100);
    EQ(od8_from_offset(100, 2500, 2000, 2700), 2600); EQ(od8_from_offset(500, 2500, 2000, 2700), 2700); EQ(od8_from_offset(-900, 2500, 2000, 2700), 2000);
    EQ((int)od8_pct_to_mw(0), 100000); EQ((int)od8_pct_to_mw(15), 115000); EQ((int)od8_pct_to_mw(-10), 90000);
    EQ(od8_mw_to_pct(115000), 15); EQ(od8_mw_to_pct(90000), -10); EQ(od8_mw_to_pct(od8_pct_to_mw(7)), 7);
    Od8FanPlan fp; od8_flat_fan(fp, 60, 25, 100, 20, 100);
    EQ(fp.temp[0], 25); EQ(fp.temp[4], 100); EQ(fp.temp[2], 62); EQ(fp.speed[0], 60); EQ(fp.speed[4], 60);
    for (int i = 1; i < VT_OD8_FAN_CURVE_PTS; i++) EQ(fp.temp[i] > fp.temp[i - 1], 1);
    od8_flat_fan(fp, 5, 25, 100, 20, 100); EQ(fp.speed[0], 20);            // below the driver's minimum
    od8_flat_fan(fp, 150, 25, 100, 20, 100); EQ(fp.speed[3], 100);         // above its maximum
    // ADL adapter PNP string -> device id
    EQ((int)adl_pnp_device("PCI\\VEN_1002&DEV_73BF&SUBSYS_0E3A1002&REV_C1"), 0x73BF);
    EQ((int)adl_pnp_device("PCI\\VEN_1002&DEV_164e&SUBSYS"), 0x164E);
    EQ((int)adl_pnp_device("PCI\\VEN_1002"), 0); EQ((int)adl_pnp_device(""), 0); EQ((int)adl_pnp_device("DEV_ZZZZ"), 0);
    // struct sizes the drivers expect (checked against the vendors' headers by tests/vendor_layout.cpp)
    EQ((int)sizeof(IgclOcProps), 440); EQ((int)sizeof(IgclFanTable), 908); EQ((int)sizeof(IgclAdapterProps), 320); EQ((int)sizeof(AdlAdapterInfo), 1572);
}

static void test_dram() {
    u32 r[UMC_N]; mem_zero(r, sizeof r);
    r[UMC_RATIO] = 3000u | (1u << 17) | (1u << 18) | (1u << 16);                 // DDR5-6000, 2T, gear-down on, bank groups
    r[UMC_T1] = (36u << 24) | (36u << 16) | (96u << 8) | 30u;                    // CL30, tRCD 36/36, tRAS 96
    r[UMC_T2] = (36u << 24) | (36u << 16) | (132u << 8) | 132u;                  // tRP 36, tRC 132
    r[UMC_T3] = (12u << 24) | (12u << 8) | 8u;                                   // tRTP 12, tRRD_L 12, tRRD_S 8
    r[UMC_FAW] = 32; r[UMC_WTR] = (24u << 16) | (6u << 8) | 28u;                 // tFAW 32, tWTR_L 24, tWTR_S 6, tCWL 28
    r[UMC_WR] = 48; r[UMC_REFI] = 11700;
    r[UMC_RDRD] = (5u << 24) | (3u << 16) | (8u << 8) | 8u; r[UMC_WRWR] = (5u << 24) | (3u << 16) | (8u << 8) | 8u;
    r[UMC_RDWR] = (16u << 8) | 12u;
    r[UMC_RFC0] = 0x00C00138u; r[UMC_RFC1] = (240u << 16) | 480u;                // first copy is the unprogrammed default
    r[UMC_RFCSB1] = 0; r[UMC_RFCSB2] = 300u;
    DramTimings t; EQ(dram_decode_ddr5(r, t), 1);
    EQ(t.dataRate, 6000); EQ(t.cmd2t, 1); EQ(t.gdm, 1); EQ(t.bankGroups, 1);
    EQ(t.cl, 30); EQ(t.rcdrd, 36); EQ(t.rcdwr, 36); EQ(t.ras, 96); EQ(t.rp, 36); EQ(t.rc, 132);
    EQ(t.rtp, 12); EQ(t.rrdl, 12); EQ(t.rrds, 8); EQ(t.faw, 32); EQ(t.wtrl, 24); EQ(t.wtrs, 6); EQ(t.cwl, 28); EQ(t.wr, 48);
    EQ(t.refi, 11700); EQ(t.rfc1, 480); EQ(t.rfc2, 240); EQ(t.rfcsb, 300);
    EQ(t.rdrdscl, 5); EQ(t.rdrdsc, 3); EQ(t.rdrdsd, 8); EQ(t.rdrddd, 8); EQ(t.wrwrscl, 5); EQ(t.rdwr, 16); EQ(t.wrrd, 12);
    EQ((int)(dram_ns(30, 6000) * 1000 + 0.5), 10000);                            // CL30 at 6000 MT/s = 10.0 ns
    EQ((int)(dram_ns(480, 6000) + 0.5), 160);
    // against JEDEC: 10 ns vs a 13.75 ns SPD tAA is 27% faster; equal is 0
    EQ(dram_vs_jedec_pct(30, 6000, 13750), -27); EQ(dram_vs_jedec_pct(30, 6000, 10000), 0); EQ(dram_vs_jedec_pct(30, 6000, 0), 0);
    // implausible: a disabled channel, a wrong data rate, CL out of range, tRC below tRAS
    u32 z[UMC_N]; mem_zero(z, sizeof z); EQ(dram_decode_ddr5(z, t), 0); EQ(t.valid, 0);
    u32 b1[UMC_N]; mem_copy(b1, r, sizeof r); b1[UMC_RATIO] = 900; EQ(dram_decode_ddr5(b1, t), 0);
    u32 b2[UMC_N]; mem_copy(b2, r, sizeof r); b2[UMC_T1] = (36u << 24) | (36u << 16) | (96u << 8) | 5u; EQ(dram_decode_ddr5(b2, t), 0);
    u32 b3[UMC_N]; mem_copy(b3, r, sizeof r); b3[UMC_T2] = (36u << 24) | (36u << 16) | (60u << 8) | 60u; EQ(dram_decode_ddr5(b3, t), 0);
    // processors covered
    EQ(dram_cpu_supported(0x1A, 0x40), 1); EQ(dram_cpu_supported(0x19, 0x61), 1); EQ(dram_cpu_supported(0x19, 0xA0), 1);
    EQ(dram_cpu_supported(0x19, 0x21), 0); EQ(dram_cpu_supported(0x17, 0x71), 0); EQ(dram_cpu_supported(6, 0xB7), 0);
}

static void test_sysperf() {
    // V-Cache: two CCDs, one with triple the L3
    L3Group g[2] = {{0x00FFull, 98304}, {0xFF00ull, 32768}};
    EQ(pin_vcache_group(g, 2), 0);
    L3Group eq[2] = {{0xFFull, 32768}, {0xFF00ull, 32768}};
    EQ(pin_vcache_group(eq, 2), -1);                      // identical CCDs: nothing to choose
    L3Group one[1] = {{0xFFFFull, 32768}};
    EQ(pin_vcache_group(one, 1), -1);
    L3Group close_[2] = {{0xFFull, 33000}, {0xFF00ull, 32768}};
    EQ(pin_vcache_group(close_, 2), -1);                  // under 1.25x apart
    L3Group zero[2] = {{0xFFull, 0}, {0xFF00ull, 0}};
    EQ(pin_vcache_group(zero, 2), -1);
    // P-cores: 4 P cores with hyperthreads (0..7, class 1) and 4 E cores (8..11, class 0)
    int eff[64]; for (int i = 0; i < 64; i++) eff[i] = -1;
    for (int i = 0; i < 8; i++) eff[i] = 1; for (int i = 8; i < 12; i++) eff[i] = 0;
    EQ(pin_pcore_mask(eff, 64), 0xFFll);
    for (int i = 0; i < 12; i++) eff[i] = 1;
    EQ(pin_pcore_mask(eff, 64), 0);                       // all alike: not hybrid
    EQ(pin_pcore_mask(eff, 65), 0);                       // more than one processor group
    // target mask stays inside the process's allowed set
    EQ(pin_target_mask(PIN_PCORE, 0xFFull, g, 2, 0xFFFFull), 0xFFll);
    EQ(pin_target_mask(PIN_PCORE, 0xFFull, g, 2, 0x0Full), 0x0Fll);
    EQ(pin_target_mask(PIN_VCACHE, 0, g, 2, 0xFFFFull), 0xFFll);
    EQ(pin_target_mask(PIN_VCACHE, 0, eq, 2, 0xFFFFull), 0);
    EQ(pin_target_mask(PIN_PCORE, 0, g, 2, 0xFFFFull), 0);
    EQ(pin_target_mask(PIN_OFF, 0xFFull, g, 2, 0xFFFFull), 0);
    EQ(pin_name_match(L"Game.EXE", L"game.exe"), 1);
    EQ(pin_name_match(L"game.exe", L"game"), 0);
    EQ(pin_name_match(L"game.exe", L""), 0);
    EQ(hags_state(false, 2), -1); EQ(hags_state(true, 2), 1); EQ(hags_state(true, 1), 0); EQ(hags_state(true, 0), -1);
    EQ(timer_hundredths_ms(5000), 50); EQ(timer_hundredths_ms(156250), 1563); EQ(timer_hundredths_ms(10000), 100);
}
static void test_dash() {
    char pin[PIN_DIGITS + 1]; u8 r0[4] = {0, 0, 0, 0}, r1[4] = {0xFF, 0xE0, 0xF5, 0x05};
    pin_make(r0, pin); EQ(strlen(pin), 8); EQ(pin_valid(pin), 1); pin_make(r1, pin); EQ(pin_valid(pin), 1);
    for (int i = 0; i < 4000; i++) { u8 rr[4] = { (u8)(i * 7), (u8)(i >> 3), (u8)(i * 13), (u8)(i * 31) }; pin_make(rr, pin); if (!pin_valid(pin)) { EQ(i, -1); break; } }
    EQ(pin_valid("12345678"), 1); EQ(pin_valid("123456"), 0); EQ(pin_valid("123456789"), 0); EQ(pin_valid("1234567a"), 0); EQ(pin_valid("1234"), 0);
    PinGuard g = {0, 0, 0};
    EQ(pin_try(g, "12345678", "12345678", 1000), PIN_OK);
    EQ(pin_try(g, "11111111", "12345678", 1000), PIN_WRONG); EQ(pin_try(g, "abc", "12345678", 1000), PIN_BAD);
    EQ(pin_try(g, "11111111", "12345678", 1000), PIN_WRONG); EQ(pin_try(g, "11111111", "12345678", 1000), PIN_WRONG);
    EQ(pin_try(g, "22222222", "12345678", 1000), PIN_LOCKED);             // fifth miss locks
    EQ(pin_try(g, "12345678", "12345678", 2000), PIN_LOCKED);             // right PIN refused while locked
    EQ(pin_lock_secs(g, 1000), 300);
    EQ(pin_try(g, "12345678", "12345678", 1000 + PIN_LOCK_MS), PIN_OK);   // lock expired, and a success clears the doubling
    EQ(g.lockouts, 0);
    // a second lockout doubles, up to an hour
    { PinGuard h = {0, 0, 0}; u64 now = 10; int prev = 0;
      for (int round = 0; round < 6; round++) { for (int i = 0; i < PIN_TRIES; i++) pin_try(h, "000000", "12345678", now); int s = pin_lock_secs(h, now); EQ(s >= prev, 1); prev = s; now += PIN_LOCK_MAX_MS + 1; }
      EQ(prev, 3600); }
    // one-time download tickets
    { TicketSlot ts[TK_SLOTS]; mem_zero(ts, sizeof ts); u8 rb[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}; char tk[40], tk2[40];
      tk_make(ts, TK_SLOTS, rb, "a.txt", 1000, tk); EQ(strlen(tk), 26);
      EQ(tk_use(ts, TK_SLOTS, tk, "b.txt", 1500), 0);                       // wrong file: refused (and the ticket is spent)
      tk_make(ts, TK_SLOTS, rb, "a.txt", 1000, tk);
      EQ(tk_use(ts, TK_SLOTS, tk, "a.txt", 1500), 1); EQ(tk_use(ts, TK_SLOTS, tk, "a.txt", 1600), 0);   // once only
      rb[0] = 99; tk_make(ts, TK_SLOTS, rb, "a.txt", 1000, tk2); EQ(tk_use(ts, TK_SLOTS, tk2, "a.txt", 1000 + TK_LIFE_MS + 1), 0);   // expired
      EQ(tk_use(ts, TK_SLOTS, "", "a.txt", 1), 0); }
    // activity log: newest kept, repeated wrong keys from one device are rate-limited
    { AuditLog al; mem_zero(&al, sizeof al); u8 ip[4] = {192,168,1,5};
      EQ(au_bad_due(al, ip, 1000), 1); EQ(au_bad_due(al, ip, 1500), 0); EQ(au_bad_due(al, ip, 1000 + 60000), 1);
      for (int i = 0; i < AU_CAP + 5; i++) au_add(al, AU_ACT, ip, i, 100 + i); EQ(al.n <= AU_CAP, 1); }
    // SHA-256 and HMAC-SHA-256 against the published test vectors
    { u8 d[32]; char h[65];
      sha256("abc", 3, d); hex_text(d, 32, h); EQ(strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), 0);
      sha256("", 0, d); hex_text(d, 32, h); EQ(strcmp(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), 0);
      const char* m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; sha256(m448, 56, d); hex_text(d, 32, h); EQ(strcmp(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"), 0);
      hmac_sha256((const u8*)"Jefe", 4, "what do ya want for nothing?", 28, 0, 0, d); hex_text(d, 32, h); EQ(strcmp(h, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"), 0);
      u8 big[131]; for (int i = 0; i < 131; i++) big[i] = 0xaa;
      hmac_sha256(big, 131, "Test Using Larger Than Block-Size Key - Hash Key First", 54, 0, 0, d); hex_text(d, 32, h); EQ(strcmp(h, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"), 0);
      hmac_sha256((const u8*)"Jefe", 4, "what do ya ", 11, "want for nothing?", 17, d); hex_text(d, 32, h); EQ(strcmp(h, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"), 0); }
    // the challenge login: one use, bound to the request, the address and the clock
    { ChSlot ch[CH_SLOTS]; mem_zero(ch, sizeof ch); u8 ip[4] = {192,168,1,7}, ip2[4] = {192,168,1,8}; u8 rb[16] = {9,8,7,6,5,4,3,2,1,0,1,2,3,4,5,6}; char nonce[40], proof[70], hdr[130];
      const char* key = "abcdefghijklmnopqrstuvwxyz";
      DevKey dv[2]; mem_zero(dv, sizeof dv);
      strcpy(dv[0].id, "0a1b2c3d"); strcpy(dv[0].key, key); dv[0].used = true;
      strcpy(dv[1].id, "ffeeddcc"); strcpy(dv[1].key, "zyxwvutsrqponmlkjihgfedcba"); dv[1].used = true;
      #define MKH(dev, M, P, Q) do { ch_make(ch, rb, ip, 1000, nonce); nft_proof(dv[dev].key, nonce, M, P, Q, proof); snprintf(hdr, sizeof hdr, "%s.%s.%s", dv[dev].id, nonce, proof); } while (0)
      MKH(0, "GET", "/api/live", "h=1");
      EQ(nft_auth(ch, hdr, dv, 2, "GET", "/api/live", "h=1", ip, 2000), 0);                    // device index 0
      EQ(nft_auth(ch, hdr, dv, 2, "GET", "/api/live", "h=1", ip, 2100), -1);                   // replay: nonce used up
      rb[0] = 1; MKH(1, "GET", "/api/live", "");
      EQ(nft_auth(ch, hdr, dv, 2, "GET", "/api/live", "", ip, 2000), 1);                       // the second device
      rb[0] = 2; MKH(0, "GET", "/api/live", "h=1");
      EQ(nft_auth(ch, hdr, dv, 2, "POST", "/api/live", "h=1", ip, 2000), -1);                  // changed method
      rb[0] = 3; MKH(0, "POST", "/api/act", "do=restart");
      EQ(nft_auth(ch, hdr, dv, 2, "POST", "/api/act", "do=shutdown", ip, 2000), -1);           // changed query
      rb[0] = 4; MKH(0, "GET", "/api/live", "");
      EQ(nft_auth(ch, hdr, dv, 2, "GET", "/api/live", "", ip2, 2000), -1);                     // another address
      rb[0] = 5; MKH(0, "GET", "/api/live", "");
      dv[0].used = false; EQ(nft_auth(ch, hdr, dv, 2, "GET", "/api/live", "", ip, 2000), -1); dv[0].used = true;   // revoked device
      rb[0] = 6; MKH(0, "GET", "/api/live", "");
      { char h2[130]; snprintf(h2, sizeof h2, "ffeeddcc%s", hdr + 8); EQ(nft_auth(ch, h2, dv, 2, "GET", "/api/live", "", ip, 2000), -1); }   // device 0's proof under device 1's id
      rb[0] = 7; MKH(0, "GET", "/api/live", "");
      EQ(nft_auth(ch, hdr, dv, 2, "GET", "/api/live", "", ip, 1000 + CH_LIFE_MS + 1), -1);     // too late
      EQ(nft_auth(ch, "short", dv, 2, "GET", "/", "", ip, 1), -1); EQ(nft_auth(ch, "", dv, 2, "GET", "/", "", ip, 1), -1);
      // one device asking over and over can't push another's nonce out
      u8 other[4] = {10,0,0,2}; rb[0] = 77; char on[40]; ch_make(ch, rb, other, 5000, on);
      for (int i = 0; i < 50; i++) { rb[0] = (u8)(100 + i); char tmp[40]; ch_make(ch, rb, ip, 5000, tmp); }
      EQ(ch_take(ch, on, other, 5001), 1); }
    { char pr[70], kx[80]; enroll_proof("abcdefghijklmnopqrstuvwxyz", pr); enroll_seal("abcdefghijklmnopqrstuvwxyz", "zyxwvutsrqponmlkjihgfedcba", kx);
      EQ(strcmp(pr, "19c327c7cdee8bf5e2773c8260a880ce521c8b2aecf617bd588d43c2b098a981"), 0); EQ(strcmp(kx, "a075dd438274f497aad2b83aae88bd6656b2bb57625de21c1e89"), 0); }
    { char cm[70]; enroll_certmac("abcdefghijklmnopqrstuvwxyz", "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", cm);
      EQ(strcmp(cm, "be6ec243e9cd9477c173e6d077c9bf1afdfbda58c684e9c72c4c9f36c9531ddb"), 0); }
    {   // long-term history: records, file lines, days, trend
        HistAcc a; hist_acc_reset(a, 1000); HistRec r; for (int i = 0; i < 310; i++) hist_acc_add(a, true, 60 + (i % 2) * 10, true, 50, true, 40, i % 3 == 0, 30);
        EQ(hist_acc_take(a, 1200, r), 0);   // not 5 minutes yet
        EQ(hist_acc_take(a, 1305, r), 1); EQ(r.t, 1000 + 305 / 2); EQ((int)(r.cpuAvg + 0.5), 65); EQ((int)r.cpuMax, 70); EQ((int)r.gpuAvg, 50); EQ(r.flags & HF_POWER, 0); EQ(r.flags & HF_CPU, HF_CPU); EQ(r.flags & HF_LOAD, HF_LOAD);
        EQ(a.n, 0); EQ(a.start, 1305);   // the next one starts clean
        for (int i = 0; i < 20; i++) hist_acc_add(a, true, 60, false, 0, true, 10, false, 0); EQ(hist_acc_take(a, 1700, r), 0);   // too few samples (a sleep): no record
        hist_acc_reset(a, 0); for (int i = 0; i < 100; i++) hist_acc_add(a, false, 0, false, 0, true, 10, false, 0); EQ(hist_acc_take(a, 400, r), 0);   // nothing temperature-like: no record
        HistRec q; memset(&q, 0, sizeof q); q.t = 1763000000; q.cpuAvg = 65.4f; q.cpuMax = 88.0f; q.gpuAvg = 50; q.gpuMax = 70.5f; q.load = 40; q.power = 45.5f; q.flags = 15;
        char ln[200]; EQ(hist_line(q, ln, 200), 1); EQ(strcmp(ln, "NH1|1763000000|654|880|500|705|400|455|15\n"), 0);
        HistRec p; EQ(hist_parse(ln, p), 1); EQ(p.t, 1763000000); EQ((int)(p.cpuAvg * 10 + 0.5), 654); EQ(p.flags, 15);
        EQ(hist_parse("NH1|0|1|1|1|1|1|1|1", p), 0); EQ(hist_parse("NH1|5|1|1|1|1|1|1|99", p), 0); EQ(hist_parse("NH2|5|1|1|1|1|1|1|1", p), 0); EQ(hist_parse("NH1|5|1|1|1", p), 0);
        static HistRec h[3000]; int n = 0; i64 now = 100 * 86400;   // 40 days of data, 12 records an hour for 3 hours a day
        for (int d = 40; d >= 1; d--) for (int k = 0; k < 36; k++) { HistRec& x = h[n++]; memset(&x, 0, sizeof x); x.t = now - d * 86400 + k * 300; x.cpuAvg = d > 7 ? 60 : 68; x.cpuMax = x.cpuAvg + 10; x.gpuAvg = 55; x.gpuMax = 60; x.load = 50; x.power = 40; x.flags = 15; }
        static HistDay days[HIST_MAX_DAYS]; int dn = hist_days(h, n, days, HIST_MAX_DAYS); EQ(dn, 40); EQ((int)days[0].cpuAvg, 60); EQ((int)days[39].cpuAvg, 68); EQ((int)days[39].cpuMax, 78); EQ(days[0].n, 36);
        EQ(hist_days(h, n, days, 14), 14); EQ(days[13].day, h[n - 1].t / 86400);
        HistTrend tr = hist_trend(h, n, now); EQ(tr.cpu, true); EQ((int)(tr.cpuDiff + 0.5), 8); EQ(tr.gpu, true); EQ((int)(tr.gpuDiff + 0.5), 0); EQ(hist_hotter(tr), 1);
        for (int i = 0; i < n; i++) h[i].load = 90; tr = hist_trend(h, n, now); EQ(tr.cpu, false);   // heavy load only: not comparable, so no verdict
        for (int i = 0; i < n; i++) h[i].load = 50; EQ(hist_trend(h, 100, now).cpu, false);   // too little history
        static char tx[600]; OB o(tx, 600); hist_trend_text(o, hist_trend(h, n, now)); EQ(strstr(tx, "processor runs about 8 \xC2\xB0" "C hotter") != 0, true); EQ(strstr(tx, "graphics card temperature is steady") != 0, true);
    }
    {   // stability test: checked work, memory patterns, verdicts
        u64 xo = 0; EQ(stab_cpu_block(1, &xo), 1); EQ(xo == 0xdfedfc81efb98e92ull, true); EQ(stab_cpu_block(12345), 1);
        static u64 mem[4096]; for (int pat = 0; pat < 4; pat++) { stab_ram_fill(mem, 4096, pat, 77); EQ((int)stab_ram_verify(mem, 4096, pat, 77), 0); }
        stab_ram_fill(mem, 4096, 2, 77); mem[100] ^= 1; mem[4000] ^= 1ull << 63; EQ((int)stab_ram_verify(mem, 4096, 2, 77), 2);   // flipped bits are counted
        stab_ram_fill(mem, 4096, 0, 0); EQ((int)stab_ram_verify(mem, 4096, 1, 0), 4096);   // the wrong pattern differs everywhere
        StabState s; stab_reset(s); for (int i = 0; i < 700; i++) stab_sample(s, 1, 4500, 80); EQ(stab_verdict(s), SV_STABLE);
        stab_reset(s); for (int i = 0; i < 60; i++) stab_sample(s, 1, 4500, 80); EQ(stab_verdict(s), SV_SHORT);   // under two minutes: too short
        stab_reset(s); for (int i = 0; i < 700; i++) stab_sample(s, 1, i < 200 ? 4500 : 3500, 85); EQ(stab_verdict(s), SV_THROTTLED);   // the clock fell well below its best
        stab_reset(s); for (int i = 0; i < 700; i++) stab_sample(s, 1, i % 20 == 0 ? 4300 : 4500, 85); EQ(stab_verdict(s), SV_STABLE);   // a brief dip is not throttling
        stab_reset(s); for (int i = 0; i < 700; i++) stab_sample(s, 1, 4500, 80); stab_errors(s, 1, 0); EQ(stab_verdict(s), SV_UNSTABLE); EQ((int)s.firstErrAt, 700);   // one wrong answer is enough
        stab_reset(s); for (int i = 0; i < 30; i++) stab_sample(s, 1, 4500, 80); stab_errors(s, 0, 3); EQ(stab_verdict(s), SV_UNSTABLE);   // errors count even in a short run
        stab_reset(s); for (int i = 0; i < 700; i++) stab_sample(s, 1, 4500, 80); s.whea = 1; EQ(stab_verdict(s), SV_UNSTABLE);
        stab_reset(s); s.protStop = true; for (int i = 0; i < 700; i++) stab_sample(s, 1, 4500, 99); EQ(stab_verdict(s), SV_STOPPED);
        stab_reset(s); for (int i = 0; i < 20; i++) stab_sample(s, 1, 0, 70); EQ(stab_verdict(s), SV_SHORT); EQ(s.nMHz, 0);   // no clock readings: never called throttled
        static char tx[800]; OB o(tx, 800); stab_reset(s); for (int i = 0; i < 700; i++) stab_sample(s, 1, 4500, 80); stab_text(o, s);
        EQ(strstr(tx, "Stable. No errors in 11 min") != 0, true); EQ(strstr(tx, "more convincing") != 0, true);
        OB o2(tx, 800); stab_errors(s, 2, 1); stab_text(o2, s); EQ(strstr(tx, "Unstable") == tx, true); EQ(strstr(tx, "2 wrong calculations, 1 wrong memory read") != 0, true);
    }
    {   // benchmark runs, history lines, comparison and the shareable reports
        BenchRun a; memset(&a, 0, sizeof a); a.when = 1763000000; a.label = BL_BEFORE; strcpy(a.cpu, "Test|CPU\n 9000"); a.single = 100.0; a.multi = 800.0; a.mhz = 4200; a.tempC = 90; a.powerW = 120; a.threads = 16; a.flags = BF_POWER | BF_TEMP;
        BenchRun c = a; c.when += 3600; c.label = BL_AFTER; c.multi = 840.0; c.single = 101.0; c.tempC = 82; c.powerW = 100;
        char ln[300]; EQ(bench_line(a, ln, 300), 1); EQ(strncmp(ln, "NB1|1763000000|0|Test CPU  9000|1000|8000|4200|900|1200|16|6\n", 60), 0);
        BenchRun p; EQ(bench_parse(ln, p), 1); EQ(p.when, 1763000000); EQ(p.label, BL_BEFORE); EQ(strcmp(p.cpu, "Test CPU  9000"), 0); EQ((int)p.multi, 800); EQ((int)p.single, 100); EQ(p.threads, 16); EQ(p.flags, 6); EQ((int)p.tempC, 90);
        EQ(bench_parse("NB2|1|0|x|1|1|1|1|1|1|1", p), 0);   // another kernel's run is left out
        EQ(bench_parse("NB1|1|0|x|1|1|1", p), 0); EQ(bench_parse("NB1|1|7|x|10|10|1|1|1|1|0", p), 0); EQ(bench_parse("garbage", p), 0); EQ(bench_parse("NB1|1|0|x|0|10|1|1|1|1|0", p), 0);
        BenchDelta d = bench_compare(a, c); EQ((int)(d.multiPct * 10 + 0.5), 50); EQ((int)(d.tempDiff), -8); EQ(d.power, true); EQ((int)(d.powerPct), -16); EQ((int)(d.effPct + 0.5), 26);
        EQ(strcmp(bench_word(5), "faster"), 0); EQ(strcmp(bench_word(-5), "slower"), 0); EQ(strcmp(bench_word(1), "about the same"), 0);
        BenchRun h[4] = { a, c, a, a }; h[2].label = BL_OTHER; h[3].label = BL_OTHER; int ib = -1, ia = -1;
        EQ(bench_pick(h, 4, ib, ia), 1); EQ(ib, 0); EQ(ia, 1); EQ(bench_pick(h, 1, ib, ia), 0);
        h[0].label = BL_OTHER; EQ(bench_pick(h, 4, ib, ia), 1); EQ(ib, 2); EQ(ia, 3);   // no Before/After pair: the two newest
        int y, mo, dd, hh, mm; bench_date(1763000000, y, mo, dd, hh, mm); EQ(y, 2025); EQ(mo, 11); EQ(dd, 13); EQ(hh, 2); EQ(mm, 13);
        bench_date(0, y, mo, dd, hh, mm); EQ(y, 1970); EQ(mo, 1); EQ(dd, 1); bench_date(951782400, y, mo, dd, hh, mm); EQ(y, 2000); EQ(mo, 2); EQ(dd, 29);
        static char tx[4000]; OB tb(tx, 4000); bench_report_text(tb, a, c, "0.15.0"); EQ(tb.over, false);
        EQ(strstr(tx, "all threads +5.0% (faster)") != 0, true); EQ(strstr(tx, "peak temperature -8 \xC2\xB0" "C") != 0, true); EQ(strstr(tx, "work per watt +26%") != 0, true); EQ(strstr(tx, "0.15.0") != 0, true);
        static char hx[8000]; OB hb(hx, 8000); BenchRun e = c; strcpy(e.cpu, "<b>&\"x"); bench_report_html(hb, a, e, "0.15.0"); EQ(hb.over, false);
        EQ(strstr(hx, "&lt;b&gt;&amp;&quot;x") != 0, true); EQ(strstr(hx, "<script") == 0, true); EQ(strstr(hx, "+5.0%") != 0, true);
        u64 x = 1; double fa = 1, fb = .5; EQ((int)bench_batch(x, fa, fb), 40000); EQ(fa == fa && fa < 1e9 && fa > 0, true);   // the work stays finite
        u64 x2 = 1; double ga = 1, gb = .5; bench_batch(x2, ga, gb); EQ(x == x2, true); EQ(fa == ga, true);   // and is the same every time
    }
    EQ(lv_act_needs_pin(LA_RESTART), 1); EQ(lv_act_needs_pin(LA_LOCK), 1); EQ(lv_act_needs_pin(LA_ABORT), 0); EQ(lv_act_needs_pin(LA_PROFILE), 1);
    EQ(lv_act_needs_pin(LA_LAPMODE), 1); EQ(lv_act_needs_pin(LA_MEDIA), 0); EQ(lv_act_needs_pin(LA_OVERLAY), 0);
    EQ(rp_origin_ok("https://192.168.1.20:8770"), 1); EQ(rp_origin_ok("https://100.64.1.2"), 1); EQ(rp_origin_ok("http://192.168.1.20:8770"), 0);
    EQ(rp_origin_ok("https://evil.example"), 0); EQ(rp_origin_ok("https://8.8.8.8"), 0); EQ(rp_origin_ok("null"), 0); EQ(rp_origin_ok("https://192.168.1.20.evil.com"), 0);
    EQ(rp_fp_valid("0123456789abcdef0123456789abcdef01234567"), 1); EQ(rp_fp_valid("0123"), 0); EQ(rp_fp_valid("zz23456789abcdef0123456789abcdef01234567"), 0);
    EQ(dropn_has_bidi("a\xE2\x80\xAEtxt.exe"), 1); EQ(dropn_has_bidi("plain.txt"), 0);
    EQ(dropn_ok("x.lnk"), 0); EQ(dropn_ok("x.URL"), 0); EQ(dropn_ok("x.scf"), 0); EQ(dropn_ok("x.library-ms"), 0); EQ(dropn_ok("photo.jpg"), 1); EQ(dropn_ok("setup.exe"), 1);
    int a; u32 pid; u64 ct;
    EQ(proc_cmd_parse("do=kill&pid=42&ct=133700000000000000", a, pid, ct), 1); EQ(a, PA_KILL); EQ(pid, 42); EQ(ct, 133700000000000000ll);
    EQ(proc_cmd_parse("do=SUSPEND&pid=7&ct=1", a, pid, ct), 1); EQ(a, PA_SUSPEND);
    EQ(proc_cmd_parse("do=resume&pid=7&ct=1&p=1234", a, pid, ct), 1); EQ(a, PA_RESUME);
    EQ(proc_cmd_parse("do=kill&pid=0&ct=1", a, pid, ct), 0); EQ(proc_cmd_parse("do=kill&pid=5", a, pid, ct), 0);
    EQ(proc_cmd_parse("do=nuke&pid=5&ct=1", a, pid, ct), 0); EQ(proc_cmd_parse("do=kill&pid=-5&ct=1", a, pid, ct), 0);
    EQ(proc_cmd_parse("do=kill&pid=4294967296&ct=1", a, pid, ct), 0);
    EQ(proc_protected(L"MsMpEng.exe"), 1); EQ(proc_protected(L"winlogon.exe"), 1); EQ(proc_protected(L"lsass.exe"), 1); EQ(proc_protected(L"Explorer.EXE"), 1); EQ(proc_protected(L"opensourceoverclock.exe"), 1); EQ(proc_protected(L"chrome.exe"), 0);
    int t, v;
    EQ(vol_cmd_parse("t=master&v=55", t, v), 1); EQ(t, AV_MASTER); EQ(v, 55);
    EQ(vol_cmd_parse("t=Game&v=0", t, v), 1); EQ(t, AV_GAME); EQ(vol_cmd_parse("t=discord&v=100", t, v), 1); EQ(t, AV_DISCORD); EQ(v, 100);
    EQ(vol_cmd_parse("t=master&v=101", t, v), 0); EQ(vol_cmd_parse("t=master&v=-1", t, v), 0); EQ(vol_cmd_parse("t=mic&v=5", t, v), 0); EQ(vol_cmd_parse("t=master", t, v), 0);
    static char js[4096];
    { ProcList l; mem_zero(&l, sizeof l); l.ok = true; l.nCpu = 1; l.byCpu[0].pid = 9; l.byCpu[0].ct = 123; wcopy(l.byCpu[0].name, 40, L"a\"b.exe"); l.byCpu[0].cpu = 12.34f; l.byCpu[0].mem = 5000; l.byCpu[0].susp = true; l.byCpu[0].disk = 2048.7f;
      OB o(js, 4096); proc_json(o, l);
      EQ(strstr(js, "{\"ok\":true,\"cpu\":[{\"pid\":9,\"ct\":\"123\",\"name\":\"a\\\"b.exe\",\"cpu\":12.3,\"mem\":5000,\"susp\":true,\"disk\":2048}],\"mem\":[],\"all\":[]}") == js, 1); }
    { AudioState au; mem_zero(&au, sizeof au); au.ok = true; au.master = 0.62f; au.gameOk = true; wcopy(au.gameName, 40, L"g.exe"); au.game = 0.8f;
      OB o(js, 4096); audio_json(o, au); EQ(strcmp(js, "{\"ok\":true,\"master\":62,\"muted\":false,\"game\":{\"name\":\"g.exe\",\"v\":80},\"discord\":null,\"input\":null}"), 0); }
    { AudioState au; mem_zero(&au, sizeof au); OB o(js, 4096); audio_json(o, au); EQ(strcmp(js, "{\"ok\":false}"), 0); }
    { float ms[3] = {16.67f, 33.3f, 8.0f}; OB o(js, 4096); ft_json(o, 1, true, 77, 59.94f, ms, 3); EQ(strcmp(js, "{\"state\":1,\"ok\":true,\"seq\":77,\"fps\":59.9,\"ft\":[16.67,33.30,8.00]}"), 0); }
    { OB o(js, 4096); ft_json(o, 3, false, 0, 50, 0, 0); EQ(strcmp(js, "{\"state\":3,\"ok\":false,\"seq\":0,\"fps\":0.0,\"ft\":[]}"), 0); }
    // frame times from the ring, and which program's ring to show
    static FpsTable T; mem_zero(&T, sizeof T);
    for (int i = 0; i < 5; i++) fps_ring_add(T.p[0].rt, 1000 + i * 10);
    EQ((int)T.p[0].rt.cnt, 5);
    { float ms[8]; int n = fps_ring_ft(T.p[0].rt, ms, 8, 1000); EQ(n, 4); EQ((int)(ms[0] + 0.5f), 10); n = fps_ring_ft(T.p[0].rt, ms, 2, 1000); EQ(n, 2); }
    T.p[0].pid = 100; T.p[0].last = 1040; T.p[1].pid = 200; T.p[1].last = 1030; for (int i = 0; i < 3; i++) fps_ring_add(T.p[1].rt, 1000 + i);
    EQ(fps_pick(T, 200, 1045, 100), 1);          // foreground wins
    EQ(fps_pick(T, 999, 1045, 100), 0);          // else the latest presenter
    EQ(fps_pick(T, 100, 99999, 100), -1);        // everything stale
}
static void test_binning() {
    BinPlan p = bin_plan(8); EQ((int)p.slice, 20); EQ((int)p.total, 172);
    p = bin_plan(16); EQ((int)p.slice, 10); p = bin_plan(24); EQ((int)p.total, 180); p = bin_plan(64); EQ((int)p.slice, 6); p = bin_plan(0); EQ(p.cores, 1);
    // reduce: ramp samples are left out of the sustained clock but feed the V/F points
    { double t[8] = {0.5, 1, 2, 3.5, 4.5, 5.5, 6.5, 7.5}, m[8] = {3000, 4200, 5100, 5400, 5400, 5425, 5400, 5400}, v[8] = {1.0, 1.1, 1.25, 1.3, 1.3, 1.31, 1.3, 1.3};
      BinCore c; mem_zero(&c, sizeof c); bin_reduce(t, m, v, 0, 8, 3, c);
      EQ(c.valid, 1); EQ((int)c.sustMHz, 5400); EQ((int)c.peakMHz, 5425); EQ(iround(c.vid * 1000), 1300); EQ(c.nPts >= 3, 1);
      for (int i = 1; i < c.nPts; i++) EQ(c.pts[i].mhz >= c.pts[i - 1].mhz, 1); }
    { double t[3] = {0.5, 1, 4}, m[3] = {0, 0, 5000}, v[3] = {0, 0, 0}; BinCore c; mem_zero(&c, sizeof c); bin_reduce(t, m, v, 0, 3, 3, c); EQ(c.valid, 0); }   // too few readings
    { double t[4] = {4, 5, 6, 7}, m[4] = {5000, 5000, 5000, 5000}, v[4] = {0, 0, 0, 0}; BinCore c; mem_zero(&c, sizeof c); bin_reduce(t, m, v, 0, 4, 3, c); EQ(c.valid, 1); EQ(iround(c.vid * 1000), 0); EQ(c.nPts, 0); }
    // scoring by clock: best core Platinum, worst Bronze, ranks 1..4
    { BinCore c[4]; mem_zero(c, sizeof c); double mhz[4] = {5200, 5500, 5400, 5300};
      for (int i = 0; i < 4; i++) { c[i].valid = true; c[i].sustMHz = mhz[i]; }
      BinSummary s = bin_score(c, 4); EQ(s.basis, BASIS_CLOCK); EQ(c[1].tier, TIER_PLATINUM); EQ(c[1].rank, 1); EQ(c[0].tier, TIER_BRONZE); EQ(c[0].rank, 4); EQ(c[2].rank, 2); EQ(c[3].rank, 3);
      EQ(c[2].tier, TIER_GOLD); EQ(c[3].tier, TIER_SILVER); EQ((int)s.spreadMHz, 300); EQ(c[0].groupSize, 4);
      EQ(bin_weakest_tier(c, 4), TIER_BRONZE); EQ(bin_co_counts(TIER_PLATINUM), -20); EQ(bin_co_counts(TIER_BRONZE), -5); EQ(bin_intel_mv(TIER_BRONZE), -15); EQ(bin_intel_mv(TIER_PLATINUM), -60); }
    // identical clocks, voltage differs: voltage decides, lower is better
    { BinCore c[3]; mem_zero(c, sizeof c); double vid[3] = {1.30, 1.22, 1.26};
      for (int i = 0; i < 3; i++) { c[i].valid = true; c[i].sustMHz = 5400; c[i].vid = vid[i]; }
      BinSummary s = bin_score(c, 3); EQ(s.basis, BASIS_VID); EQ(c[1].tier, TIER_PLATINUM); EQ(c[0].tier, TIER_BRONZE); EQ(c[1].rank, 1); EQ(c[2].rank, 2); EQ(c[0].rank, 3); }
    // identical clocks and voltage: no ranking is invented
    { BinCore c[4]; mem_zero(c, sizeof c);
      for (int i = 0; i < 4; i++) { c[i].valid = true; c[i].sustMHz = 5000 + (i & 1) * 10; c[i].vid = 1.2; }
      BinSummary s = bin_score(c, 4); EQ(s.basis, BASIS_FLAT); for (int i = 0; i < 4; i++) EQ(c[i].tier, TIER_GOLD); }
    // hybrid: P-cores and E-cores are ranked among their own kind
    { BinCore c[4]; mem_zero(c, sizeof c); int cls[4] = {2, 2, 1, 1}; double mhz[4] = {5500, 5300, 4000, 3800};
      for (int i = 0; i < 4; i++) { c[i].valid = true; c[i].effClass = cls[i]; c[i].sustMHz = mhz[i]; }
      BinSummary s = bin_score(c, 4); EQ(s.groups, 2); EQ(c[0].tier, TIER_PLATINUM); EQ(c[1].tier, TIER_BRONZE); EQ(c[2].tier, TIER_PLATINUM); EQ(c[3].tier, TIER_BRONZE); EQ(c[3].rank, 2); EQ(c[3].groupSize, 2);
      EQ(bin_weakest_tier(c, 4), TIER_BRONZE); }
    // an unreadable core is left out; all unreadable means nothing to rank
    { BinCore c[3]; mem_zero(c, sizeof c); c[0].valid = true; c[0].sustMHz = 5000; c[2].valid = true; c[2].sustMHz = 5200;
      BinSummary s = bin_score(c, 3); EQ(s.anyValid, 1); EQ(c[1].rank, 0); EQ(c[2].rank, 1); EQ(c[0].rank, 2);
      mem_zero(c, sizeof c); s = bin_score(c, 3); EQ(s.anyValid, 0); EQ(s.basis, BASIS_NONE); EQ(bin_weakest_tier(c, 3), TIER_BRONZE); }
    EQW(bin_tier_name(TIER_PLATINUM), L"Platinum"); EQW(bin_tier_name(-1), L"Bronze"); EQW(bin_tier_name(9), L"Platinum");
}
static void guard_text(const GuardEvent& e, int bits, int core, wchar_t* out, int cap) { WB w(out, cap); guard_diagnose(w, e, bits, core); }
#define CHECK(x) EQ(!!(x), 1)

static int a_len(const char* s) { int n = 0; if (s) while (s[n]) n++; return n; }
static bool a_eq(const char* a, const char* b) { int i = 0; for (; a[i] || b[i]; i++) if (a[i] != b[i]) return false; return true; }
static bool a_has(const char* hay, const char* needle) {
    int hn = a_len(hay), nn = a_len(needle); if (!nn) return true;
    for (int i = 0; i + nn <= hn; i++) { bool ok = true; for (int k = 0; k < nn; k++) if (hay[i + k] != needle[k]) { ok = false; break; } if (ok) return true; }
    return false;
}
static void a_copy(char* d, int cap, const char* s) { int i = 0; for (; s[i] && i < cap - 1; i++) d[i] = s[i]; d[i] = 0; }

static void test_ext() {
    int k; long long ms;
    EQ(media_cmd_parse("do=toggle", k, ms), 1); EQ(k, MD_TOGGLE); EQ(media_cmd_parse("do=next", k, ms), 1); EQ(k, MD_NEXT);
    EQ(media_cmd_parse("do=seek&v=45000", k, ms), 1); EQ(k, MD_SEEK); EQ(ms == 45000, 1);
    EQ(media_cmd_parse("do=seek", k, ms), 0); EQ(media_cmd_parse("do=seek&v=-5", k, ms), 0); EQ(media_cmd_parse("do=seek&v=12x", k, ms), 0);
    EQ(media_cmd_parse("do=seek&v=12345678901", k, ms), 0); EQ(media_cmd_parse("do=format", k, ms), 0); EQ(media_cmd_parse("", k, ms), 0);
    EQ(dropn_ok("photo.jpg"), 1); EQ(dropn_ok("My Notes (v2).txt"), 1); EQ(dropn_ok("a"), 1);
    EQ(dropn_ok(""), 0); EQ(dropn_ok(".hidden"), 0); EQ(dropn_ok(".."), 0); EQ(dropn_ok("a/b"), 0); EQ(dropn_ok("a\\b"), 0); EQ(dropn_ok("..\\x"), 0);
    EQ(dropn_ok("c:x"), 0); EQ(dropn_ok("a.txt:stream"), 0); EQ(dropn_ok("a*b"), 0); EQ(dropn_ok("a?"), 0); EQ(dropn_ok("a\"b"), 0); EQ(dropn_ok("a|b"), 0);
    EQ(dropn_ok("name."), 0); EQ(dropn_ok("name "), 0); EQ(dropn_ok(" name"), 0); EQ(dropn_ok("bad\x01name"), 0); EQ(dropn_ok("bad\x7f"), 0);
    EQ(dropn_ok("CON"), 0); EQ(dropn_ok("con.txt"), 0); EQ(dropn_ok("Nul.tar.gz"), 0); EQ(dropn_ok("COM1"), 0); EQ(dropn_ok("lpt9.log"), 0);
    EQ(dropn_ok("COM0"), 1); EQ(dropn_ok("CONSOLE"), 1); EQ(dropn_ok("com10"), 1);
    { char longn[130]; for (int i = 0; i < 101; i++) longn[i] = 'a'; longn[101] = 0; EQ(dropn_ok(longn), 0); longn[100] = 0; EQ(dropn_ok(longn), 1); }
    EQ(dropn_is_part("x.part"), 1); EQ(dropn_is_part("x.PART"), 1); EQ(dropn_is_part("x.par"), 0); EQ(dropn_is_part("part"), 0);
    const char h[] = "POST /x HTTP/1.1\r\nHost: a\r\nContent-Length: 1234\r\n\r\nBODY";
    int at = rp_body_at(h, (int)sizeof h - 1); EQ(at, (int)sizeof h - 1 - 4); EQ(rp_content_length(h, at) == 1234, 1);
    EQ(rp_body_at("GET / HTTP/1.1\r\nHost: a\r\n", 25), -1);
    const char h2[] = "POST /x HTTP/1.1\r\ncontent-length:   77  \r\n\r\n"; EQ(rp_content_length(h2, rp_body_at(h2, (int)sizeof h2 - 1)) == 77, 1);
    const char h3[] = "POST /x HTTP/1.1\r\nContent-Length: 12a\r\n\r\n"; EQ(rp_content_length(h3, rp_body_at(h3, (int)sizeof h3 - 1)) == -1, 1);
    const char h4[] = "POST /x HTTP/1.1\r\nX-Content-Length: 5\r\n\r\n"; EQ(rp_content_length(h4, rp_body_at(h4, (int)sizeof h4 - 1)) == -1, 1);
    const char h5[] = "POST /x HTTP/1.1\r\nContent-Length: 130000000000\r\n\r\n"; EQ(rp_content_length(h5, rp_body_at(h5, (int)sizeof h5 - 1)) == -1, 1);   // over the 120 billion sanity cap
    const char h7[] = "POST /x HTTP/1.1\r\nContent-Length: 53687091200\r\n\r\n"; EQ(rp_content_length(h7, rp_body_at(h7, (int)sizeof h7 - 1)) == 53687091200LL, 1);   // 50 GB
    const char h8[] = "POST /x HTTP/1.1\r\nContent-Length: 53687091201\r\n\r\n"; EQ(rp_content_length(h8, rp_body_at(h8, (int)sizeof h8 - 1)) == 53687091201LL, 1);   // the caller enforces the cap
    const char h9[] = "POST /x HTTP/1.1\r\nContent-Length: 107374182400\r\n\r\n"; EQ(rp_content_length(h9, rp_body_at(h9, (int)sizeof h9 - 1)) == 107374182400LL, 1);   // exactly 100 GB
    const char h6[] = "POST /x HTTP/1.1\r\nHost: a\r\n\r\n"; EQ(rp_content_length(h6, rp_body_at(h6, (int)sizeof h6 - 1)) == -1, 1);
    EQ(rp_status_code("HTTP/1.1 200 OK\r\n", 17), 200); EQ(rp_status_code("HTTP/1.1 403 Forbidden", 22), 403); EQ(rp_status_code("HTTP/1.0 404", 12), 404);
    EQ(rp_status_code("HTTP/1.1 2x0", 12), -1); EQ(rp_status_code("GET / HTTP/1.1", 14), -1); EQ(rp_status_code("HTTP/1.1", 8), -1);
    { char m[64]; const char e1[] = "{\"error\":\"pin needed\"}"; EQ(rp_json_error(e1, (int)sizeof e1 - 1, m, 64), 1); EQ(strcmp(m, "pin needed"), 0);
      EQ(rp_json_error("{\"ok\":true}", 11, m, 64), 0); EQ(m[0], 0);
      EQ(rp_json_error(e1, (int)sizeof e1 - 1, m, 4), 1); EQ(strcmp(m, "pin"), 0); }   // cut to the room there is
    { u8 a[4]; EQ(rp_ipv4("192.168.1.20", a), 1); EQ(a[0], 192); EQ(a[3], 20); EQ(rp_ipv4("10.0.0.255", a), 1); EQ(a[3], 255);
      EQ(rp_ipv4("10.0.0", a), 0); EQ(rp_ipv4("10.0.0.256", a), 0); EQ(rp_ipv4("10.0.0.1x", a), 0); EQ(rp_ipv4("10.0.0.1.", a), 0); EQ(rp_ipv4("a.b.c.d", a), 0); EQ(rp_ipv4("", a), 0); EQ(rp_ipv4("1000.1.1.1", a), 0); }
    EQ(rp_port("8770"), 8770); EQ(rp_port("65535"), 65535); EQ(rp_port("65536"), 0); EQ(rp_port("0"), 0); EQ(rp_port(""), 0); EQ(rp_port("87a"), 0);
    { char b[64]; OB o(b, 64); rp_pct(o, "My File (1).iso"); EQ(strcmp(b, "My%20File%20%281%29.iso"), 0);
      char c[64]; OB o2(c, 64); rp_pct(o2, "caf\xC3\xA9"); EQ(strcmp(c, "caf%C3%A9"), 0); }
}
static void test_peer() {
    char line[PEER_LINE_CAP];
    PeerBeacon b; mem_zero(&b, sizeof b); b.port = 8770; b.trust = true; a_copy(b.name, 25, "Desk-Rig"); b.haveKey = true; a_copy(b.key, 48, "abcdefghijklmnopqrst234567");
    int n = peer_beacon_encode(b, line, PEER_LINE_CAP);
    CHECK(n > 0 && n < PEER_LINE_CAP);
    CHECK(!a_has(line, "abcdefgh"));   // the key is never put on the wire, whatever the caller holds
    PeerBeacon d; CHECK(peer_beacon_decode(line, d));
    CHECK(d.port == 8770 && d.trust == true && a_eq(d.name, "Desk-Rig") && !d.haveKey && !d.key[0]);
    // a beacon that carries a key anyway (an old version): the key is ignored
    PeerBeacon old; CHECK(peer_beacon_decode("NFT1 8770 1 rig abcdefghijklmnopqrst234567", old)); CHECK(!old.haveKey && !old.key[0]);
    // names are cut down to plain characters
    PeerBeacon nm2; CHECK(peer_beacon_decode("NFT1 8770 0 <b>x\"y", nm2)); CHECK(!a_has(nm2.name, "<") && !a_has(nm2.name, "\""));
    // not trusting: no key on the wire
    PeerBeacon b2; mem_zero(&b2, sizeof b2); b2.port = 8771; b2.trust = false; a_copy(b2.name, 25, "Laptop");
    char line2[PEER_LINE_CAP]; peer_beacon_encode(b2, line2, PEER_LINE_CAP);
    CHECK(!a_has(line2, "abcdefgh"));
    PeerBeacon d2; CHECK(peer_beacon_decode(line2, d2));
    CHECK(d2.port == 8771 && !d2.trust && !d2.haveKey && a_eq(d2.name, "Laptop"));

    // garbage, wrong tag, truncated, empty, huge port, no port: all rejected
    PeerBeacon x;
    CHECK(!peer_beacon_decode("", x));
    CHECK(!peer_beacon_decode("NFT1", x));
    CHECK(!peer_beacon_decode("NFT2 8770 0 name", x));
    CHECK(!peer_beacon_decode("NFT1 999999 0 name", x));
    CHECK(!peer_beacon_decode("NFT1 8770 2 name", x));
    CHECK(!peer_beacon_decode("NFT1 abc 0 name", x));
    CHECK(!peer_beacon_decode("NFT1 8770 0 ", x));
    CHECK(!peer_beacon_decode("NFT1 0 0 name", x));
    // name sanitizing: spaces collapse to one underscore, disallowed chars dropped, trailing filler trimmed
    char nm[PEER_NAME_CAP + 1];
    peer_name_sanitize(L"My   Gaming  PC!!", nm, sizeof nm); CHECK(a_eq(nm, "My_Gaming_PC"));
    peer_name_sanitize(L"  ***  ", nm, sizeof nm); CHECK(a_eq(nm, "pc"));
    peer_name_sanitize(L"", nm, sizeof nm); CHECK(a_eq(nm, "pc"));
    wchar_t longname[40]; for (int i = 0; i < 39; i++) longname[i] = L'a'; longname[39] = 0;
    peer_name_sanitize(longname, nm, sizeof nm); CHECK(a_len(nm) <= PEER_NAME_CAP);

    // a line far too long to be one of ours is still handled safely (decode only reads up to its own caps)
    char huge[400]; int hn = 0; huge[hn++] = 'N'; huge[hn++] = 'F'; huge[hn++] = 'T'; huge[hn++] = '1'; huge[hn++] = ' ';
    const char* portstr = "8770 1 "; for (int i = 0; portstr[i]; i++) huge[hn++] = portstr[i];
    for (int i = 0; i < 300; i++) huge[hn++] = 'q'; huge[hn] = 0;
    PeerBeacon w; CHECK(peer_beacon_decode(huge, w)); CHECK(a_len(w.name) <= PEER_NAME_CAP);
}
static void test_sio() {
    int f = 0;
    EQW(sio_nuvoton_chip(0xD4, 0x2B, &f), L"NCT6798D"); CHECK(1 && f == 7);
    CHECK(sio_nuvoton_chip(0xD3, 0x52, &f) && f == 6);
    CHECK(sio_nuvoton_chip(0xD4, 0x99, &f) == 0 && sio_nuvoton_chip(0x00, 0x00, &f) == 0);
    int t = 0; EQW(sio_ite_chip(0x8689, &t), L"IT8689E"); CHECK(1 && t == 6);
    CHECK(sio_ite_chip(0x8686, &t) && t == 7); CHECK(sio_ite_chip(0x1234, &t) == 0);
    CHECK(nct_temp(54, 0x80) == 54.5); CHECK(nct_temp(0, 0) < -999); CHECK(nct_temp(200, 0) < -999); CHECK(nct_temp(30, 0) == 30.0);
    CHECK(nct_fan_rpm(0x00, 0x15) == (int)(1.35e6 / 0x15 + 0.5)); CHECK(nct_fan_rpm(0xFF, 0x1F) == 0); CHECK(nct_fan_rpm(0, 0x10) == -1);
    CHECK(nct_fan_rpm(0x20, 0x00) == (int)(1.35e6 / (0x20 << 5) + 0.5));
    CHECK(nct_duty_pct(255) == 100 && nct_duty_pct(0) == 0 && nct_duty_pct(128) == 50);
    CHECK(nct_pwm_from_pct(100) == 255 && nct_pwm_from_pct(20) == 51 && nct_pwm_from_pct(150) == 255 && nct_pwm_from_pct(-5) == 0);
    CHECK(nct_newer_pwm_map(L"NCT6798D") && nct_newer_pwm_map(L"NCT6797D") && !nct_newer_pwm_map(L"NCT6796D") && !nct_newer_pwm_map(L"NCT6795D"));
    CHECK(nct_pwm_out_reg(5, true) == 0xA09 && nct_pwm_out_reg(5, false) == 0x017 && nct_pwm_cmd_reg(0) == 0x109 && nct_mode_reg(6) == 0xB02);
    CHECK(ite_temp(0x32) == 50.0 && ite_temp(0) < -999 && ite_temp(0x80) < -999);
    CHECK(ite_fan_rpm(0x00, 0x00) == -1 && ite_fan_rpm(0xFF, 0xFF) == 0 && ite_fan_rpm(0x00, 0x04) == (int)(1.35e6 / 2048 + 0.5));
    CHECK(SIO_MIN_PCT == 20);
}
static void test_smu() {
    SmuLimitSet a = smu_limit_set(0x17, 0x71), b = smu_limit_set(0x19, 0x21), c = smu_limit_set(0x19, 0x62), d = smu_limit_set(0x1A, 0x60);
    CHECK(a.ok && b.ok && !c.ok && !d.ok);
    CHECK(a.cmdPpt == 0x53 && a.cmdTdc == 0x54 && a.cmdEdc == 0x55);
    SmuLimitSet r = smu_limit_set(0x19, 0x61);
    CHECK(r.ok && r.cmdPpt == 0x56 && r.cmdTdc == 0x57 && r.cmdEdc == 0x58);
    CHECK(a.codename == 3 && b.codename == 11 && r.codename == 16 && smu_limit_set(0x19, 0x20).ok);
    CHECK(a.cmdScalarSet == 0x58 && a.cmdScalarGet == 0x6C && b.cmdScalarSet == 0x58 && r.cmdScalarSet == 0x5B);
    EQ(smu_scalar_norm(0x40800000u), 4); EQ(smu_scalar_norm(0x3F800000u), 1); EQ(smu_scalar_norm(400), 0); EQ(smu_scalar_norm(0x41200000u), 10);
    SmuLimitSet g = smu_limit_set(0x1A, 0x44);
    CHECK(g.ok && g.codename == 17 && g.cmdPpt == 0x56 && g.cmdTdc == 0x57 && g.cmdEdc == 0x58 && g.cmdScalarSet == 0x5B && g.cmdScalarGet == 0x6D);
    CHECK(r.cmdScalarSet == 0x5B && !smu_limit_set(0x1A, 0x60).ok);
    EQ(smu_co_arg(-15), 0xFFF1); EQ(smu_co_decode(0xFFF1), -15); EQ(smu_co_decode(0x0007), 7); EQ(smu_co_arg(30), 30);
    EQ(smu_limit_norm(200), 200); EQ(smu_limit_norm(200000), 200); EQ(smu_limit_norm(5), 0); EQ(smu_limit_norm(0), 0);
    CHECK(g.mp1CoAll == 0x36 && g.cmdCoGet == 0xD5 && g.cmdFusedPpt == 0xDC && g.cmdFusedTdc == 0xDB && !a.mp1CoAll && !b.mp1CoAll);
    CHECK(smu_limit_set(0x19, 0x61).mp1CoAll == 0x36);
    CHECK(smu_mw(142) == 142000u && smu_ma(95) == 95000u);
    int p = 999, t2 = 999, e = 10; smu_sanitize(b, &p, &t2, &e);
    CHECK(p == b.pptMax && e == b.edcMin && t2 == e);   // TDC is pulled down to EDC
    p = 1; t2 = 1; e = 150; smu_sanitize(b, &p, &t2, &e);
    CHECK(p == b.pptMin && t2 == b.tdcMin && e == 150);
    CHECK(smu_unsupported_reason(0x19)[0] != 0 && smu_unsupported_reason(0x1A)[0] != 0);
}
static void test_guard() {
    // machine-check error classes from the architectural MCA error code
    EQ(guard_mca_class(0xBE00000000800100ull), MC_CACHE); EQ(guard_mca_class(0x0114), MC_CACHE); EQ(guard_mca_class(0x0011), MC_TLB);
    EQ(guard_mca_class(0x0800), MC_BUS); EQ(guard_mca_class(0x0A0F), MC_BUS); EQ(guard_mca_class(0x0085), MC_MEMCTL); EQ(guard_mca_class(0x0005), MC_INTERNAL);
    EQ(guard_mca_class(0x0400), MC_INTERNAL); EQ(guard_mca_class(0x0002), MC_UCODE); EQ(guard_mca_class(0), MC_NONE); EQ(guard_mca_class(0x0003), MC_UNKNOWN);
    u64 v;
    EQ(guard_num64(L"0xBE00000000800100", v), 1); EQ((long long)(v >> 32), 0xBE000000); EQ(guard_num64(L"1234", v), 1); EQ((int)v, 1234);
    EQ(guard_num64(L"BE", v), 0); EQ(guard_num64(L"0x", v), 0); EQ(guard_num64(0, v), 0); EQ(guard_num64(L"0x1F", v), 1); EQ((int)v, 31);
    wchar_t b[320];
    GuardEvent e; mem_zero(&e, sizeof e); e.apic = -1;
    e.kind = GE_WHEA_FATAL; e.wheaId = 18; e.haveMci = true; e.mci = 0x0114; e.count = 1; guard_text(e, GB_CPU, 5, b, 320);
    EQW(b, L"WHEA Cache Hierarchy Error on Core 5 \x2014 Vcore likely too low for that core's clock");
    e.mci = 0x0800; guard_text(e, 0, 2, b, 320); EQ(wfind_ci(b, L"Bus/Interconnect Error on Core 2") != 0, 1); EQ(wfind_ci(b, L"SoC or interconnect") != 0, 1);
    e.mci = 0x0085; guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"Memory Controller Error") != 0, 1); EQ(wfind_ci(b, L" on Core") == 0, 1); EQ(wfind_ci(b, L"XMP") != 0, 1);
    e.haveMci = false; wcopy(e.bank, 40, L"Instruction Fetch Unit"); guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"Instruction Fetch Unit Error") != 0, 1); EQ(wfind_ci(b, L"Vcore likely too low, or a clock too high") != 0, 1);
    e.bank[0] = 0; guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"WHEA Fatal Hardware Error") != 0, 1);
    e.kind = GE_WHEA_CORR; e.count = 7; e.haveMci = true; e.mci = 0x0012; guard_text(e, GB_CPU, 3, b, 320); EQ(wfind_ci(b, L"TLB Error on Core 3 (corrected, 7 times)") != 0, 1);
    e.wheaId = 17; e.haveMci = false; guard_text(e, GB_GPU, -1, b, 320); EQ(wfind_ci(b, L"PCI Express Error") != 0, 1); EQ(wfind_ci(b, L"GPU offset or the PCIe link") != 0, 1); EQ(wfind_ci(b, L" on Core") == 0, 1);
    e.wheaId = 47; guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"Memory Error") != 0, 1);
    mem_zero(&e, sizeof e); e.kind = GE_TDR; wcopy(e.driver, 40, L"nvlddmkm"); guard_text(e, GB_GPU, -1, b, 320);
    EQW(b, L"GPU driver timeout (TDR), driver nvlddmkm \x2014 GPU core or memory offset likely too high"); guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"reset") != 0, 1);
    mem_zero(&e, sizeof e); e.kind = GE_BSOD; e.bugcheck = 0x101; guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"CLOCK_WATCHDOG_TIMEOUT (0x101)") != 0, 1); EQ(wfind_ci(b, L"Curve Optimizer") != 0, 1);
    e.bugcheck = 0x124; guard_text(e, 0, 4, b, 320); EQ(wfind_ci(b, L"on Core 4") != 0, 1); e.bugcheck = 0xD1; guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"driver or hardware fault") != 0, 1);
    e.bugcheck = 0x116; guard_text(e, GB_GPU, -1, b, 320); EQ(wfind_ci(b, L"offset is likely too high") != 0, 1);
    mem_zero(&e, sizeof e); e.kind = GE_KERNEL41; guard_text(e, GB_PL, -1, b, 320); EQ(wfind_ci(b, L"Event 41") != 0, 1); EQ(wfind_ci(b, L"power limits") != 0, 1);
    guard_text(e, 0, -1, b, 320); EQ(wfind_ci(b, L"held power button") != 0, 1);
    { WB w(b, 80); guard_bits_text(w, GB_GPU | GB_FAN); EQW(b, L"GPU offsets, fan curve"); WB x(b, 80); guard_bits_text(x, 0); EQW(b, L"none"); }
    // picking a finding and deciding whether the tweaks get the blame
    GuardEvent ev[3]; mem_zero(ev, sizeof ev);
    ev[0].kind = GE_KERNEL41; ev[0].count = 1; ev[0].sec = 5000; ev[1].kind = GE_WHEA_FATAL; ev[1].count = 1; ev[1].sec = 4990; ev[2].kind = GE_TDR; ev[2].count = 2; ev[2].sec = 4000;
    bool bl; EQ(guard_pick(ev, 3, GB_CPU, 4500, &bl), 1); EQ(bl, 1);                 // fatal WHEA wins over Event 41 and TDR
    EQ(guard_pick(ev, 3, 0, 4500, &bl), 1); EQ(bl, 0);                                // no tweaks active: reported, not blamed
    EQ(guard_pick(ev, 3, GB_CPU, 6000, &bl), 1); EQ(bl, 0);                           // it happened before the tweaks were applied
    ev[1].count = 0; EQ(guard_pick(ev, 3, GB_GPU, 3000, &bl), 2); EQ(bl, 1);          // then the TDR
    ev[2].count = 0; EQ(guard_pick(ev, 3, GB_GPU, 3000, &bl), 0); EQ(bl, 1);          // then Event 41
    ev[0].count = 0; EQ(guard_pick(ev, 3, GB_GPU, 3000, &bl), -1); EQ(bl, 0);
    mem_zero(ev, sizeof ev); ev[0].kind = GE_WHEA_CORR; ev[0].count = 2; ev[0].sec = 100;
    EQ(guard_pick(ev, 1, GB_CPU, 50, &bl), 0); EQ(bl, 0);                             // two corrected errors: a warning only
    ev[0].count = GUARD_CORR_LIMIT; EQ(guard_pick(ev, 1, GB_CPU, 50, &bl), 0); EQ(bl, 1);
    EQ(guard_pick(ev, 0, GB_CPU, 50, &bl), -1);
    // the 15-second preview countdown
    PreviewTimer t; mem_zero(&t, sizeof t); EQ(pv_step(t, 1.0), 0); pv_start(t); EQ(t.on, 1); EQ((int)t.left, 15);
    EQ(pv_step(t, 10.0), 0); EQ((int)t.left, 5); EQ(pv_step(t, 4.9), 0); EQ(pv_step(t, 0.2), 1); EQ(t.on, 0); EQ(pv_step(t, 1.0), 0);
}
#include "../src/inputparse.h"
#include "../src/avcenc.h"
#include "../src/scale.h"
static void test_live() {
    {   // the area-average downscale: 4x2 -> 2x1 averages each 2x2 block; a flat picture stays flat at any ratio; odd ratios cover every source pixel
        u32 src[8] = { 0xFF000000u | 10, 0xFF000000u | 30, 0xFF000000u | (200 << 16), 0xFF000000u | (100 << 16), 0xFF000000u | 50, 0xFF000000u | 70, 0xFF000000u | (0 << 16), 0xFF000000u | (100 << 16) }, dst[2] = {};
        EQ(box_scale(src, 4, 2, dst, 2, 2, 1), true); EQ(dst[0] & 255, 40u); EQ((dst[1] >> 16) & 255, 100u); EQ(dst[0] >> 24, 255u);
        static u32 flat[17 * 11], out[7 * 5]; for (int i = 0; i < 17 * 11; i++) flat[i] = 0xFF336699u;
        EQ(box_scale(flat, 17, 11, out, 7, 7, 5), true); bool same = true; for (int i = 0; i < 35; i++) if (out[i] != 0xFF336699u) same = false; CHECK(same);
        EQ(box_scale(flat, 0, 11, out, 7, 7, 5), false);
    }
    InEv e[IN_MAX];
    EQ(input_parse("m5000,2500_d0_u0", e, IN_MAX), 3); EQ(e[0].t, (int)IN_MOVE); EQ(e[0].a, 5000); EQ(e[0].b, 2500); EQ(e[1].t, (int)IN_DOWN); EQ(e[2].t, (int)IN_UP);
    EQ(input_parse("w-120_h240_t41_tFF1D_k13_v17_x17", e, IN_MAX), 7); EQ(e[0].a, -120); EQ(e[1].a, 240); EQ(e[2].a, 0x41); EQ(e[3].a, 0xFF1D); EQ(e[4].a, 13); EQ(e[5].t, (int)IN_KEYDOWN); EQ(e[6].t, (int)IN_KEYUP);
    EQ(input_parse("", e, IN_MAX), 0);
    EQ(input_parse("m10001,0", e, IN_MAX), -1); EQ(input_parse("m1", e, IN_MAX), -1); EQ(input_parse("m1,2,3", e, IN_MAX), -1); EQ(input_parse("d3", e, IN_MAX), -1); EQ(input_parse("w1201", e, IN_MAX), -1);
    EQ(input_parse("k0", e, IN_MAX), -1); EQ(input_parse("k255", e, IN_MAX), -1); EQ(input_parse("t", e, IN_MAX), -1); EQ(input_parse("t12345", e, IN_MAX), -1); EQ(input_parse("t0", e, IN_MAX), -1);
    EQ(input_parse("z1", e, IN_MAX), -1); EQ(input_parse("d0_", e, IN_MAX), -1); EQ(input_parse("d0__u0", e, IN_MAX), -1); EQ(input_parse("d0u0", e, IN_MAX), -1); EQ(input_parse("w-", e, IN_MAX), -1); EQ(input_parse("m-1,0", e, IN_MAX), -1);
    EQ(input_parse("d0_d0_d0", e, 2), -1);   /* more events than room */
    char many[400]; int at = 0; for (int i = 0; i < 49; i++) { if (i) many[at++] = '_'; many[at++] = 'd'; many[at++] = '0'; } many[at] = 0; EQ(input_parse(many, e, IN_MAX), -1);
    at = 0; for (int i = 0; i < IN_MAX; i++) { if (i) many[at++] = '_'; many[at++] = 'u'; many[at++] = '1'; } many[at] = 0; EQ(input_parse(many, e, IN_MAX), IN_MAX);
    {   /* OSOVR's H.264 encoder (avcenc.h; tests/screen/avc_check.sh checks every decoded pixel against ffmpeg) */
        static AvcEnc e; static u32 px[64 * 48]; static u8 out[1 << 18]; bool key = false;
        for (int i = 0; i < 64 * 48; i++) px[i] = 0xFF0000FFu | ((u32)(i % 64) * 3 << 8);   /* blue with a green ramp */
        EQ(avc_open(e, 64, 48, 60, 46, 60, 4000, 22, 2), true); EQ(e.slices, 2);
        EQ(avc_begin(e, px, 64, false), true); for (int s = 0; s < e.slices; s++) avc_slice(e, s);
        int n = avc_end(e, out, sizeof out, &key); CHECK(n > 20); EQ(key, true);
        EQ(out[4] & 31, 7); EQ(out[5], 66); EQ(out[7], 31);   /* SPS first: Baseline, level 3.1 for a small picture */
        int nals[8], nn = 0; for (int i = 0; i + 4 < n && nn < 8; i++) if (out[i] == 0 && out[i + 1] == 0 && out[i + 2] == 1) nals[nn++] = out[i + 3] & 31;
        EQ(nn, 4); EQ(nals[1], 8); EQ(nals[2], 5); EQ(nals[3], 5);   /* SPS, PPS, one IDR slice each */
        EQ(e.rY[0], 128); EQ(e.rU[100], 128);   /* a key frame is flat grey */
        EQ(avc_begin(e, px, 64, false), false); for (int s = 0; s < e.slices; s++) avc_slice(e, s);
        n = avc_end(e, out, sizeof out, &key); CHECK(n > 0); EQ(key, false); EQ(out[4] & 31, 1);
        int worst = 0; for (int y = 0; y < 46; y++) for (int x = 0; x < 60; x++) { int d = (int)e.rY[y * 64 + x] - (int)e.Y[y * 64 + x]; if (d < 0) d = -d; if (d > worst) worst = d; }
        CHECK(worst < 12);   /* the frame after the key frame fills in the whole picture */
        int y0 = e.Y[0]; EQ(y0, (66 * 0 + 129 * 0 + 25 * 255 + 128) / 256 + 16);
        for (int r = 0; r < 40; r++) { avc_begin(e, px, 64, false); for (int s = 0; s < e.slices; s++) avc_slice(e, s); n = avc_end(e, out, sizeof out, &key); if (!n) break; }
        EQ(n, 0);   /* a still picture: sharpened, then nothing more is sent */
        px[20 * 64 + 30] = 0xFFFF0000u;   /* one changed pixel: one macroblock coded, the rest skipped */
        avc_begin(e, px, 64, false); for (int s = 0; s < e.slices; s++) avc_slice(e, s); n = avc_end(e, out, sizeof out, &key);
        CHECK(n > 0 && n < 200); EQ(e.coded[0] + e.coded[1], 1);
        EQ(avc_begin(e, px, 64, true), true);   /* a key frame on request */
        for (int s = 0; s < e.slices; s++) avc_slice(e, s); n = avc_end(e, out, sizeof out, &key); EQ(key, true);
        avc_close(e); EQ(e.Y == 0, true);
        EQ(avc_open(e, 64, 40, 60, 40, 60, 4000, 22, 1), false);   /* not a multiple of 16 */
    }
}
static void test_msiec() {
    MsiEc e; mem_zero(&e, sizeof e); e.ok = true; e.got = 0xA0;
    const char* fw = "158LEMS1.108"; for (int i = 0; i < 12; i++) e.r[0xA0 + i] = (u8)fw[i];
    const char* dt = "07112023 12:00:00"; for (int i = 0; i < 16; i++) e.r[0xAC + i] = (u8)dt[i];
    wchar_t t[40];
    EQ(msiec_fw_version(e, t, 40), true); EQW(t, L"158LEMS1.108");
    EQ(msiec_fw_date(e, t, 40), true); EQW(t, L"07112023 12:00:0");
    EQ(msiec_cooler_boost(e), false); e.r[0x98] = 0x80; EQ(msiec_cooler_boost(e), true); e.r[0x98] = 0x7F; EQ(msiec_cooler_boost(e), false);
    e.r[0xA0] = 0x01; EQ(msiec_fw_version(e, t, 40), false);   // not text
    mem_zero(&e, sizeof e); EQ(msiec_fw_version(e, t, 40), false);   // empty
    e.got = 0x40; for (int i = 0x60; i < 0xA0; i++) e.have[i] = true; e.r[0x60] = 0xAB; wchar_t d[700]; msiec_hexdump(e, d, 700);
    EQ(d[0], (wchar_t)'6'); EQ(wfind_ci(d, L"60: AB 00") != 0, true); EQ(wfind_ci(d, L"A0: --") != 0, true);
    { MsiEc k; mem_zero(&k, sizeof k); const char* f2 = "1585EMS2.115"; for (int i = 0; i < 12; i++) k.r[0xA0 + i] = (u8)f2[i];
      EQ(msiec_write_known(k), false); k.have[0xD2] = true; k.have[0x98] = true; EQ(msiec_write_known(k), true);
      k.r[0xA0 + 11] = '6'; EQ(msiec_write_known(k), false);   // another firmware: no writes
      k.r[0xD2] = 0xC2; EQ(msiec_shift_index(k), 0); k.r[0xD2] = 0xC1; EQ(msiec_shift_index(k), 1); k.r[0xD2] = 0xC4; EQ(msiec_shift_index(k), 2); k.r[0xD2] = 0xC0; EQ(msiec_shift_index(k), -1); }
    { MsiEc c; mem_zero(&c, sizeof c); u8 l[40]; EQ(msiec_curve_wanted(l, 40), 30u); EQ(l[0], 0x6A); EQ(l[1], 0x72); EQ(l[2], 0x82); EQ(l[3], 0x8A); EQ(l[28], 0x71); EQ(l[29], 0x89);
      EQ(msiec_curve_ok(c, false), false);
      for (int i = 0; i < 7; i++) { c.r[0x6A+i] = (u8)(55 + i * 6); c.r[0x72+i] = (u8)(i * 15); c.have[0x6A+i] = c.have[0x72+i] = true; }
      EQ(msiec_curve_ok(c, false), true); EQ(msiec_curve_ok(c, true), false);
      c.r[0x6C] = 40; EQ(msiec_curve_ok(c, false), false);   /* temperatures must not fall */ }
    wchar_t r[1600]; msiec_report(e, L"Katana", r, 1600); EQ(wfind_ci(r, L"Katana") != 0, true); EQ(wfind_ci(r, L"17 registers") != 0, true);
    { u8 l[24]; EQ(msiec_wanted(l, 24), 17u); EQ(l[0], 0xA0); EQ(l[11], 0xAB); EQ(l[12], 0x98); EQ(l[16], 0xD4); }
    // fan curve rules: the stock curve of the Katana 15 B12VGK is safe, and the guard refuses unsafe edits
    {
        MsiEc c; mem_zero(&c, sizeof c);
        const u8 ct[7] = {55, 64, 73, 76, 82, 88, 100}, cs[7] = {0, 43, 48, 54, 60, 75, 85}, gt[7] = {55, 61, 67, 73, 79, 83, 99};
        for (int i = 0; i < 7; i++) { c.r[0x6A + i] = ct[i]; c.r[0x72 + i] = cs[i]; c.r[0x82 + i] = gt[i]; c.r[0x8A + i] = cs[i]; c.have[0x6A + i] = c.have[0x72 + i] = c.have[0x82 + i] = c.have[0x8A + i] = true; }
        MsiEc n = c;
        CHECK(msiec_curve_safe(c, n));
        n.r[0x72 + 1] = 30; CHECK(msiec_curve_safe(c, n));           // quieter, above the floor for 64 C (25)
        n.r[0x72 + 1] = 20; CHECK(!msiec_curve_safe(c, n));          // below the floor
        n = c; n.r[0x72 + 2] = 40; CHECK(!msiec_curve_safe(c, n));   // falls below the point before (43)
        n = c; n.r[0x72] = 10; CHECK(!msiec_curve_safe(c, n));       // first point locked
        n = c; n.r[0x72 + 6] = 50; CHECK(!msiec_curve_safe(c, n));   // last point locked
        n = c; n.r[0x72 + 5] = 101; CHECK(!msiec_curve_safe(c, n));
        n = c; n.r[0x6A + 3] = 70; CHECK(!msiec_curve_safe(c, n));   // temperatures locked
        n = c; n.r[0x8A + 4] = 80; n.r[0x8A + 5] = 80; CHECK(msiec_curve_safe(c, n));
        n = c; n.r[0x8A + 4] = 100; n.r[0x8A + 5] = 100; CHECK(!msiec_curve_safe(c, n));   // would end above the locked last point (85)
        CHECK(msiec_floor(55) == 0 && msiec_floor(64) == 25 && msiec_floor(88) == 60 && msiec_floor(100) == 75);
        for (int i = 0; i < 7; i++) { CHECK(cs[i] >= msiec_floor(ct[i])); CHECK(cs[i] >= msiec_floor(gt[i])); }
        MsiEc f; mem_zero(&f, sizeof f); f.r[0xD4] = 0x8D; CHECK(msiec_fan_index(f) == 1); f.r[0xD4] = 0x0D; CHECK(msiec_fan_index(f) == 0); f.r[0xD4] = 0x00; CHECK(msiec_fan_index(f) == -1);
    }
}
static void test_laptop() {
    EQ(lap_vendor(L"Dell Inc.", L"Dell Inc."), LAPV_DELL); EQ(lap_vendor(L"Alienware", L""), LAPV_DELL); EQ(lap_vendor(L"ASUSTeK COMPUTER INC.", L"ASUSTeK COMPUTER INC."), LAPV_ASUS);
    EQ(lap_vendor(L"LENOVO", L"LENOVO"), LAPV_LENOVO); EQ(lap_vendor(L"Micro-Star International Co., Ltd.", L""), LAPV_MSI); EQ(lap_vendor(L"", L"MSI"), LAPV_MSI);
    EQ(lap_vendor(L"HP", L"HP"), LAPV_HP); EQ(lap_vendor(L"Hewlett-Packard", L""), LAPV_HP); EQ(lap_vendor(L"Gigabyte Technology", L"B650"), LAPV_NONE); EQ(lap_vendor(0, 0), LAPV_NONE);
    EQ(lap_chassis_is_laptop(10), 1); EQ(lap_chassis_is_laptop(9), 1); EQ(lap_chassis_is_laptop(31), 1); EQ(lap_chassis_is_laptop(3), 0); EQ(lap_chassis_is_laptop(7), 0); EQ(lap_chassis_is_laptop(0), 0); EQ(lap_chassis_is_laptop(13), 0);
    LapMode m[LAP_MODES]; int n;
    { unsigned char prof[4] = {0xA3, 0xA0, 0xA4, 0xA2}; n = lap_dell_modes(prof, 4, true, m);
      EQ(n, 5); EQW(m[0].name, L"Quiet"); EQW(m[4].name, L"G-Mode"); EQ(m[4].native, 0xAB);
      EQ(lap_find_flag(m, n, true), 4); EQ(lap_find_flag(m, n, false), 0); EQ(lap_find_native(m, n, 0xA4), 2); EQ(lap_find_native(m, n, 0x55), -1);
      n = lap_dell_modes(prof, 4, false, m); EQ(n, 4); EQ(lap_find_flag(m, n, true), 2); EQW(m[lap_find_flag(m, n, true)].name, L"Performance"); }
    { unsigned char prof[3] = {0x97, 0xA0, 0x98}; n = lap_dell_modes(prof, 3, false, m);   // two "Balanced" ids collapse into one, no quiet mode: balanced stands in, no top mode
      EQ(n, 2); EQ(lap_find_flag(m, n, true), -1); EQ(lap_find_flag(m, n, false), 0); }
    { unsigned char prof[2] = {0xA5, 0xA4}; n = lap_dell_modes(prof, 2, false, m); EQ(lap_find_flag(m, n, false), 0); EQW(m[0].name, L"Low power"); }
    { unsigned char prof[1] = {0xAB}; n = lap_dell_modes(prof, 1, true, m); EQ(n, 1); EQ(m[0].native, 0xAB); }   // a firmware list that holds G-Mode doesn't add it twice
    n = lap_asus_modes(m); EQ(n, 3); EQ(m[lap_find_flag(m, n, true)].native, 1); EQW(m[lap_find_flag(m, n, true)].name, L"Turbo"); EQ(m[lap_find_flag(m, n, false)].native, 2); EQW(m[lap_find_flag(m, n, false)].name, L"Silent");
    n = lap_lenovo_modes(m); EQ(n, 3); EQ(m[lap_find_flag(m, n, true)].native, 3); EQ(m[lap_find_flag(m, n, false)].native, 1);
    EQ(lap_game_exe_ok(L"eldenring.exe"), 1); EQ(lap_game_exe_ok(L"Chrome.EXE"), 0); EQ(lap_game_exe_ok(L"vlc.exe"), 0); EQ(lap_game_exe_ok(L"explorer.exe"), 0); EQ(lap_game_exe_ok(L"opensourceoverclock.exe"), 0); EQ(lap_game_exe_ok(L""), 0); EQ(lap_game_exe_ok(0), 0);
    // Auto mode: a second of game turns it on once; leaving for a second and a half turns it off once; a flicker doesn't
    LapAuto a = {false, 0, 0};
    EQ(lap_auto_step(a, true, 1000), LAA_NONE); EQ(lap_auto_step(a, true, 1900), LAA_NONE); EQ(lap_auto_step(a, true, 2000), LAA_ENGAGE); EQ(lap_auto_step(a, true, 9000), LAA_NONE);
    EQ(lap_auto_step(a, false, 10000), LAA_NONE); EQ(lap_auto_step(a, true, 10500), LAA_NONE);        // back within the hold-off: stays on
    EQ(lap_auto_step(a, false, 11000), LAA_NONE); EQ(lap_auto_step(a, false, 12400), LAA_NONE); EQ(lap_auto_step(a, false, 12500), LAA_RELEASE); EQ(lap_auto_step(a, false, 20000), LAA_NONE);
    EQ(a.engaged, 0);
    LapAuto b = {false, 0, 0}; EQ(lap_auto_step(b, true, 100), LAA_NONE); EQ(lap_auto_step(b, false, 600), LAA_NONE); EQ(lap_auto_step(b, true, 700), LAA_NONE); EQ(lap_auto_step(b, true, 1500), LAA_NONE); EQ(lap_auto_step(b, true, 1700), LAA_ENGAGE);   // a half-second blip never started the clock
    EQ(lap_cap_clamp(80), 80); EQ(lap_cap_clamp(10), LAP_CAP_MIN); EQ(lap_cap_clamp(150), 100);
    int v = -1;
    EQ(lap_asus_status(0x10050, &v), 1); EQ(v, 0x50); EQ(lap_asus_status(0x00050, &v), 0); EQ(lap_asus_status(0xFFFFFFFEu, &v), 0); EQ(lap_asus_status(0x10002, &v), 1); EQ(v, 2);
    EQ(lap_lenovo_setting(L"ConservationMode,Enable", L"ConservationMode"), 1); EQ(lap_lenovo_setting(L"conservationmode,Disable;", L"ConservationMode"), 0);
    EQ(lap_lenovo_setting(L"ConservationMode,Maybe", L"ConservationMode"), -1); EQ(lap_lenovo_setting(L"RapidCharge,Enable", L"ConservationMode"), -1); EQ(lap_lenovo_setting(L"ConservationModeX,Enable", L"ConservationMode"), -1); EQ(lap_lenovo_setting(0, L"x"), -1);
    int kind, val;
    EQ(lv_act_parse("do=lapmode&v=3", kind, val), 1); EQ(kind, LA_LAPMODE); EQ(val, 3); EQ(lv_act_parse("do=lapmode&v=8", kind, val), 0); EQ(lv_act_parse("do=lapmode", kind, val), 0);
    EQ(lv_act_parse("do=lapauto&v=1", kind, val), 1); EQ(kind, LA_LAPAUTO); EQ(lv_act_parse("do=lapdesk&v=0", kind, val), 1); EQ(kind, LA_LAPDESK); EQ(lv_act_parse("do=lapdesk&v=2", kind, val), 0);
    EQ(lv_act_is_power(LA_LAPMODE), 0);
    static LiveSnap s; mem_zero(&s, sizeof s); static char js[16384];
    { OB o(js, 16384); lv_json(o, s, 0); EQ(strstr(js, ",\"lap\":null}") != 0, 1); }
    s.lapOk = true; s.lapVendor = LAPV_DELL; s.lapModeN = 2; wcopy(s.lapMode[0].name, 24, L"Quiet"); s.lapMode[0].quiet = true; wcopy(s.lapMode[1].name, 24, L"G-Mode"); s.lapMode[1].top = true;
    s.lapCur = 1; s.lapAuto = true;
    { OB o(js, 16384); lv_json(o, s, 0);
      EQ(strstr(js, ",\"lap\":{\"vendor\":\"Dell\",\"modes\":[{\"name\":\"Quiet\",\"top\":false,\"quiet\":true},{\"name\":\"G-Mode\",\"top\":true,\"quiet\":false}],\"cur\":1,\"auto\":true,\"engaged\":false,\"charge\":null}") != 0, 1); }
    s.lapChargeOk = true; s.lapCharge = 80; s.lapVendor = LAPV_ASUS;
    { OB o(js, 16384); lv_json(o, s, 0); EQ(strstr(js, "\"charge\":{\"fixed\":false,\"limit\":80,\"cap\":80}}") != 0, 1); EQ(strstr(js, "\"vendor\":\"ASUS\"") != 0, 1); }
}

// The on-screen controller's layout (padlayout.h): defaults fit, the text line round-trips, bad lines fall back, drawing works.
static bool pad_fits(const PadStyle& st, double W, double H, double* minTop) {
    double u = pad_scale(W, H), L[PK_N], T[PK_N], Wd[PK_N], Hd[PK_N]; *minTop = 1e9;
    for (int k = 0; k < PK_N; k++) { pad_place(st, k, W, H, u, L[k], T[k], Wd[k], Hd[k]); if (T[k] < *minTop) *minTop = T[k];
        if (L[k] < 0 || T[k] < 0 || L[k] + Wd[k] > W + 0.01 || T[k] + Hd[k] > H + 0.01) return false; }
    for (int a = 0; a < PK_N; a++) for (int b = a + 1; b < PK_N; b++) {
        bool dp = pad_shape(a) == PSH_DPAD && pad_shape(b) == PSH_DPAD; double m = dp ? 2 : 4;
        if (L[a] < L[b] + Wd[b] + m && L[b] < L[a] + Wd[a] + m && T[a] < T[b] + Hd[b] + m && T[b] < T[a] + Hd[a] + m) {
            // round controls: boxes may touch at the corners; check the real distance
            bool ra = pad_is_round(st, a), rb2 = pad_is_round(st, b);
            if (ra && rb2) { double dx = L[a] + Wd[a] / 2 - L[b] - Wd[b] / 2, dy = T[a] + Hd[a] / 2 - T[b] - Hd[b] / 2; if (pad_sqrt(dx * dx + dy * dy) >= Wd[a] / 2 + Wd[b] / 2 + m) continue; }
            return false; }
    }
    return true;
}
static void test_padmap() {
    PadMap d; pad_map_defaults(d); CHECK(pad_map_is_default(d));
    { char l[200]; OB o(l, 200); pad_map_encode(d, o); CHECK(a_eq(l, "m1|-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1|0,0,0,0,0,8")); }
    {   PadMap m = d; m.t[PMS_A] = PMT_XBOX + PMS_B; m.t[PMS_B] = PMT_KEY + 32; m.t[PMS_LT] = PMT_MOUSE; m.t[PMS_XBOX] = PMT_NONE; m.swap = 1; m.invR = 1; m.ls = PML_WASD; m.rs = PMR_MOUSE; m.mouse = 15;
        char l[200]; OB o(l, 200); pad_map_encode(m, o); CHECK(o.n < 120);
        PadMap b; CHECK(pad_map_decode(l, b)); for (int i = 0; i < PMS_N; i++) EQ(b.t[i], m.t[i]);
        EQ(b.swap, 1); EQ(b.invL, 0); EQ(b.invR, 1); EQ(b.ls, PML_WASD); EQ(b.rs, PMR_MOUSE); EQ(b.mouse, 15); CHECK(!pad_map_is_default(b)); }
    {   PadMap b; CHECK(!pad_map_decode("", b)); CHECK(!pad_map_decode("m2|1", b)); CHECK(!pad_map_decode(0, b)); CHECK(pad_map_is_default(b));
        CHECK(pad_map_decode("m1|1,999,-5,50,600,401,99|1,1,1,7,9,99", b));   // A mapped to itself, bad targets and options fall back
        EQ(b.t[0], PMT_SAME); EQ(b.t[1], PMT_SAME); EQ(b.t[2], PMT_SAME); EQ(b.t[3], PMT_SAME); EQ(b.t[4], PMT_SAME); EQ(b.t[5], PMT_MOUSE + 1); EQ(b.t[6], PMT_SAME);
        EQ(b.ls, 0); EQ(b.rs, 0); EQ(b.mouse, 20); EQ(b.swap, 1); }
    {   PadMap n; pad_map_preset(n, 1); EQ(n.t[PMS_A], PMT_XBOX + PMS_B); EQ(n.t[PMS_B], PMT_XBOX + PMS_A); EQ(n.t[PMS_X], PMT_XBOX + PMS_Y); EQ(n.t[PMS_Y], PMT_XBOX + PMS_X); pad_map_preset(n, 0); CHECK(pad_map_is_default(n)); }
    CHECK(pad_map_target_ok(PMT_KEY + 32)); CHECK(!pad_map_target_ok(PMT_KEY)); CHECK(!pad_map_target_ok(PMT_MOUSE + 3)); CHECK(!pad_map_target_ok(PMT_XBOX + PMS_N));
}
static void test_streamx() {
    u8 m[6];
    CHECK(wol_parse_mac("AA:BB:CC:DD:EE:0F", m)); EQ(m[0], 0xAA); EQ(m[5], 0x0F);
    CHECK(wol_parse_mac("aa-bb-cc-dd-ee-0f", m)); CHECK(wol_parse_mac("aabbccddee0f", m)); EQ(m[5], 0x0F);
    CHECK(!wol_parse_mac("AA:BB:CC:DD:EE", m)); CHECK(!wol_parse_mac("AA:BB:CC:DD:EE:FF:00", m)); CHECK(!wol_parse_mac("GG:BB:CC:DD:EE:FF", m));
    CHECK(!wol_parse_mac("00:00:00:00:00:00", m)); CHECK(!wol_parse_mac("FF:FF:FF:FF:FF:FF", m)); CHECK(!wol_parse_mac("01:00:5E:00:00:01", m));   // nobody, everybody, multicast
    CHECK(!wol_parse_mac("AA::BB:CC:DD:EE:FF", m)); CHECK(!wol_parse_mac(":AABBCCDDEEFF", m)); CHECK(!wol_parse_mac(0, m)); CHECK(!wol_parse_mac("A:BB:CC:DD:EE:FF", m));
    { char t[18]; u8 a[6] = {0x0A, 0x1B, 0x2C, 0x3D, 0x4E, 0x5F}; wol_mac_text(a, t); CHECK(a_eq(t, "0A:1B:2C:3D:4E:5F")); u8 b[6]; CHECK(wol_parse_mac(t, b)); CHECK(!mem_cmp_ne(a, b, 6));
      u8 pk[102]; wol_packet(a, pk); for (int i = 0; i < 6; i++) EQ(pk[i], 0xFF); for (int r = 0; r < 16; r++) CHECK(!mem_cmp_ne(pk + 6 + r * 6, a, 6)); }
    { u8 ip[4] = {192, 168, 1, 23}, b[4]; wol_bcast(ip, 24, b); EQ(b[0], 192); EQ(b[3], 255); wol_bcast(ip, 20, b); EQ(b[2], 15); EQ(b[3], 255); wol_bcast(ip, 0, b); EQ(b[0], 255); EQ(b[3], 255);
      u8 ip2[4] = {10, 5, 6, 7}; wol_bcast(ip2, 8, b); EQ(b[0], 10); EQ(b[1], 255); EQ(b[3], 255); }
    // resolution matching: a 1080p 144 Hz laptop panel with a few modes, a 20:9 phone
    {   DispMode md[] = { {1920, 1080, 144}, {1920, 1080, 60}, {1680, 1050, 144}, {1280, 720, 144}, {2560, 1080, 144}, {2400, 1080, 144}, {2400, 1080, 60}, {3840, 2160, 144}, {1080, 1920, 144}, {800, 600, 144} };
        int n = (int)(sizeof md / sizeof md[0]);
        int k = disp_pick(md, n, 1920, 1080, 144, 2400, 1080); CHECK(k == -1);   // 2400 x 1080 has more pixels than now: not allowed
        k = disp_pick(md, n, 2560, 1440, 144, 1080, 2400); EQ(k, 5);                // phone upright is the same shape; 2400 x 1080 at 144 Hz
        k = disp_pick(md, n, 2560, 1440, 60, 2400, 1080); EQ(k, 6);                 // the same refresh rate as now
        k = disp_pick(md, n, 2560, 1440, 144, 1920, 1080); CHECK(k == -1);          // a 16:9 phone: 2560 x 1440 already fits, nothing to gain
        k = disp_pick(md, n, 1920, 1080, 144, 2532, 1170); CHECK(k == -1);          // 19.5:9 with nothing within 3% that has no more pixels
        DispMode only[] = { {1920, 1080, 144}, {1280, 720, 144} }; EQ(disp_pick(only, 2, 1920, 1080, 144, 2400, 1080), -1);
        EQ(disp_pick(md, n, 0, 0, 0, 2400, 1080), -1); EQ(disp_pick(md, n, 1920, 1080, 60, 0, 0), -1); }
    // TCP_INFO_v0: round trip at 20, bytes out at 48, resent at 68
    {   u8 a[88]; mem_zero(a, 88); u32 rtt = 12345, re = 500; u64 out = 1000000; memcpy(a + 20, &rtt, 4); memcpy(a + 48, &out, 8); memcpy(a + 68, &re, 4);
        TcpHealth h0 = tcp_info_read(a, 88); CHECK(h0.ok); EQ(h0.rttUs, 12345u); EQ((int)h0.bytesOut, 1000000); EQ(h0.bytesRetrans, 500u);
        out = 2000000; re = 10500; memcpy(a + 48, &out, 8); memcpy(a + 68, &re, 4); TcpHealth h1 = tcp_info_read(a, 88);
        EQ(tcp_loss_pm(h0, h1), 10); EQ(tcp_loss_pm(h1, h0), 0); EQ(tcp_loss_pm(h0, h0), 0); CHECK(!tcp_info_read(a, 40).ok); }
}
static void test_pad() {
    PadStyle d; pad_defaults(d);
    { PadStyle c = d; pad_clamp(c); for (int k = 0; k < PK_N; k++) { EQ(c.it[k].x, d.it[k].x); EQ(c.it[k].y, d.it[k].y); } }   // the defaults are already in range
    double top;
    CHECK(pad_fits(d, 844, 390, &top)); CHECK(top >= 21.5 && top <= 22.5);   // the Xbox button is highest, 22 px from the top; View and Menu 28 px, the triggers and bumpers 59 px
    EQ(PK_N, 19); EQ(pad_shape(PK_L3), PSH_FACE); EQ(pad_shape(PK_GD), PSH_GUIDE);
    CHECK(pad_fits(d, 667, 375, &top)); CHECK(pad_fits(d, 932, 430, &top)); CHECK(pad_fits(d, 740, 360, &top)); CHECK(pad_fits(d, 1180, 820, &top));
    // the line round-trips, every field
    { PadStyle a = d; a.opacity = 63; a.fillA = 5; a.lineA = 77; a.size = 120; a.border = 4; a.round = 90; a.knob = 30; a.dead = 15; a.labels = 0; a.vibrate = 0; a.dbl = 0;
      a.cFill = 0x123456; a.cLine = 0xABCDEF; a.cText = 0x00FF00; a.cPress = 0xFF0000;
      a.it[PK_A].x = 600; a.it[PK_A].y = 200; a.it[PK_A].size = 150; a.it[PK_A].alpha = 40; a.it[PK_A].color = 0x010203; a.it[PK_GD].hidden = 1; a.it[PK_LT].color = PAD_AUTO;
      pad_clamp(a);
      char line[1200]; OB o(line, sizeof line); pad_encode(a, o); CHECK(!o.over); CHECK(o.n < 700);
      PadStyle b; CHECK(pad_decode(line, b));
      EQ(b.opacity, 63); EQ(b.fillA, 5); EQ(b.lineA, 77); EQ(b.size, 120); EQ(b.border, 4); EQ(b.round, 90); EQ(b.knob, 30); EQ(b.dead, 15); EQ(b.labels, 0); EQ(b.vibrate, 0); EQ(b.dbl, 0);
      EQ(b.cFill, 0x123456u); EQ(b.cLine, 0xABCDEFu); EQ(b.cText, 0x00FF00u); EQ(b.cPress, 0xFF0000u);
      for (int k = 0; k < PK_N; k++) { EQ(b.it[k].x, a.it[k].x); EQ(b.it[k].y, a.it[k].y); EQ(b.it[k].size, a.it[k].size); EQ(b.it[k].alpha, a.it[k].alpha); EQ(b.it[k].hidden, a.it[k].hidden); EQ(b.it[k].color, a.it[k].color); }
      char line2[1200]; OB o2(line2, sizeof line2); pad_encode(b, o2); CHECK(a_eq(line, line2)); }
    // bad and short lines: defaults where nothing readable is given, values clamped
    { PadStyle b; CHECK(!pad_decode("", b)); EQ(b.opacity, 100); CHECK(!pad_decode("2|50", b)); CHECK(!pad_decode(0, b));
      CHECK(pad_decode("1|500,-3", b)); EQ(b.opacity, 100); EQ(b.fillA, 0); EQ(b.size, 100); EQ(b.it[PK_A].x, d.it[PK_A].x);
      CHECK(pad_decode("1|50|zz,FFFFFF|9999,-50,1000,0,7,QQ", b)); EQ(b.opacity, 50); EQ(b.cFill, d.cFill); EQ(b.cLine, 0xFFFFFFu);
      double w, h; pad_item_size(b, PK_LS, w, h); EQ(b.it[PK_LS].x, PAD_W - (int)(w / 2 + 0.5)); EQ(b.it[PK_LS].size, 250); EQ(b.it[PK_LS].alpha, 10); EQ(b.it[PK_LS].hidden, 1); }
    // moving snaps to 2 px and stays on the screen
    { PadStyle b = d; pad_move(b, PK_A, 701, 199); EQ(b.it[PK_A].x, 700); EQ(b.it[PK_A].y, 198); pad_move(b, PK_A, -50, 5000); EQ(b.it[PK_A].x, 27); EQ(b.it[PK_A].y, 390 - 27); }
    // anchoring: a control near the right edge keeps its distance from the right on a wider screen
    { double l, t, w, h; pad_place(d, PK_B, 1000, 390, 1, l, t, w, h); EQ((int)(1000 - (l + w) + 0.5), 844 - (800 + 27)); pad_place(d, PK_GD, 1000, 390, 1, l, t, w, h); EQ((int)(l + w / 2 + 0.5), 500); }
    // drawing: the A button's middle takes the fill, outside stays put, the picked control gets its ring
    { static u32 px[844 * 390]; for (int i = 0; i < 844 * 390; i++) px[i] = 0xFF808080u;
      PadStyle b = d; b.fillA = 100; b.cFill = 0x0000FF; pad_render(b, px, 844, 390, 844, 1.0, 1.0, PK_A, 0xFF8800, false);
      EQ(px[259 * 844 + 749] & 0xFFFFFF, 0x0000FFu); EQ(px[200 * 844 + 422 + 200] & 0xFFFFFF, 0x808080u);
      u32 ring = px[259 * 844 + 749 + 27 + 3]; CHECK(((ring >> 16) & 255) > 0xB0 && (ring & 255) < 0x70);   // orange-ish just outside A
      b.it[PK_Y].hidden = 1; for (int i = 0; i < 844 * 390; i++) px[i] = 0xFF808080u; pad_render(b, px, 844, 390, 844, 1.0, 1.0, -1, 0, false); EQ(px[150 * 844 + 749] & 0xFFFFFF, 0x808080u); }
    { int a = -1, b = -1; CHECK(!pad_overlap(d, a, b)); PadStyle c = d; pad_move(c, PK_A, 697, 225); CHECK(pad_overlap(c, a, b)); EQ(a, PK_A); EQ(b, PK_X);
      c.it[PK_X].hidden = 1; CHECK(!pad_overlap(c, a, b) || (a != PK_X && b != PK_X)); }
    // a line saved with the earlier default look becomes the new default; one the person changed keeps their numbers
    { static const char* v1 = "1|100,28,42,100,2,40,44,8,1,1,1|0A0A0E,FFFFFF,FFFFFF,FFFFFF|90,194,100,100,0,-;593,302,100,100,0,-;257,241,100,100,0,-;257,353,100,100,0,-;201,297,100,100,0,-;313,297,100,100,0,-;731,128,100,100,0,FFD24A;797,194,100,100,0,FF6B6B;731,260,100,100,0,5BE07A;665,194,100,100,0,66A6FF;66,28,100,100,0,-;172,26,100,100,0,-;778,28,100,100,0,-;672,26,100,100,0,-;342,24,100,100,0,-;422,24,100,100,0,-;502,24,100,100,0,-";
      PadStyle m; CHECK(pad_decode(v1, m)); EQ(m.it[PK_A].x, d.it[PK_A].x); EQ(m.round, 100); EQ(m.cText, (u32)PAD_D_TEXT); EQ(m.it[PK_L3].y, d.it[PK_L3].y);
      char own[900]; int n = 0; for (; v1[n]; n++) own[n] = v1[n]; own[n] = 0; own[2] = '0'; own[3] = '9'; own[4] = '0';   // opacity 90
      PadStyle c; CHECK(pad_decode(own, c)); EQ(c.opacity, 90); EQ(c.it[PK_A].x, 731); EQ(c.round, 40); EQ(c.it[PK_L3].x, d.it[PK_L3].x); }
    // the drawn icons: the controller on the Xbox button, a chevron, a triangle; nothing where there is none
    {   // the Material icons: rasterised once, cached, centred, and pointing the right way
        EQ(pad_icon_of(PK_A), -1); EQ(pad_icon_of(PK_GD), (int)PI_GUIDE); EQ(pad_icon_of(PK_DL), (int)PI_LEFT);
        auto ink = [&](int ic, double box, double& cxm, double& cym, double& tot) { int N; const unsigned char* m = pad_icon_mask(ic, box, N); tot = cxm = cym = 0;
            for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) { double a = m[y * N + x] / 255.0; tot += a; cxm += a * (x + 0.5 - N / 2.0); cym += a * (y + 0.5 - N / 2.0); }
            if (tot > 0) { cxm /= tot; cym /= tot; } return m; };
        double cx, cy, tot;
        ink(PI_GUIDE, 0.66 * 42, cx, cy, tot); CHECK(tot > 150 && tot < 420); CHECK(pad_abs(cx) < 1.5 && pad_abs(cy) < 2.5);   // the controller body, centred
        int N1, N2; const unsigned char* a = pad_icon_mask(PI_GUIDE, 0.66 * 42, N1); const unsigned char* b = pad_icon_mask(PI_GUIDE, 0.66 * 42, N2); CHECK(a == b && N1 == N2);   // the second call is the cache
        ink(PI_UP, 27, cx, cy, tot); CHECK(tot > 20 && pad_abs(cx) < 0.6); ink(PI_DOWN, 27, cx, cy, tot); CHECK(tot > 20 && pad_abs(cx) < 0.6);
        ink(PI_LEFT, 27, cx, cy, tot); CHECK(tot > 20 && pad_abs(cy) < 0.6); ink(PI_RIGHT, 27, cx, cy, tot); CHECK(tot > 20 && pad_abs(cy) < 0.6);
        ink(PI_VIEW, 39, cx, cy, tot); CHECK(tot > 60 && tot < 260 && cx > 0 && pad_abs(cy) < 0.6);   // a triangle pointing left has its weight toward the base, on the right
        ink(PI_MENU, 39, cx, cy, tot); CHECK(tot > 60 && cx < 0 && pad_abs(cy) < 0.6);
        { int N; const unsigned char* m = pad_icon_mask(PI_UP, 27, N); double top = 0, bot = 0; for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) { if (y < N / 2) top += m[y * N + x]; else bot += m[y * N + x]; } CHECK(top > 0 && bot > 0); }
        for (int ic = 0; ic < PI_N; ic++) for (int bx = 12; bx <= 120; bx += 36) { int N; const unsigned char* m = pad_icon_mask(ic, bx, N); int mx = 0; for (int q = 0; q < N * N; q++) if (m[q] > mx) mx = m[q]; CHECK(mx == 255 || bx < 20); }
    }
    CHECK(pad_sqrt(2.25) > 1.4999 && pad_sqrt(2.25) < 1.5001); EQ((int)pad_sqrt(-1), 0);
}
static void test_play() {
    // SHA-1 (FIPS 180 test vectors) and the WebSocket handshake answer from RFC 6455 section 1.3
    { u8 d[20]; char hx[41]; sha1("abc", 3, d); hex_text(d, 20, hx); CHECK(a_eq(hx, "a9993e364706816aba3e25717850c26c9cd0d89d"));
      sha1("", 0, d); hex_text(d, 20, hx); CHECK(a_eq(hx, "da39a3ee5e6b4b0d3255bfef95601890afd80709"));
      const char* m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; sha1(m, a_len(m), d); hex_text(d, 20, hx); CHECK(a_eq(hx, "84983e441c3bd26ebaae4aa1f95129e5e54670f1")); }
    { char acc[32]; CHECK(ws_accept("dGhlIHNhbXBsZSBub25jZQ==", acc)); CHECK(a_eq(acc, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")); CHECK(!ws_accept("short", acc)); }
    { char o[16]; b64_encode((const u8*)"f", 1, o); CHECK(a_eq(o, "Zg==")); b64_encode((const u8*)"fo", 2, o); CHECK(a_eq(o, "Zm8=")); b64_encode((const u8*)"foo", 3, o); CHECK(a_eq(o, "Zm9v")); }
    // server headers: 2, 4 and 10 bytes
    { u8 h[10]; EQ(ws_header(h, WS_BIN, 5), 2); EQ(h[0], 0x82); EQ(h[1], 5); EQ(ws_header(h, WS_TEXT, 300), 4); EQ(h[1], 126); EQ(h[2] * 256 + h[3], 300);
      EQ(ws_header(h, WS_BIN, 70000), 10); EQ(h[1], 127); EQ((h[7] << 16) | (h[8] << 8) | h[9], 70000); }
    // a masked text frame from a browser ("Hello", RFC 6455 section 5.7)
    { u8 f[] = {0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58}; int op, at, pl, tot; bool fin;
      EQ(ws_read(f, sizeof f, 1000, &op, &fin, &at, &pl, &tot), 1); EQ(op, WS_TEXT); CHECK(fin); EQ(pl, 5); EQ(tot, 11); CHECK(!mem_cmp_ne(f + at, "Hello", 5));
      u8 g[] = {0x81, 0x85, 0x37, 0xfa}; EQ(ws_read(g, sizeof g, 1000, &op, &fin, &at, &pl, &tot), 0);            // not all here yet
      u8 u[] = {0x81, 0x05, 'H', 'e', 'l', 'l', 'o'}; EQ(ws_read(u, sizeof u, 1000, &op, &fin, &at, &pl, &tot), -1);  // unmasked: refused
      u8 big[] = {0x82, 0xFE, 0x10, 0x00, 1, 2, 3, 4}; EQ(ws_read(big, sizeof big, 1000, &op, &fin, &at, &pl, &tot), -1); }   // over the cap
    // input messages: well-formed ones decode, anything else is dropped
    { u8 m[6] = {PM_MABS, 0}; pm_u16(m + 2, 65535); pm_u16(m + 4, 100); PmIn e; CHECK(pm_parse_input(m, 6, e)); EQ(e.a, 65535); EQ(e.b, 100); CHECK(!pm_parse_input(m, 5, e));
      u8 r[6] = {PM_MREL, 0}; pm_u16(r + 2, (u32)(u16)(short)-30); pm_u16(r + 4, 12); CHECK(pm_parse_input(r, 6, e)); EQ(e.a, -30); EQ(e.b, 12);
      u8 k[4] = {PM_KEY, 1, 0x41, 0}; CHECK(pm_parse_input(k, 4, e)); EQ(e.a, 1); EQ(e.b, 0x41); k[2] = 0; CHECK(!pm_parse_input(k, 4, e));
      u8 b[3] = {PM_BTN, 7, 1}; CHECK(!pm_parse_input(b, 3, e));
      u8 p[14] = {PM_PAD, 0}; pm_u16(p + 2, XB_A | XB_LB); p[4] = 255; p[5] = 10; pm_u16(p + 6, (u32)(u16)(short)-32768); CHECK(pm_parse_input(p, 14, e)); EQ(e.b, XB_A | XB_LB); EQ(e.c, 255 * 256 + 10); EQ(e.pad[0], -32768);
      u8 x[2] = {0x7F, 0}; CHECK(!pm_parse_input(x, 2, e)); }
    // text messages
    { const char* j = "{\"t\":\"cfg\",\"w\":1920,\"fps\":120,\"neg\":-5,\"m\":\"a \\\"q\\\" b\"}"; int n = a_len(j); long long v; char s[32];
      CHECK(pj_str(j, n, "t", s, 32) && a_eq(s, "cfg")); CHECK(pj_num(j, n, "w", v) && v == 1920); CHECK(pj_num(j, n, "fps", v) && v == 120); CHECK(pj_num(j, n, "neg", v) && v == -5);
      CHECK(pj_str(j, n, "m", s, 32) && a_eq(s, "a \"q\" b")); CHECK(!pj_num(j, n, "missing", v)); CHECK(!pj_num(j, n, "t", v));
      char o[64]; pj_esc("say \"hi\"\n\x01", o, 64); CHECK(a_eq(o, "say \\\"hi\\\"\\n\\u0001")); }
    // pointer shapes: monochrome AND/XOR and colour
    { u8 src[2 * 2 * 1]; src[0] = 0x80; src[1] = 0x00; src[2] = 0x00; src[3] = 0x80;   // 2x2 (pitch 1): AND rows 10,00 then XOR rows 00,10
      u8 out[2 * 2 * 4]; CHECK(pm_shape_rgba(1, 2, 2, 1, src, 4, out));
      EQ(out[3], 0); EQ(out[7], 255); EQ(out[4], 0); EQ(out[8], 255); EQ(out[8 + 3], 255); EQ(out[12], 0); EQ(out[15], 255);   // transparent, black; white, black
      u8 inv[2] = {0x80, 0x80}; u8 o1[4]; CHECK(pm_shape_rgba(1, 1, 1, 1, inv, 2, o1)); EQ(o1[3], 200);   // AND 1 and XOR 1: invert, drawn dark grey
      u8 c[4] = {10, 20, 30, 128}; u8 o2[4]; CHECK(pm_shape_rgba(2, 1, 1, 4, c, 4, o2)); EQ(o2[0], 30); EQ(o2[2], 10); EQ(o2[3], 128);
      CHECK(!pm_shape_rgba(2, 200, 1, 800, c, 4, o2)); }
    // audio: float to 16-bit stereo, clipped
    { float f[6] = {0.5f, -0.5f, 2.0f, -2.0f, 0, 0}; short s[6]; EQ(pm_audio_s16(f, 3, 2, s), 6); EQ(s[0], 16383); EQ(s[1], -16383); EQ(s[2], 32767); EQ(s[3], -32768);
      float m[2] = {0.25f, 1.0f}; EQ(pm_audio_s16(m, 2, 1, s), 4); EQ(s[0], s[1]); EQ(s[2], 32767); }
    // a pad as keys and mouse: presses and releases come once, sticks past the dead zone hold keys, the right stick moves the mouse
    { PadKeys st; mem_zero(&st, sizeof st); PadOut o[32];
      int n = pad_to_keys(st, XB_A, 0, 255, 0, 20000, 0, 0, o, 32); EQ(n, 3);
      CHECK(o[0].kind == 1 && o[0].a == 0x20 && o[0].b == 1); CHECK(o[1].kind == 1 && o[1].a == 'W' && o[1].b == 1); CHECK(o[2].kind == 2 && o[2].a == 0 && o[2].b == 1);
      n = pad_to_keys(st, XB_A, 0, 255, 0, 20000, 0, 0, o, 32); EQ(n, 0);            // nothing changed, nothing sent
      n = pad_to_keys(st, 0, 0, 0, 0, 0, 32767, 0, o, 32); EQ(n, 4);                 // A up, W up, right button up, a mouse move
      CHECK(o[3].kind == 3 && o[3].a == 24 && o[3].b == 0); }
    // parameter sets: found in a key frame, missing from a later one
    { const u8 k264[] = {0,0,0,1,0x67,1,2,3, 0,0,0,1,0x68,4,5, 0,0,1,0x65,9,9,9}; u8 ps[64];
      CHECK(pm_params_has(PC_H264, k264, sizeof k264)); EQ(pm_params_find(PC_H264, k264, sizeof k264, ps, 64), 15); EQ(ps[4], 0x67); EQ(ps[12], 0x68);
      const u8 idr[] = {0,0,0,1,0x65,7,7}; CHECK(!pm_params_has(PC_H264, idr, sizeof idr));
      const u8 hevc[] = {0,0,0,1,0x40,1, 0,0,0,1,0x42,1,2, 0,0,0,1,0x44,1, 0,0,0,1,0x26,1,5}; CHECK(pm_params_has(PC_HEVC, hevc, sizeof hevc)); EQ(pm_params_find(PC_HEVC, hevc, sizeof hevc, ps, 64), 19);
      const u8 av1[] = {0x12,0x00, 0x0A,0x03,1,2,3, 0x32,0x02,9,9}; CHECK(pm_params_has(PC_AV1, av1, sizeof av1)); EQ(pm_params_find(PC_AV1, av1, sizeof av1, ps, 64), 5); EQ(ps[0], 0x0A);
      const u8 av1b[] = {0x12,0x00, 0x32,0x02,9,9}; CHECK(!pm_params_has(PC_AV1, av1b, sizeof av1b)); }
}
static void test_autotune() {
    int w[AT_MAX];
    int n = at_pl_ladder(AT_FASTER, 65, 80, w); EQ(n, 3); EQ(w[0], 65); EQ(w[1], 74); EQ(w[2], 80);   // 130% and 150% both reach the 80 W top, so the repeats are dropped
    n = at_pl_ladder(AT_FASTER, 125, 400, w); EQ(n, 4); EQ(w[3], 187);
    n = at_pl_ladder(AT_COOLER, 65, 400, w); EQ(n, 4); EQ(w[1], 55); EQ(w[3], 35);
    n = at_pl_ladder(AT_COOLER, 20, 400, w); EQ(w[n - 1], 15);   // never under 15 W
    EQ(at_plan_rung(AT_FASTER, 1, 1, 50), 2025); EQ(at_plan_rung(AT_FASTER, 2, 1, 50), 2000); EQ(at_plan_rung(AT_FASTER, 1, 2, 10), 2010);
    EQ(at_plan_rung(AT_COOLER, 1, 2, 50), 1070); EQ(at_plan_rung(AT_COOLER, 2, 2, 50), 1100); EQ(at_plan_rung(AT_COOLER, 0, 2, 33), 2033);
    AtRung r[AT_MAX]; for (int i = 0; i < AT_MAX; i++) { r[i].score = 0; r[i].tempC = 0; r[i].watts = 0; r[i].tempOk = r[i].wattsOk = false; r[i].bad = AT_OK; }
    // faster: 100, 106, 112, then a rung that only adds 1%: keep the 112 one
    r[0].score = 100; r[1].score = 106; r[2].score = 112; r[3].score = 113;
    EQ(at_continue(AT_FASTER, r, 1), true); EQ(at_continue(AT_FASTER, r, 2), true); EQ(at_continue(AT_FASTER, r, 3), true); EQ(at_continue(AT_FASTER, r, 4), false);
    EQ(at_choose(AT_FASTER, r, 4), 2);
    // faster: a rung with errors ends the climb and is never kept
    r[2].bad = AT_BAD_ERR; EQ(at_continue(AT_FASTER, r, 3), false); EQ(at_choose(AT_FASTER, r, 3), 1);
    r[1].bad = AT_BAD_HOT; EQ(at_choose(AT_FASTER, r, 2), 0);   // the first step failed: stay where it was
    r[1].bad = AT_OK; r[2].bad = AT_OK;
    // cooler: 100, 97, 94, 88: the 94 rung is the lowest that keeps 93%, and the climb stops at 88 (under 90%)
    r[1].score = 97; r[2].score = 94; r[3].score = 88;
    EQ(at_continue(AT_COOLER, r, 3), true); EQ(at_continue(AT_COOLER, r, 4), false); EQ(at_choose(AT_COOLER, r, 4), 2);
    r[2].score = 92; EQ(at_choose(AT_COOLER, r, 4), 1);
    EQ((int)at_gain_pct(r, 1), -3);
    // graphics offsets
    int g[AT_MAX]; n = at_gpu_ladder(0, 60, 15, g); EQ(n, 5); EQ(g[4], 60); n = at_gpu_ladder(30, 100, 25, g); EQ(n, 3); EQ(g[2], 80);
    n = at_gpu_ladder(500, 400, 100, g); EQ(n, 1);   // already past the top: nothing to climb
    EQ(at_gpu_pick(0), 0); EQ(at_gpu_pick(1), 0); EQ(at_gpu_pick(5), 4);
}

int main() {
    {   // frame-time analysis
        static FrameAcc a; frame_reset(a); FrameStats st = frame_stats(a); EQ(st.ok, false);
        for (int i = 0; i < 10000; i++) frame_add(a, 10.0);   /* a steady 100 fps */
        st = frame_stats(a); EQ(st.ok, true); EQ(iround(st.avgFps), 100); EQ(iround(st.low1), 100); EQ(st.stutters, 0);
        frame_reset(a); for (int i = 0; i < 9900; i++) frame_add(a, 10.0); for (int i = 0; i < 100; i++) frame_add(a, 40.0);   /* 1% of frames are four times slower */
        st = frame_stats(a); EQ(iround(st.low1), 25); EQ(st.avgFps > 90 && st.avgFps < 98, true); EQ(st.stutters > 0, true);
        frame_reset(a); for (int i = 0; i < 5000; i++) frame_add(a, 8.0); frame_add(a, 200.0); frame_add(a, 0.0); frame_add(a, 9000.0);   /* a spike counts, a loading gap and a zero don't */
        st = frame_stats(a); EQ(st.stutters, 1); EQ(iround(st.worstMs), 200); EQ(a.frames, 5001);
        FrameRec r; mem_zero(&r, sizeof r); r.t = 1763000000; frame_name(r.name, "My Game (x64).exe"); EQ(strcmp(r.name, "My_Game__x64_.exe"), 0);
        r.secs = 1800; r.frames = 180000; r.avgFps = 100.04; r.low1 = 62.3; r.low01 = 41.8; r.stutters = 4; r.worstMs = 88.2;
        char ln[200]; EQ(frame_line(r, ln, 200), true); FrameRec q; EQ(frame_parse(ln, q), true); EQ(strcmp(q.name, r.name), 0); EQ(q.frames, 180000ull); EQ(iround(q.low1 * 10), 623); EQ(q.stutters, 4);
        EQ(frame_parse("NF1|1|a|1|1|1", q), false); EQ(frame_parse("junk", q), false);
        FrameRec all[3]; all[0] = r; all[1] = r; frame_name(all[1].name, "other.exe"); all[2] = r; all[2].low1 = 80; int pv = -1; EQ(frame_prev(all, 3, 2, pv), true); EQ(pv, 0); EQ(frame_prev(all, 3, 1, pv), false);
        char tx[300]; OB o(tx, 300); frame_compare_text(o, all[2], all[0]); EQ(strstr(tx, "1% lows up 28%") != 0, true);
        OB o2(tx, 300); frame_text(o2, st); EQ(strstr(tx, "stutter") != 0, true);
    }

    {   // memory tuning guide
        DramTimings d; mem_zero(&d, sizeof d); MgOut o;
        mg_advise(d, o); EQ(o.n, 0);   /* nothing valid, nothing said */
        d.valid = true; d.dataRate = 4800; d.cl = 40; d.rfc1 = 1400; d.refi = 9360; mg_advise(d, o);
        EQ(o.n >= 3, true); EQ(o.t[0].level, MG_TUNE); EQ(wfind_ci(o.t[0].title, L"base speed") != 0, true);
        mem_zero(&d, sizeof d); d.valid = true; d.dataRate = 6000; d.cl = 30; d.rfc1 = 560; d.refi = 23400; mg_advise(d, o);   /* 187 ns tRFC, 7.8 us tREFI */
        EQ(o.t[0].level, MG_GOOD); bool tune = false; for (int i = 0; i < o.n; i++) if (o.t[i].level == MG_TUNE) tune = true; EQ(tune, false);
        mem_zero(&d, sizeof d); d.valid = true; d.dataRate = 6000; d.cl = 44; d.rfc1 = 900; d.refi = 11700; mg_advise(d, o);   /* CL 14.7 ns, tRFC 300 ns, tREFI 3.9 us */
        int tunes = 0; for (int i = 0; i < o.n; i++) if (o.t[i].level == MG_TUNE) tunes++; EQ(tunes, 3);
        mem_zero(&d, sizeof d); d.valid = true; d.dataRate = 7200; d.cl = 36; d.rfc1 = 650; d.refi = 30000; mg_advise(d, o); EQ(wfind_ci(o.t[0].title, L"Very high") != 0, true);
    }

    {   // why is my PC slow
        SlowIn in; mem_zero(&in, sizeof in); SlowOut o;
        slow_diagnose(in, o); EQ(o.n, 0); EQ(o.busy, false); EQ(wfind_ci(o.head, L"idle") != 0, true);
        in.cpuOk = true; in.cpuLoad = 95; in.clockPct = 70; in.tempOk = true; in.cpuTemp = 96; in.tempWarn = 90;
        slow_diagnose(in, o); EQ(o.n >= 1, true); EQ(o.f[0].score, 95); EQ(wfind_ci(o.f[0].title, L"overheating") != 0, true);
        for (int i = 1; i < o.n; i++) EQ(o.f[i - 1].score >= o.f[i].score, true);
        mem_zero(&in, sizeof in); in.memOk = true; in.memPct = 93; wcopy(in.memName, 40, L"chrome.exe"); in.memMB = 4100;
        slow_diagnose(in, o); EQ(o.n, 1); EQ(wfind_ci(o.f[0].text, L"chrome.exe") != 0, true);
        mem_zero(&in, sizeof in); in.cpuOk = true; in.cpuLoad = 92; in.clockPct = 100; wcopy(in.topName, 40, L"miner.exe"); in.topCpu = 70;
        slow_diagnose(in, o); EQ(o.f[0].score, 88); EQ(wfind_ci(o.head, L"One program") != 0, true);
        mem_zero(&in, sizeof in); in.cpuOk = true; in.cpuLoad = 80; in.clockPct = 40; in.onBattery = true; in.batterySaver = true;
        slow_diagnose(in, o); EQ(o.f[0].score, 80); EQ(o.busy, true);
        mem_zero(&in, sizeof in); in.diskOk = true; in.diskBusy = 99; in.diskRespMs = 120; in.spaceOk = true; in.spacePct = 3; in.healthBad = 2; in.trendHotter = true; in.trendDiff = 7;
        in.gpuOk = true; in.gpuTemp = 90; in.gpuWarn = 85; in.memOk = true; in.memPct = 85; in.cpuOk = true; in.cpuLoad = 90;
        slow_diagnose(in, o); EQ(o.n, SLOW_MAX); EQ(o.f[0].score, 85);   /* more causes than slots: the best six, in order */
        for (int i = 1; i < o.n; i++) EQ(o.f[i - 1].score >= o.f[i].score, true);
    }

    test_smbios(); test_format(); test_brand(); test_fans(); test_cpuregs(); test_gpu_rec(); test_spd(); test_spd_temp(); test_stress_stop(); test_dell_fw(); test_emi(); test_templog(); test_storage(); test_health(); test_network(); test_taskbar(); test_remote(); test_funnel(); test_overlay(); test_fps(); test_vendor(); test_dram(); test_sysperf(); test_dash(); test_binning(); test_guard(); test_smu(); test_sio(); test_peer(); test_ext(); test_laptop(); test_msiec(); test_live(); test_play(); test_pad(); test_streamx(); test_padmap(); test_autotune();
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
