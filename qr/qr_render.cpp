#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "qr.h"
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }
// writes a PGM image with a 4-module quiet zone, 8 px per module
int main(int argc, char** argv) {
    const char* text = argv[1]; const char* out = argv[2];
    static QrCode q;
    if (!qr_encode(text, (int)strlen(text), q)) { printf("too long\n"); return 1; }
    int s = 8, n = q.size + 8, W = n * s;
    FILE* f = fopen(out, "wb"); fprintf(f, "P5 %d %d 255\n", W, W);
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) { int mx = x / s - 4, my = y / s - 4; fputc(qr_dark(q, mx, my) ? 0 : 255, f); }
    fclose(f);
    printf("version %d mask %d size %d\n", q.version, q.mask, q.size);
    return 0;
}
