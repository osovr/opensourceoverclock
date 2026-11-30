// Renders the game overlay with the real layout, outline and blending code (src/ovparse.h) and the real fonts,
// using stb_truetype in place of Windows' GDI for the letters, so its look can be checked on Linux.
// ov_render_test <out.pam> [background.ppm x y] [all]   writes the overlay (premultiplied RGBA) or composites it
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "stb_raster.h"
void* mem_alloc(usize n) { return calloc(1, n ? n : 1); }
void* mem_realloc(void* p, usize n) { return realloc(p, n); }
void mem_free(void* p) { free(p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    OvSettings st; ov_defaults(st);
    OvFeed f; memset(&f, 0, sizeof f); f.have = (1u << OV_N) - 1; f.fps = 144; f.cpuT = 45; f.gpuT = 99; f.cpu = 37; f.gpu = 98; f.down = 4250000; f.up = 310000;
    for (int i = 2; i < argc; i++) if (!strcmp(argv[i], "all")) st.show = (1u << OVS_N) - 1;
    for (int i = 2; i < argc; i++) if (!strcmp(argv[i], "bottomleft")) { st.corner = OVC_BL; st.padBottom = 40; st.padSide = 40; }
    for (int i = 2; i < argc; i++) if (!strcmp(argv[i], "smooth")) { st.smooth = true; }
    OvRaster r = {0, s_select, s_width, s_metrics, s_mask};
    OvImage im; memset(&im, 0, sizeof im); OvLayout L;
    if (!ov_render(st, f, r, 1.0f, im, L)) return 3;
    fprintf(stderr, "overlay %d x %d\n", im.w, im.h);
    if (argc >= 5 && strcmp(argv[2], "all") && strcmp(argv[2], "bottomleft") && strcmp(argv[2], "smooth")) {   // composite onto a P6 background
        FILE* bg = fopen(argv[2], "rb"); int W, H, mx; if (!bg || fscanf(bg, "P6 %d %d %d", &W, &H, &mx) != 3) return 4; fgetc(bg);
        unsigned char* p = (unsigned char*)malloc(W * H * 3); fread(p, 1, W * H * 3, bg); fclose(bg);
        int x, y; ov_place(st.corner, st.padTop, st.padBottom, st.padSide, 1.0f, 0, 0, W, H, im.w, im.h, x, y);
        for (int j = 0; j < im.h; j++) for (int i = 0; i < im.w; i++) {
            int X = x + i, Y = y + j; if (X < 0 || Y < 0 || X >= W || Y >= H) continue;
            u32 s = im.px[j * im.w + i]; u32 a = s >> 24; unsigned char* d = p + (Y * W + X) * 3;
            d[0] = (unsigned char)(((s >> 16) & 255) + d[0] * (255 - a) / 255);
            d[1] = (unsigned char)(((s >> 8) & 255) + d[1] * (255 - a) / 255);
            d[2] = (unsigned char)((s & 255) + d[2] * (255 - a) / 255);
        }
        FILE* o = fopen(argv[1], "wb"); fprintf(o, "P6 %d %d 255\n", W, H); fwrite(p, 1, W * H * 3, o); fclose(o);
        fprintf(stderr, "placed at %d,%d\n", x, y);
        return 0;
    }
    FILE* o = fopen(argv[1], "wb");
    fprintf(o, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", im.w, im.h);
    for (int i = 0; i < im.w * im.h; i++) { u32 s = im.px[i]; unsigned char q[4] = {(unsigned char)(s >> 16), (unsigned char)(s >> 8), (unsigned char)s, (unsigned char)(s >> 24)}; fwrite(q, 1, 4, o); }
    fclose(o);
    return 0;
}
