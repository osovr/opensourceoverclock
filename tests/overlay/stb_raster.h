// stb_truetype standing in for GDI's letters, for drawing the game overlay on Linux (the render test and the
// tab previews). Fonts come from res/fonts, found from OV_FONT_DIR.
#pragma once
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include "../../src/ovparse.h"
#ifndef OV_FONT_DIR
#define OV_FONT_DIR "res/fonts/"
#endif
struct StbFace { const char* name; const char* file; unsigned char* data; stbtt_fontinfo info; int winAscent; };
static StbFace g_faces[2] = {{"Jersey 25", OV_FONT_DIR "Jersey25-Regular-subset.ttf"}, {"Press Start 2P", OV_FONT_DIR "PressStart2P-Regular.ttf"}};
struct Sel { StbFace* f; float scale; int px, spacing; bool smooth; int ascent; };
static Sel g_sel[2];
static StbFace* face(const wchar_t* w) {
    char n[64]; int i = 0; for (; w[i] && i < 63; i++) n[i] = (char)w[i]; n[i] = 0;
    for (auto& f : g_faces) if (!strcmp(f.name, n)) {
        if (!f.data) {
            FILE* fp = fopen(f.file, "rb"); if (!fp) { fprintf(stderr, "no %s\n", f.file); exit(2); }
            fseek(fp, 0, SEEK_END); long len = ftell(fp); fseek(fp, 0, SEEK_SET);
            f.data = (unsigned char*)malloc(len); fread(f.data, 1, len, fp); fclose(fp);
            stbtt_InitFont(&f.info, f.data, 0);
            stbtt_uint32 os2 = stbtt__find_table(f.data, 0, "OS/2");
            f.winAscent = os2 ? ttUSHORT(f.data + os2 + 74) : 0;
        }
        return &f;
    }
    return &g_faces[0];
}
inline void s_select(void*, int which, const OvFont& f, int px, bool smooth) {
    Sel& s = g_sel[which]; s.f = face(f.face); s.px = px; s.spacing = f.spacing; s.smooth = smooth;
    s.scale = stbtt_ScaleForMappingEmToPixels(&s.f->info, (float)px);
    s.ascent = (int)floorf(s.f->winAscent * s.scale + 0.5f);   // GDI's cell: baseline at the Windows ascent
}
static int adv(Sel& s, int cp) { int a, l; stbtt_GetCodepointHMetrics(&s.f->info, cp, &a, &l); return (int)floorf(a * s.scale + 0.5f) + s.spacing; }
inline int s_width(void*, int which, const wchar_t* t) { Sel& s = g_sel[which]; int w = 0; for (int i = 0; t[i]; i++) w += adv(s, t[i]); return w; }
inline void s_metrics(void*, int which, int* top, int* base) {
    Sel& s = g_sel[which]; int x0, y0, x1, y1;
    stbtt_GetCodepointBitmapBox(&s.f->info, which ? 'H' : '0', s.scale, s.scale, &x0, &y0, &x1, &y1);
    *top = s.ascent + y0; *base = s.ascent + y1;
}
inline void s_mask(void*, int which, const wchar_t* t, u8* cov, int w, int h, int x, int y) {
    Sel& s = g_sel[which]; int pen = x;
    for (int i = 0; t[i]; i++) {
        int bw, bh, ox, oy;
        unsigned char* bm = stbtt_GetCodepointBitmap(&s.f->info, s.scale, s.scale, t[i], &bw, &bh, &ox, &oy);
        for (int yy = 0; yy < bh; yy++) for (int xx = 0; xx < bw; xx++) {
            int X = pen + ox + xx, Y = y + s.ascent + oy + yy;
            if (X < 0 || Y < 0 || X >= w || Y >= h) continue;
            int v = bm[yy * bw + xx]; if (!s.smooth) v = v >= 128 ? 255 : 0;
            if (v > cov[Y * w + X]) cov[Y * w + X] = (u8)v;
        }
        stbtt_FreeBitmap(bm, 0);
        pen += adv(s, t[i]);
    }
}

