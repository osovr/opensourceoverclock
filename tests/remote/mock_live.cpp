// Writes /api/live JSON for a made-up PC with a few minutes of history, using the real lv_json, so the
// dashboard's render check (tests/remote/run_dash_check.sh) reads exactly what OSOVR serves.
// mock_live <variant> > out.json   variant 0: gaming desktop; 1: laptop on battery, no GPU temp, alerts off
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "live.h"
void* mem_alloc(usize n) { return calloc(1, n ? n : 1); }
void* mem_realloc(void* p, usize n) { return realloc(p, n); }
void mem_free(void* p) { free(p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }
int main(int argc, char** argv) {
    int var = argc > 1 ? atoi(argv[1]) : 0;
    static LiveSnap s; static LiveHist h; static char out[65536];
    wcopy(s.version, 16, L"0.11.0"); s.interval = 1; s.uptimeSec = 3 * 3600 + 12 * 60;
    s.timeMs = 1761900000000ull;
    if (var == 0) {
        wcopy(s.pc, 64, L"GAMING-PC"); wcopy(s.cpuName, 64, L"AMD Ryzen 7 7800X3D"); wcopy(s.gpuName, 64, L"NVIDIA GeForce RTX 4070 SUPER");
        s.cpuWarn = 79; s.gpuWarn = 83; s.memTotal = 34359738368ull;
        s.spaceOk = true; wcopy(s.spaceDrive, 4, L"C:"); s.spaceFree = 412000000000ull; s.spaceTotal = 1000000000000ull;
        s.driveN = 2;
        wcopy(s.drive[0].name, 64, L"Samsung SSD 990 PRO 2TB"); s.drive[0].health = 1; s.drive[0].tempOk = true; s.drive[0].tempC = 44; s.drive[0].life = 98;
        wcopy(s.drive[1].name, 64, L"ST4000DM004-2U9104"); s.drive[1].health = 2; s.drive[1].tempOk = true; s.drive[1].tempC = 38; s.drive[1].life = -1;
        s.alertsOn = true; s.alertsTotal = 2;
        s.fanN = 1; s.fanAllowed = true; s.fan[0].gpu = 0; wcopy(s.fan[0].name, 64, L"NVIDIA GeForce RTX 4070 SUPER"); s.fan[0].mode = 2; s.fan[0].fixed = 60; s.fan[0].minPct = 30; s.fan[0].speed = 58;
        s.actAllowed = true; s.actPower = true; s.actPowerMode = 1; s.actOverlay = true; s.actProfile = 0;
        s.actProf[0].used = true; wcopy(s.actProf[0].sum, 120, L"CPU power 60/115 W; GPU core +75 MHz; fan curve; updates every 2 s");
        s.actProf[2].used = true; wcopy(s.actProf[2].sum, 120, L"Quiet: fan curve; updates every 5 s");
        al_log_add(s.alerts, s.timeMs - 86400000ull * 2, AL_CRASH, L"Blue screen", L"GAMING-PC restarted after a blue screen: DPC_WATCHDOG_VIOLATION (0x133), Wed 22:41.");
        al_log_add(s.alerts, s.timeMs - 1500000, AL_GPU_HOT, L"GPU too hot", L"GAMING-PC: the graphics card has been at 88\x00B0" L"C or more for a minute (now 89\x00B0" L"C).");
        for (int i = 0; i < LV_HIST; i++) {
            double t = i / 10.0;
            s.have = (1u << LV_N) - 1;
            s.v[LV_CPU] = (float)(38 + 20 * sin(t) + 6 * sin(t * 3.1)); s.v[LV_CPUTEMP] = (float)(68 + 5 * sin(t * 0.7));
            s.v[LV_RAM] = (float)(46 + i * 0.05); s.v[LV_GPU] = (float)(92 + 6 * sin(t * 1.3)); s.v[LV_GPUTEMP] = (float)(74 + 3 * sin(t * 0.4));
            s.v[LV_DISK] = (float)(i % 17 == 0 ? 60 : 3 + 2 * sin(t * 5)); s.v[LV_DOWN] = (float)(4200000 + 2500000 * sin(t * 0.9)); s.v[LV_UP] = (float)(310000 + 200000 * sin(t * 1.7));
            lv_push(h, s);
        }
        s.memUsed = (u64)(s.memTotal * s.v[LV_RAM] / 100);
    } else {
        wcopy(s.pc, 64, L"STEVE-LAPTOP"); wcopy(s.cpuName, 64, L"Intel Core i7-1360P"); wcopy(s.gpuName, 64, L"Intel Iris Xe Graphics");
        s.cpuWarn = 90; s.gpuWarn = 85; s.memTotal = 16000000000ull; s.notes = LVN_CPUTEMP_FULL;
        s.batOk = true; s.batPct = 64; s.batCharging = false; s.batAc = false;
        s.spaceOk = true; wcopy(s.spaceDrive, 4, L"C:"); s.spaceFree = 21000000000ull; s.spaceTotal = 512000000000ull;
        s.driveN = 1; wcopy(s.drive[0].name, 64, L"WD PC SN740 512GB"); s.drive[0].health = 1; s.drive[0].tempOk = true; s.drive[0].tempC = 39; s.drive[0].life = 91;
        for (int i = 0; i < 60; i++) {
            double t = i / 8.0;
            s.have = (1u << LV_CPU) | (1u << LV_RAM) | (1u << LV_GPU) | (1u << LV_DISK) | (1u << LV_DOWN) | (1u << LV_UP);
            s.v[LV_CPU] = (float)(9 + 5 * sin(t)); s.v[LV_RAM] = 71; s.v[LV_GPU] = (float)(4 + 2 * sin(t * 2)); s.v[LV_DISK] = 1;
            s.v[LV_DOWN] = 2000; s.v[LV_UP] = 800;
            lv_push(h, s);
        }
        s.memUsed = (u64)(s.memTotal * 0.71);
    }
    OB o(out, sizeof out); lv_json(o, s, &h);
    fwrite(out, 1, o.n, stdout);
    return o.over ? 1 : 0;
}
