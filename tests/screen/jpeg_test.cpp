// Writes JPEGs from src/jpegenc.h for tests/screen/jpeg_check.py to decode and compare.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "jpegenc.h"
int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";
    struct { const char* nm; int w, h, q; } cases[] = {{"grad", 200, 120, 80}, {"text", 331, 77, 90}, {"tiny", 1, 1, 50}, {"odd", 9, 15, 20}, {"big", 1280, 720, 60}};
    for (auto& c : cases) {
        u8* px = (u8*)malloc((size_t)c.w * c.h * 3);
        for (int y = 0; y < c.h; y++) for (int x = 0; x < c.w; x++) {
            u8* p = px + ((size_t)y * c.w + x) * 3;
            if (!strcmp(c.nm, "text")) { bool on = ((x / 3 + y / 5) % 7 == 0) || (x % 40 < 2); p[0] = on ? 20 : 240; p[1] = on ? 20 : 240; p[2] = on ? 30 : 235; }
            else { p[0] = (u8)(x * 255 / (c.w > 1 ? c.w - 1 : 1)); p[1] = (u8)(y * 255 / (c.h > 1 ? c.h - 1 : 1)); p[2] = (u8)((x ^ y) & 255); }
        }
        char path[512]; snprintf(path, sizeof path, "%s/%s.raw", dir, c.nm); FILE* f = fopen(path, "wb"); fwrite(px, 1, (size_t)c.w * c.h * 3, f); fclose(f);
        int cap = c.w * c.h * 3 + 4096; u8* out = (u8*)malloc(cap);
        int n = jpeg_encode(px, c.w, c.h, c.q, out, cap);
        snprintf(path, sizeof path, "%s/%s.jpg", dir, c.nm); f = fopen(path, "wb"); fwrite(out, 1, n, f); fclose(f);
        printf("%s %d %d %d %d\n", c.nm, c.w, c.h, c.q, n);
        int small = jpeg_encode(px, c.w, c.h, c.q, out, 100); if (small != 0 && c.w * c.h > 100) { printf("FAIL: tiny buffer should fail\n"); return 1; }
        free(px); free(out);
    }
    return 0;
}
