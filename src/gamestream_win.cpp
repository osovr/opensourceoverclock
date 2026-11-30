// Game streaming's engine (gamestream.h). Every Windows interface here is reached through its vtable by index; the indexes,
// GUIDs and structure layouts were taken from the MinGW-w64 copies of Microsoft's headers (d3d11.h, dxgi1_2.h, mftransform.h,
// mfapi.h, codecapi.h, audioclient.h), and the ViGEmBus calls from its client library's documented interface.
#include "win.h"
#include "hrwait.h"
#include "gamestream.h"
#include "screen.h"

// ---------------------------------------------------------------- COM plumbing
typedef long HR;
template <class F> static F vf(void* o, int i) { return (F)(*(void***)o)[i]; }
static void rel(void* o) { if (o) vf<ULONG (WINAPI*)(void*)>(o, 2)(o); }
static HR qi(void* o, const GUID& iid, void** out) { *out = 0; return o ? vf<HR (WINAPI*)(void*, const GUID*, void**)>(o, 0)(o, &iid, out) : -1; }
static HMODULE sys(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }
template <class F> static F fnp(HMODULE m, const char* n) { return m ? (F)GetProcAddress(m, n) : (F)0; }

// interfaces
static const GUID IID_IDXGIFactory1   = {0x770aae78, 0xf26f, 0x4dba, {0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
static const GUID IID_IDXGIOutput1    = {0x00cddea8, 0x939b, 0x4b83, {0xa3,0x40,0xa6,0x85,0x22,0x66,0x66,0xcc}};
static const GUID IID_ID3D11Texture2D = {0x6f15aaf2, 0xd208, 0x4e89, {0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
static const GUID IID_ID3D11VideoDevice  = {0x10ec4d5b, 0x975a, 0x4689, {0xb9,0xe4,0xd0,0xaa,0xc3,0x0f,0xe3,0x33}};
static const GUID IID_ID3D11VideoContext = {0x61f21c45, 0x3c0e, 0x4a74, {0x9c,0xea,0x67,0x10,0x0d,0x9a,0xd5,0xe4}};
static const GUID IID_ID3D11Multithread  = {0x9b7e4e00, 0x342c, 0x4106, {0xa1,0x9f,0x4f,0x27,0x04,0xf6,0x89,0xf0}};
static const GUID IID_IMFTransform    = {0xbf94c121, 0x5b05, 0x4e6f, {0x80,0x00,0xba,0x59,0x89,0x61,0x41,0x4d}};
static const GUID IID_IMFMediaEventGenerator = {0x2cd0bd52, 0xbcd5, 0x4b89, {0xb6,0x2c,0xea,0xdc,0x0c,0x03,0x1e,0x7d}};
static const GUID IID_ICodecAPI       = {0x901db4c7, 0x31ce, 0x41a2, {0x85,0xdc,0x8f,0xa0,0xbf,0x41,0xb8,0xda}};
static const GUID IID_IMMDeviceEnumerator = {0xa95664d2, 0x9614, 0x4f35, {0xa7,0x46,0xde,0x8d,0xb6,0x36,0x17,0xe6}};
static const GUID CLSID_MMDeviceEnumerator = {0xbcde0395, 0xe52f, 0x467c, {0x8e,0x3d,0xc4,0x57,0x92,0x91,0x69,0x2e}};
static const GUID IID_IAudioClient    = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1,0x78,0xc2,0xf5,0x68,0xa7,0x03,0xb2}};
static const GUID IID_IAudioCaptureClient = {0xc8adbd64, 0xe71e, 0x48a0, {0xa4,0xde,0x18,0x5c,0x39,0x5c,0xd3,0x17}};
// Media Foundation
static const GUID MFT_CATEGORY_VIDEO_ENCODER = {0xf79eac7d, 0xe545, 0x4387, {0xbd,0xee,0xd6,0x47,0xd7,0xbd,0xe4,0x2a}};
static const GUID MFMediaType_Video  = {0x73646976, 0x0000, 0x0010, {0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
static const GUID MFVideoFormat_NV12 = {0x3231564E, 0x0000, 0x0010, {0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
static const GUID MFVideoFormat_H264 = {0x34363248, 0x0000, 0x0010, {0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
static const GUID MFVideoFormat_HEVC = {0x43564548, 0x0000, 0x0010, {0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
static const GUID MFVideoFormat_AV1  = {0x31305641, 0x0000, 0x0010, {0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};   // 'AV01'
static const GUID MF_MT_MAJOR_TYPE   = {0x48eba18e, 0xf8c9, 0x4687, {0xbf,0x11,0x0a,0x74,0xc9,0xf9,0x6a,0x8f}};
static const GUID MF_MT_SUBTYPE      = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7,0x4b,0xcb,0x29,0xd7,0x2c,0x35,0xe5}};
static const GUID MF_MT_FRAME_SIZE   = {0x1652c33d, 0xd6b2, 0x4012, {0xb8,0x34,0x72,0x03,0x08,0x49,0xa3,0x7d}};
static const GUID MF_MT_FRAME_RATE   = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1,0x32,0xfe,0xe5,0x15,0x6c,0x7b,0xb0}};
static const GUID MF_MT_AVG_BITRATE  = {0x20332624, 0xfb0d, 0x4d9e, {0xbd,0x0d,0xcb,0xf6,0x78,0x6c,0x10,0x2e}};
static const GUID MF_MT_INTERLACE_MODE = {0xe2724bb8, 0xe676, 0x4806, {0xb4,0xb2,0xa8,0xd6,0xef,0xb4,0x4c,0xcd}};
static const GUID MF_MT_PIXEL_ASPECT_RATIO = {0xc6376a1e, 0x8d0a, 0x4027, {0xbe,0x45,0x6d,0x9a,0x0a,0xd3,0x9b,0xb6}};
static const GUID MF_MT_YUV_MATRIX   = {0x3e23d450, 0x2c75, 0x4d25, {0xa0,0x0e,0xb9,0x16,0x70,0xd1,0x23,0x27}};
static const GUID MF_MT_VIDEO_NOMINAL_RANGE = {0xc21b8ee5, 0xb956, 0x4071, {0x8d,0xaf,0x32,0x5e,0xdf,0x5c,0xab,0x11}};
static const GUID MF_MT_VIDEO_PRIMARIES = {0xdbfbe4d7, 0x0740, 0x4ee0, {0x81,0x92,0x85,0x0a,0xb0,0xe2,0x19,0x35}};
static const GUID MF_MT_TRANSFER_FUNCTION = {0x5fb0fce9, 0xbe5c, 0x4935, {0xa8,0x11,0xec,0x83,0x8f,0x8e,0xed,0x93}};
static const GUID MF_TRANSFORM_ASYNC_UNLOCK = {0xe5666d6b, 0x3422, 0x4eb6, {0xa4,0x21,0xda,0x7d,0xb1,0xf8,0xe2,0x07}};
static const GUID MF_LOW_LATENCY     = {0x9c27891a, 0xed7a, 0x40e1, {0x88,0xe8,0xb2,0x27,0x27,0xa0,0x24,0xee}};
static const GUID MFT_FRIENDLY_NAME_Attribute = {0x314ffbae, 0x5b41, 0x4c95, {0x9c,0x19,0x4e,0x7d,0x58,0x6f,0xac,0xe3}};
static const GUID MFSampleExtension_CleanPoint = {0x9cdf01d8, 0xa0f0, 0x43ba, {0xb0,0x77,0xea,0xa0,0x6c,0xbd,0x72,0x8a}};
static const GUID CODECAPI_AVEncCommonRateControlMode = {0x1c0608e9, 0x370c, 0x4710, {0x8a,0x58,0xcb,0x61,0x81,0xc4,0x24,0x23}};
static const GUID CODECAPI_AVEncCommonMeanBitRate = {0xf7222374, 0x2144, 0x4815, {0xb5,0x50,0xa3,0x7f,0x8e,0x12,0xee,0x52}};
static const GUID CODECAPI_AVEncMPVGOPSize = {0x95f31b26, 0x95a4, 0x41aa, {0x93,0x03,0x24,0x6a,0x7f,0xc6,0xee,0xf1}};
static const GUID CODECAPI_AVLowLatencyMode = {0x9c27891a, 0xed7a, 0x40e1, {0x88,0xe8,0xb2,0x27,0x27,0xa0,0x24,0xee}};
static const GUID CODECAPI_AVEncVideoForceKeyFrame = {0x398c1b98, 0x8353, 0x475a, {0x9e,0xf2,0x8f,0x26,0x5d,0x26,0x03,0x45}};
static const GUID CODECAPI_AVEncCommonQualityVsSpeed = {0x98332df8, 0x03cd, 0x476b, {0x89,0xfa,0x3f,0x9e,0x44,0x2d,0xec,0x9f}};
static const GUID CODECAPI_AVEncMPVDefaultBPictureCount = {0x8d390aac, 0xdc5c, 0x4200, {0xb5,0x7f,0x81,0x4d,0x04,0xba,0xba,0xb2}};
static const GUID KSDATAFORMAT_SUBTYPE_IEEE_FLOAT = {0x00000003, 0x0000, 0x0010, {0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
static const GUID GUID_DEVINTERFACE_VIGEM = {0x96E42B22, 0xF5E9, 0x42F8, {0xB0,0x43,0xED,0x0F,0x93,0x2F,0x01,0x4F}};

struct RegTypeInfo { GUID major, sub; };
struct OutStreamInfo { DWORD flags, size, align; };
struct OutDataBuf { DWORD id; void* sample; DWORD status; void* events; };
struct Variant { u16 vt, r1, r2, r3; union { u32 ul; u64 ull; short b; } v; u64 pad; };   // VARIANT is 24 bytes on x64
static_assert(sizeof(Variant) == 24, "VARIANT is 24 bytes");
struct Tex2DDesc { UINT w, h, mips, arr, fmt, sampleCount, sampleQ, usage, bind, cpu, misc; };
struct OutputDesc { wchar_t name[32]; RECT r; BOOL attached; UINT rot; void* mon; };
struct OutduplDesc { UINT w, h, rn, rd, fmt, scan, scale, rot; BOOL sysmem; };
struct OutduplFrameInfo { long long present, mouseTime; UINT accum; BOOL coalesced, masked; LONG px, py; BOOL vis; UINT meta, shapeSize; };
struct ShapeInfo { UINT type, w, h, pitch; LONG hx, hy; };
struct VpContent { UINT fmt, inN, inD, inW, inH, outN, outD, outW, outH, usage; };
struct VpStream { BOOL enable; UINT outIdx, frame, past, future; void* ppPast; void* in; void* ppFuture; void* ppPastR; void* inR; void* ppFutureR; };
struct VpivDesc { UINT fourcc, dim, mip, slice; };
struct VpovDesc { UINT dim, mip, pad1, pad2; };   // the union holds a Texture2DArray (3 UINTs) too

// functions
typedef HR (WINAPI *CreateDXGIFactory1_t)(const GUID*, void**);
typedef HR (WINAPI *D3D11CreateDevice_t)(void*, int, HMODULE, UINT, const int*, UINT, UINT, void**, int*, void**);
typedef HR (WINAPI *MFStartup_t)(ULONG, DWORD);
typedef HR (WINAPI *MFCreateDXGIDeviceManager_t)(UINT*, void**);
typedef HR (WINAPI *MFCreateMediaType_t)(void**);
typedef HR (WINAPI *MFCreateSample_t)(void**);
typedef HR (WINAPI *MFCreateDXGISurfaceBuffer_t)(const GUID*, void*, UINT, BOOL, void**);
typedef HR (WINAPI *MFCreateMemoryBuffer_t)(DWORD, void**);
typedef HR (WINAPI *MFTEnumEx_t)(GUID, u32, const RegTypeInfo*, const RegTypeInfo*, void***, u32*);
typedef HR (WINAPI *CoInit_t)(void*, DWORD);
typedef void (WINAPI *CoUninit_t)();
typedef void (WINAPI *CoTaskMemFree_t)(void*);
typedef HR (WINAPI *CoCreate_t)(const GUID*, void*, DWORD, const GUID*, void**);
static struct {
    bool loaded, ok; CreateDXGIFactory1_t factory; D3D11CreateDevice_t createDev;
    MFStartup_t mfStart; MFCreateDXGIDeviceManager_t mfMgr; MFCreateMediaType_t mfType; MFCreateSample_t mfSample;
    MFCreateDXGISurfaceBuffer_t mfSurf; MFCreateMemoryBuffer_t mfMem; MFTEnumEx_t mftEnum;
    CoInit_t coInit; CoUninit_t coUninit; CoTaskMemFree_t coFree; CoCreate_t coCreate;
} F;
static bool load_fns() {
    if (F.loaded) return F.ok;
    F.loaded = true;
    HMODULE dx = sys(L"dxgi.dll"), d3 = sys(L"d3d11.dll"), mf = sys(L"mfplat.dll"), ole = sys(L"ole32.dll");
    F.factory = fnp<CreateDXGIFactory1_t>(dx, "CreateDXGIFactory1"); F.createDev = fnp<D3D11CreateDevice_t>(d3, "D3D11CreateDevice");
    F.mfStart = fnp<MFStartup_t>(mf, "MFStartup"); F.mfMgr = fnp<MFCreateDXGIDeviceManager_t>(mf, "MFCreateDXGIDeviceManager");
    F.mfType = fnp<MFCreateMediaType_t>(mf, "MFCreateMediaType"); F.mfSample = fnp<MFCreateSample_t>(mf, "MFCreateSample");
    F.mfSurf = fnp<MFCreateDXGISurfaceBuffer_t>(mf, "MFCreateDXGISurfaceBuffer"); F.mfMem = fnp<MFCreateMemoryBuffer_t>(mf, "MFCreateMemoryBuffer");
    F.mftEnum = fnp<MFTEnumEx_t>(mf, "MFTEnumEx");
    F.coInit = fnp<CoInit_t>(ole, "CoInitializeEx"); F.coUninit = fnp<CoUninit_t>(ole, "CoUninitialize"); F.coFree = fnp<CoTaskMemFree_t>(ole, "CoTaskMemFree");
    F.coCreate = fnp<CoCreate_t>(ole, "CoCreateInstance");
    F.ok = F.factory && F.createDev && F.mfStart && F.mfMgr && F.mfType && F.mfSample && F.mfSurf && F.mfMem && F.mftEnum && F.coInit && F.coUninit && F.coFree && F.coCreate;
    return F.ok;
}
static u64 now_us() { static long long fq; if (!fq) QueryPerformanceFrequency(&fq); long long c; QueryPerformanceCounter(&c); return fq ? (u64)((unsigned long long)c / (unsigned long long)fq * 1000000ull + (unsigned long long)c % (unsigned long long)fq * 1000000ull / (unsigned long long)fq) : GetTickCount64() * 1000; }

// IMFAttributes (also IMFMediaType, IMFSample, IMFActivate): GetUINT32 7, GetUINT64 8, GetAllocatedString 13, GetBlobSize 14, GetBlob 15, SetUINT32 21, SetUINT64 22, SetGUID 24
static HR at_u32(void* a, const GUID& k, u32 v) { return vf<HR (WINAPI*)(void*, const GUID*, u32)>(a, 21)(a, &k, v); }
static HR at_u64(void* a, const GUID& k, u64 v) { return vf<HR (WINAPI*)(void*, const GUID*, u64)>(a, 22)(a, &k, v); }
static HR at_guid(void* a, const GUID& k, const GUID& v) { return vf<HR (WINAPI*)(void*, const GUID*, const GUID*)>(a, 24)(a, &k, &v); }
static HR at_get32(void* a, const GUID& k, u32* v) { return vf<HR (WINAPI*)(void*, const GUID*, u32*)>(a, 7)(a, &k, v); }
static HR codec_set(void* api, const GUID& k, u32 v, bool isBool) {
    if (!api) return -1;
    Variant x; mem_zero(&x, sizeof x);
    if (isBool) { x.vt = 11; x.v.b = v ? -1 : 0; } else { x.vt = 19; x.v.ul = v; }
    return vf<HR (WINAPI*)(void*, const GUID*, Variant*)>(api, 9)(api, &k, &x);
}

// ---------------------------------------------------------------- shared state
enum { RING = 96, ARING = 64, SHAPE_MAX = 128 * 128 * 4, PARAM_MAX = 512 };
struct VSlot { u8* d; int n, cap; u32 seq; bool key; u64 us; int codec, w, h; };
struct ASlot { short pcm[1024]; int n; u32 seq; u64 us; int rate; };
static struct {
    SRWLOCK lock; bool lockInit; HANDLE th, ath, ev; volatile LONG stop, astop;
    GsCfg cfg; u32 cfgVer; bool keyReq; int kbpsWant;
    VSlot v[RING]; u32 vseq; ASlot a[ARING]; u32 aseq;
    int cx, cy; bool cvis; u32 shapeSeq; u8 shape[SHAPE_MAX]; int sw, sh, shx, shy;
    GsInfo info;
} G;
static void lk() { AcquireSRWLockExclusive(&G.lock); }
static void ul() { ReleaseSRWLockExclusive(&G.lock); }
static void init_once() { if (!G.lockInit) { InitializeSRWLock(&G.lock); G.lockInit = true; G.ev = CreateEventW(0, FALSE, FALSE, 0); } }

static void push_video(const u8* p, int n, bool key, u64 us, int codec, int w, int h) {
    lk();
    VSlot& s = G.v[(G.vseq + 1) % RING];
    if (s.cap < n) { if (s.d) mem_free(s.d); s.cap = n + 65536; s.d = (u8*)mem_alloc((usize)s.cap); if (!s.d) { s.cap = 0; ul(); return; } }
    mem_copy(s.d, p, (usize)n); s.n = n; s.key = key; s.us = us; s.codec = codec; s.w = w; s.h = h; s.seq = ++G.vseq;
    ul(); SetEvent(G.ev);
}

// ---------------------------------------------------------------- the capture and encode thread
struct Enc {
    void *factory, *adapter, *output, *dev, *ctx, *dup, *vdev, *vctx, *vpEnum, *vp, *copy, *inView;
    void *nv12[4], *outView[4]; int nvAt;
    void *mgr; UINT token; void *mft, *gen, *api; bool providesSamples; DWORD outSize;
    int codec, w, h, srcW, srcH, fps, kbps, mon; bool haveFrame, mfStarted; u64 lastIn, lastOut;
    u8 params[PARAM_MAX]; int paramN;
    u64 times[16]; int tAt;   // capture times of the frames in flight, by sample time order
    wchar_t name[64];
};
static void enc_close(Enc& e) {
    if (e.mft) { vf<HR (WINAPI*)(void*, int, ULONG_PTR)>(e.mft, 23)(e.mft, 0x10000001 /* NOTIFY_END_STREAMING */, 0); vf<HR (WINAPI*)(void*, int, ULONG_PTR)>(e.mft, 23)(e.mft, 2 /* SET_D3D_MANAGER */, 0); }
    rel(e.api); rel(e.gen); rel(e.mft); e.api = e.gen = e.mft = 0;
    for (int i = 0; i < 4; i++) { rel(e.outView[i]); rel(e.nv12[i]); e.outView[i] = e.nv12[i] = 0; }
    rel(e.inView); rel(e.copy); rel(e.vp); rel(e.vpEnum); rel(e.vctx); rel(e.vdev); e.inView = e.copy = e.vp = e.vpEnum = e.vctx = e.vdev = 0;
    rel(e.dup); rel(e.mgr); rel(e.ctx); rel(e.dev); rel(e.output); rel(e.adapter); rel(e.factory);
    e.dup = e.mgr = e.ctx = e.dev = e.output = e.adapter = e.factory = 0;
    e.haveFrame = false; e.paramN = 0;
}
// The DXGI output that shows Windows' monitor `mon` (screen_monitors order: the primary first), and its adapter.
static bool find_output(Enc& e, int mon) {
    ScreenMon m[SCR_MON_MAX]; int mc = screen_monitors(m, SCR_MON_MAX);
    if (mc < 1) return false; if (mon < 0 || mon >= mc) mon = 0;
    if (F.factory(&IID_IDXGIFactory1, &e.factory) < 0) return false;
    for (UINT a = 0; ; a++) {
        void* ad = 0; if (vf<HR (WINAPI*)(void*, UINT, void**)>(e.factory, 12)(e.factory, a, &ad) < 0 || !ad) break;   // EnumAdapters1
        for (UINT o = 0; ; o++) {
            void* out = 0; if (vf<HR (WINAPI*)(void*, UINT, void**)>(ad, 7)(ad, o, &out) < 0 || !out) break;   // EnumOutputs
            OutputDesc d; mem_zero(&d, sizeof d); vf<HR (WINAPI*)(void*, OutputDesc*)>(out, 7)(out, &d);
            if (d.attached && d.r.left == m[mon].x && d.r.top == m[mon].y) { e.adapter = ad; e.output = out; return true; }
            rel(out);
        }
        rel(ad);
    }
    return false;
}
static bool make_device(Enc& e) {
    static const int levels[] = {0xb100, 0xb000};   // 11.1, 11.0
    int got = 0;
    HR h = F.createDev(e.adapter, 0 /* UNKNOWN: the adapter decides */, 0, 0x20 | 0x800 /* BGRA, VIDEO */, levels, 2, 7, &e.dev, &got, &e.ctx);
    if (h < 0) h = F.createDev(e.adapter, 0, 0, 0x20 | 0x800, levels + 1, 1, 7, &e.dev, &got, &e.ctx);
    if (h < 0 || !e.dev) return false;
    void* mt = 0; if (qi(e.dev, IID_ID3D11Multithread, &mt) >= 0 && mt) { vf<BOOL (WINAPI*)(void*, BOOL)>(mt, 5)(mt, TRUE); rel(mt); }   // the encoder uses the device from its own threads
    return true;
}
static bool make_dup(Enc& e) {
    rel(e.dup); e.dup = 0;
    void* o1 = 0; if (qi(e.output, IID_IDXGIOutput1, &o1) < 0) return false;
    HR h = vf<HR (WINAPI*)(void*, void*, void**)>(o1, 22)(o1, e.dev, &e.dup);   // DuplicateOutput
    rel(o1);
    if (h < 0 || !e.dup) return false;
    OutduplDesc d; mem_zero(&d, sizeof d); vf<void (WINAPI*)(void*, OutduplDesc*)>(e.dup, 7)(e.dup, &d);
    e.srcW = (int)d.w; e.srcH = (int)d.h;
    return e.srcW > 0 && e.srcH > 0;
}
static void* tex2d(Enc& e, int w, int h, int fmt, UINT bind) {
    Tex2DDesc d; mem_zero(&d, sizeof d); d.w = (UINT)w; d.h = (UINT)h; d.mips = 1; d.arr = 1; d.fmt = (UINT)fmt; d.sampleCount = 1; d.usage = 0; d.bind = bind;
    void* t = 0; if (vf<HR (WINAPI*)(void*, Tex2DDesc*, void*, void**)>(e.dev, 5)(e.dev, &d, 0, &t) < 0) return 0;
    return t;
}
static bool make_vp(Enc& e) {
    if (qi(e.dev, IID_ID3D11VideoDevice, &e.vdev) < 0 || qi(e.ctx, IID_ID3D11VideoContext, &e.vctx) < 0) return false;
    VpContent c; mem_zero(&c, sizeof c); c.inN = (UINT)e.fps; c.inD = 1; c.inW = (UINT)e.srcW; c.inH = (UINT)e.srcH; c.outN = (UINT)e.fps; c.outD = 1; c.outW = (UINT)e.w; c.outH = (UINT)e.h;
    if (vf<HR (WINAPI*)(void*, VpContent*, void**)>(e.vdev, 10)(e.vdev, &c, &e.vpEnum) < 0) return false;
    if (vf<HR (WINAPI*)(void*, void*, UINT, void**)>(e.vdev, 4)(e.vdev, e.vpEnum, 0, &e.vp) < 0) return false;
    e.copy = tex2d(e, e.srcW, e.srcH, 0x57 /* B8G8R8A8 */, 0x20 | 0x8 /* RENDER_TARGET | SHADER_RESOURCE */);
    if (!e.copy) return false;
    VpivDesc iv; mem_zero(&iv, sizeof iv); iv.dim = 1;
    if (vf<HR (WINAPI*)(void*, void*, void*, VpivDesc*, void**)>(e.vdev, 8)(e.vdev, e.copy, e.vpEnum, &iv, &e.inView) < 0) return false;
    for (int i = 0; i < 4; i++) {
        e.nv12[i] = tex2d(e, e.w, e.h, 0x67 /* NV12 */, 0x20 | 0x400 /* RENDER_TARGET | VIDEO_ENCODER */);
        if (!e.nv12[i]) e.nv12[i] = tex2d(e, e.w, e.h, 0x67, 0x20);
        if (!e.nv12[i]) return false;
        VpovDesc ov; mem_zero(&ov, sizeof ov); ov.dim = 1;
        if (vf<HR (WINAPI*)(void*, void*, void*, VpovDesc*, void**)>(e.vdev, 9)(e.vdev, e.nv12[i], e.vpEnum, &ov, &e.outView[i]) < 0) return false;
    }
    RECT src = {0, 0, e.srcW, e.srcH}, dst = {0, 0, e.w, e.h};
    vf<void (WINAPI*)(void*, void*, UINT, UINT)>(e.vctx, 27)(e.vctx, e.vp, 0, 0 /* PROGRESSIVE */);
    vf<void (WINAPI*)(void*, void*, UINT, BOOL, const RECT*)>(e.vctx, 30)(e.vctx, e.vp, 0, TRUE, &src);
    vf<void (WINAPI*)(void*, void*, UINT, BOOL, const RECT*)>(e.vctx, 31)(e.vctx, e.vp, 0, TRUE, &dst);
    vf<void (WINAPI*)(void*, void*, BOOL, const RECT*)>(e.vctx, 13)(e.vctx, e.vp, TRUE, &dst);
    UINT csIn = 0 /* RGB full range */, csOut = 0x4 | 0x10 /* BT.709, 16-235 */;
    vf<void (WINAPI*)(void*, void*, UINT, const UINT*)>(e.vctx, 28)(e.vctx, e.vp, 0, &csIn);
    vf<void (WINAPI*)(void*, void*, const UINT*)>(e.vctx, 15)(e.vctx, e.vp, &csOut);
    vf<void (WINAPI*)(void*, void*, UINT, BOOL)>(e.vctx, 37)(e.vctx, e.vp, 0, FALSE);   // no automatic "enhancements"
    return true;
}
static void* media_type(const GUID& sub, int w, int h, int fps, int kbps) {
    void* t = 0; if (F.mfType(&t) < 0 || !t) return 0;
    at_guid(t, MF_MT_MAJOR_TYPE, MFMediaType_Video); at_guid(t, MF_MT_SUBTYPE, sub);
    at_u64(t, MF_MT_FRAME_SIZE, (u64)(u32)w << 32 | (u32)h); at_u64(t, MF_MT_FRAME_RATE, (u64)(u32)fps << 32 | 1u);
    at_u32(t, MF_MT_INTERLACE_MODE, 2 /* progressive */); at_u64(t, MF_MT_PIXEL_ASPECT_RATIO, (u64)1 << 32 | 1u);
    at_u32(t, MF_MT_YUV_MATRIX, 1 /* BT.709 */); at_u32(t, MF_MT_VIDEO_NOMINAL_RANGE, 2 /* 16-235 */); at_u32(t, MF_MT_VIDEO_PRIMARIES, 2); at_u32(t, MF_MT_TRANSFER_FUNCTION, 5);
    if (kbps) at_u32(t, MF_MT_AVG_BITRATE, (u32)kbps * 1000u);
    return t;
}
// Tries the graphics card's encoders for one codec until one takes the settings.
static bool make_mft(Enc& e, int codec) {
    const GUID& sub = codec == PC_AV1 ? MFVideoFormat_AV1 : codec == PC_HEVC ? MFVideoFormat_HEVC : MFVideoFormat_H264;
    RegTypeInfo in = {MFMediaType_Video, MFVideoFormat_NV12}, out = {MFMediaType_Video, sub};
    void** acts = 0; u32 n = 0;
    if (F.mftEnum(MFT_CATEGORY_VIDEO_ENCODER, 0x4 | 0x40 /* HARDWARE | SORTANDFILTER */, &in, &out, &acts, &n) < 0 || !acts) return false;
    bool ok = false;
    for (u32 i = 0; i < n; i++) {
        void* a = acts[i];
        if (!ok) {
            void* m = 0;
            if (vf<HR (WINAPI*)(void*, const GUID*, void**)>(a, 33)(a, &IID_IMFTransform, &m) >= 0 && m) {
                e.mft = m;
                void* at = 0; if (vf<HR (WINAPI*)(void*, void**)>(m, 8)(m, &at) >= 0 && at) { at_u32(at, MF_TRANSFORM_ASYNC_UNLOCK, 1); at_u32(at, MF_LOW_LATENCY, 1); rel(at); }
                bool good = qi(m, IID_IMFMediaEventGenerator, &e.gen) >= 0 && e.gen
                         && vf<HR (WINAPI*)(void*, int, ULONG_PTR)>(m, 23)(m, 2 /* SET_D3D_MANAGER */, (ULONG_PTR)e.mgr) >= 0;
                if (good) {
                    qi(m, IID_ICodecAPI, &e.api);
                    codec_set(e.api, CODECAPI_AVLowLatencyMode, 1, true);
                    codec_set(e.api, CODECAPI_AVEncCommonRateControlMode, 0 /* CBR */, false);
                    codec_set(e.api, CODECAPI_AVEncCommonMeanBitRate, (u32)e.kbps * 1000u, false);
                    codec_set(e.api, CODECAPI_AVEncMPVGOPSize, (u32)e.fps * 4, false);
                    codec_set(e.api, CODECAPI_AVEncMPVDefaultBPictureCount, 0, false);
                    codec_set(e.api, CODECAPI_AVEncCommonQualityVsSpeed, 30, false);
                    void* ot = media_type(sub, e.w, e.h, e.fps, e.kbps); void* it = media_type(MFVideoFormat_NV12, e.w, e.h, e.fps, 0);
                    good = ot && it && vf<HR (WINAPI*)(void*, DWORD, void*, DWORD)>(m, 16)(m, 0, ot, 0) >= 0 && vf<HR (WINAPI*)(void*, DWORD, void*, DWORD)>(m, 15)(m, 0, it, 0) >= 0;
                    rel(ot); rel(it);
                }
                if (good) {
                    OutStreamInfo si; mem_zero(&si, sizeof si); vf<HR (WINAPI*)(void*, DWORD, OutStreamInfo*)>(m, 7)(m, 0, &si);
                    e.providesSamples = (si.flags & 0x300) != 0; e.outSize = si.size ? si.size : (DWORD)(e.w * e.h);
                    vf<HR (WINAPI*)(void*, int, ULONG_PTR)>(m, 23)(m, 0x10000000 /* BEGIN_STREAMING */, 0);
                    vf<HR (WINAPI*)(void*, int, ULONG_PTR)>(m, 23)(m, 0x10000003 /* START_OF_STREAM */, 0);
                    wchar_t* nm = 0; u32 nl = 0;
                    if (vf<HR (WINAPI*)(void*, const GUID*, wchar_t**, u32*)>(a, 13)(a, &MFT_FRIENDLY_NAME_Attribute, &nm, &nl) >= 0 && nm) { wcopy(e.name, 64, nm); F.coFree(nm); }
                    else wcopy(e.name, 64, codec == PC_AV1 ? L"AV1 hardware encoder" : codec == PC_HEVC ? L"HEVC hardware encoder" : L"H.264 hardware encoder");
                    e.codec = codec; ok = true;
                } else { vf<HR (WINAPI*)(void*, int, ULONG_PTR)>(m, 23)(m, 2, 0); rel(e.api); rel(e.gen); rel(e.mft); e.api = e.gen = e.mft = 0; vf<HR (WINAPI*)(void*)>(a, 34)(a); }
            }
        }
        rel(a);
    }
    F.coFree(acts);
    return ok;
}
static bool enc_open(Enc& e, const GsCfg& c, wchar_t* why) {
    e.mon = c.mon; e.fps = c.fps < 10 ? 10 : c.fps > 240 ? 240 : c.fps; e.kbps = c.kbps < 1000 ? 1000 : c.kbps > 150000 ? 150000 : c.kbps;
    if (!find_output(e, c.mon)) { wcopy(why, 200, L"Couldn't find that monitor on a graphics card."); return false; }
    if (!make_device(e)) { wcopy(why, 200, L"Couldn't open the graphics card (Direct3D 11)."); return false; }
    if (!make_dup(e)) { wcopy(why, 200, L"Windows refused screen capture on the graphics card (desktop duplication)."); return false; }
    int w = c.w < 320 ? 320 : c.w; if (w > e.srcW) w = e.srcW; w &= ~1;
    int h = (int)((long long)e.srcH * w / e.srcW) & ~1;
    e.w = w; e.h = h;
    if (!make_vp(e)) { wcopy(why, 200, L"The graphics card's video processor didn't start."); return false; }
    if (F.mfMgr(&e.token, &e.mgr) < 0 || !e.mgr || vf<HR (WINAPI*)(void*, void*, UINT)>(e.mgr, 7)(e.mgr, e.dev, e.token) < 0) { wcopy(why, 200, L"Media Foundation couldn't use the graphics card."); return false; }
    static const int order[3] = {PC_AV1, PC_HEVC, PC_H264};
    for (int i = 0; i < 3 && !e.mft; i++) if ((c.codecs >> order[i] & 1) && make_mft(e, order[i])) break;
    if (!e.mft) { wcopy(why, 200, L"This graphics card has no hardware encoder for a format the viewer can play."); return false; }
    return true;
}
// One captured frame into the encoder: scale and convert on the graphics card, wrap the texture in a sample, hand it over.
static bool enc_feed(Enc& e, bool key, u64 capUs) {
    int i = e.nvAt++ & 3;
    VpStream s; mem_zero(&s, sizeof s); s.enable = TRUE; s.in = e.inView;
    if (vf<HR (WINAPI*)(void*, void*, void*, UINT, UINT, VpStream*)>(e.vctx, 53)(e.vctx, e.vp, e.outView[i], 0, 1, &s) < 0) return false;
    void* buf = 0; void* smp = 0;
    if (F.mfSurf(&IID_ID3D11Texture2D, e.nv12[i], 0, FALSE, &buf) < 0 || F.mfSample(&smp) < 0) { rel(buf); return false; }
    vf<HR (WINAPI*)(void*, void*)>(smp, 42)(smp, buf);
    long long t = (long long)(capUs * 10);   // 100 ns units
    vf<HR (WINAPI*)(void*, long long)>(smp, 36)(smp, t);
    vf<HR (WINAPI*)(void*, long long)>(smp, 38)(smp, 10000000ll / e.fps);
    if (key) codec_set(e.api, CODECAPI_AVEncVideoForceKeyFrame, 1, false);
    HR h = vf<HR (WINAPI*)(void*, DWORD, void*, DWORD)>(e.mft, 24)(e.mft, 0, smp, 0);
    rel(smp); rel(buf);
    e.times[e.tAt++ & 15] = capUs;
    return h >= 0;
}
static u8* g_pkt; static int g_pktCap;
static bool enc_drain(Enc& e) {   // one finished frame out of the encoder
    void* own = 0;
    if (!e.providesSamples) {
        void* b = 0; if (F.mfSample(&own) < 0 || F.mfMem(e.outSize, &b) < 0) { rel(own); rel(b); return false; }
        vf<HR (WINAPI*)(void*, void*)>(own, 42)(own, b); rel(b);
    }
    OutDataBuf ob; mem_zero(&ob, sizeof ob); ob.sample = own; DWORD st = 0;
    HR h = vf<HR (WINAPI*)(void*, DWORD, DWORD, OutDataBuf*, DWORD*)>(e.mft, 25)(e.mft, 0, 1, &ob, &st);
    if (ob.events) rel(ob.events);
    if (h == (HR)0xC00D6D61 /* STREAM_CHANGE */) {
        void* t = 0; if (vf<HR (WINAPI*)(void*, DWORD, DWORD, void**)>(e.mft, 14)(e.mft, 0, 0, &t) >= 0 && t) { vf<HR (WINAPI*)(void*, DWORD, void*, DWORD)>(e.mft, 16)(e.mft, 0, t, 0); rel(t); }
        if (ob.sample && ob.sample != own) rel(ob.sample); rel(own); return true;
    }
    if (h < 0 || !ob.sample) { if (ob.sample && ob.sample != own) rel(ob.sample); rel(own); return false; }
    void* smp = ob.sample;
    void* cb = 0;
    if (vf<HR (WINAPI*)(void*, void**)>(smp, 41)(smp, &cb) >= 0 && cb) {
        u8* p = 0; DWORD mx = 0, cur = 0;
        if (vf<HR (WINAPI*)(void*, u8**, DWORD*, DWORD*)>(cb, 3)(cb, &p, &mx, &cur) >= 0 && p) {
            u32 clean = 0; at_get32(smp, MFSampleExtension_CleanPoint, &clean);
            bool key = clean != 0;
            int need = (int)cur + PARAM_MAX;
            if (g_pktCap < need) { if (g_pkt) mem_free(g_pkt); g_pktCap = need + 65536; g_pkt = (u8*)mem_alloc((usize)g_pktCap); }
            if (g_pkt) {
                int o = 0;
                if (key) {
                    if (pm_params_has(e.codec, p, (int)cur)) e.paramN = pm_params_find(e.codec, p, (int)cur, e.params, PARAM_MAX);
                    else if (e.paramN) { mem_copy(g_pkt, e.params, (usize)e.paramN); o = e.paramN; }   // the parameter sets, so a viewer can start here
                }
                mem_copy(g_pkt + o, p, cur); o += (int)cur;
                long long st100 = 0; vf<HR (WINAPI*)(void*, long long*)>(smp, 35)(smp, &st100);
                u64 capUs = st100 > 0 ? (u64)st100 / 10 : now_us();
                push_video(g_pkt, o, key, capUs, e.codec, e.w, e.h);
                u64 lat = now_us() - capUs;
                lk(); G.info.encMs10 = (int)(lat > 9999999 ? 99999 : lat / 100); ul();
            }
            vf<HR (WINAPI*)(void*)>(cb, 4)(cb);
        }
        rel(cb);
    }
    if (smp != own) rel(smp); rel(own);
    return true;
}
// Grabs the newest screen picture into e.copy, and the pointer. 1 new picture, 0 none in the time allowed, -1 capture lost.
static u8 g_shapeRaw[SHAPE_MAX * 2];
static int grab(Enc& e, UINT waitMs) {
    OutduplFrameInfo fi; mem_zero(&fi, sizeof fi); void* res = 0;
    HR h = vf<HR (WINAPI*)(void*, UINT, OutduplFrameInfo*, void**)>(e.dup, 8)(e.dup, waitMs, &fi, &res);
    if (h == (HR)0x887A0027 /* WAIT_TIMEOUT */) return 0;
    if (h < 0) return -1;
    if (fi.mouseTime) {
        int x = (int)((long long)(fi.px) * e.w / e.srcW), y = (int)((long long)(fi.py) * e.h / e.srcH);
        lk(); G.cx = x; G.cy = y; G.cvis = fi.vis != 0; ul(); SetEvent(G.ev);
    }
    if (fi.shapeSize && fi.shapeSize <= sizeof g_shapeRaw) {
        UINT need = 0; ShapeInfo si; mem_zero(&si, sizeof si);
        if (vf<HR (WINAPI*)(void*, UINT, void*, UINT*, ShapeInfo*)>(e.dup, 11)(e.dup, fi.shapeSize, g_shapeRaw, &need, &si) >= 0) {
            int sh = si.type == 1 ? (int)si.h / 2 : (int)si.h;
            static u8 rgba[SHAPE_MAX];
            if (pm_shape_rgba((int)si.type, (int)si.w, sh, (int)si.pitch, g_shapeRaw, (int)need, rgba)) {
                lk(); mem_copy(G.shape, rgba, (usize)si.w * sh * 4); G.sw = (int)si.w; G.sh = sh; G.shx = (int)si.hx; G.shy = (int)si.hy; G.shapeSeq++; ul(); SetEvent(G.ev);
            }
        }
    }
    bool fresh = fi.present != 0 || !e.haveFrame;
    if (fresh && res) {
        void* tex = 0;
        if (qi(res, IID_ID3D11Texture2D, &tex) >= 0 && tex) { vf<void (WINAPI*)(void*, void*, void*)>(e.ctx, 47)(e.ctx, e.copy, tex); rel(tex); e.haveFrame = true; }   // CopyResource
    }
    rel(res);
    vf<HR (WINAPI*)(void*)>(e.dup, 14)(e.dup);   // ReleaseFrame
    return fresh ? 1 : 0;
}
static DWORD WINAPI video_thread(void*) {
    F.coInit(0, 0 /* MTA */);
    F.mfStart(0x00020070, 0);
    HMODULE mm = sys(L"winmm.dll"); typedef UINT (WINAPI *TP)(UINT); TP tb = fnp<TP>(mm, "timeBeginPeriod"), te = fnp<TP>(mm, "timeEndPeriod");
    HrWait hr; hr_open(hr);
    if (!hr.h && tb) tb(1);
    Enc e; mem_zero(&e, sizeof e);
    u32 ver = 0; int needIn = 0; u64 lastFeed = 0, lastKey = 0, failAt = 0; bool pendingKey = true;
    int secN = 0; u64 secT = GetTickCount64();
    while (!G.stop) {
        GsCfg c; u32 cv; bool kr;
        lk(); c = G.cfg; cv = G.cfgVer; kr = G.keyReq; G.keyReq = false; ul();
        if (kr) pendingKey = true;
        { int kw; lk(); kw = G.kbpsWant; ul();
          if (e.mft && kw >= 1000 && kw != e.kbps) { e.kbps = kw > 150000 ? 150000 : kw; codec_set(e.api, CODECAPI_AVEncCommonMeanBitRate, (u32)e.kbps * 1000u, false); lk(); G.info.kbps = e.kbps; ul(); } }
        if (cv != ver || !e.mft) {
            if (e.mft && cv != ver) enc_close(e);
            if (!e.mft) {
                if (failAt && GetTickCount64() - failAt < 3000 && cv == ver) { Sleep(100); continue; }
                ver = cv;
                wchar_t why[200]; why[0] = 0;
                if (!enc_open(e, c, why)) {
                    enc_close(e); failAt = GetTickCount64();
                    lk(); G.info.hw = false; wcopy(G.info.why, 200, why); G.info.running = true; ul();
                    continue;
                }
                failAt = 0; needIn = 0; pendingKey = true;
                int mc; { ScreenMon m[SCR_MON_MAX]; mc = screen_monitors(m, SCR_MON_MAX); }
                lk(); G.info.hw = true; G.info.why[0] = 0; G.info.codec = e.codec; G.info.w = e.w; G.info.h = e.h; G.info.srcW = e.srcW; G.info.srcH = e.srcH;
                G.info.fps = 0; G.info.kbps = e.kbps; G.info.mon = c.mon; G.info.monN = mc; wcopy(G.info.enc, 64, e.name); G.info.running = true; ul();
            }
        }
        // what the encoder has to say
        for (int k = 0; k < 16; k++) {
            void* ev = 0; HR h = vf<HR (WINAPI*)(void*, DWORD, void**)>(e.gen, 3)(e.gen, 1 /* NO_WAIT */, &ev);
            if (h < 0 || !ev) break;
            DWORD t = 0; vf<HR (WINAPI*)(void*, DWORD*)>(ev, 33)(ev, &t);
            rel(ev);
            if (t == 601) needIn++;
            else if (t == 602) { enc_drain(e); secN++; }
        }
        u64 interval = 1000000ull / (u64)e.fps, nowU = now_us();
        if (needIn > 0) {
            u64 since = nowU - lastFeed;
            UINT wait = since >= interval ? 0 : (UINT)((interval - since) / 1000);
            if (wait > 0) { hr_wait(hr, wait > 4 ? 4 : (int)wait); continue; }   // not time for the next frame yet (the pointer and events keep flowing)
            int g = grab(e, 8);
            if (g < 0) { enc_close(e); failAt = 0; continue; }   // the desktop changed (resolution, a full-screen game, the sign-in screen): start over
            bool resend = g == 0 && e.haveFrame && (pendingKey || (GetTickCount64() - lastKey > 1000 && nowU - lastFeed > 500000));   // a key frame asked for, or keep a still picture alive
            if ((g > 0 || resend) && e.haveFrame) {
                bool key = pendingKey;
                u64 cap = now_us();
                if (enc_feed(e, key, cap)) { needIn--; lastFeed = cap; if (key) { pendingKey = false; lastKey = GetTickCount64(); } }
                else { enc_close(e); failAt = GetTickCount64(); }
            }
        } else hr_wait(hr, 2);   // the encoder has no room yet: look again in 2 ms, not 1
        if (GetTickCount64() - secT >= 1000) { lk(); G.info.fps = secN; ul(); secN = 0; secT = GetTickCount64(); }
    }
    enc_close(e);
    if (!hr.h && te) te(1);
    hr_close(hr);
    F.coUninit();
    lk(); G.info.running = false; ul();
    return 0;
}

// ---------------------------------------------------------------- the audio thread: what the speakers play, as it plays
static DWORD WINAPI audio_thread(void*) {
    F.coInit(0, 0);
    void *en = 0, *dev = 0, *ac = 0, *cap = 0; u8* fmt = 0; bool started = false;
    static float fbuf[4096 * 8]; static short s16[4096 * 2];
    int ch = 2, rate = 48000; bool isFloat = true; int bits = 32;
    if (F.coCreate(&CLSID_MMDeviceEnumerator, 0, 0x17 /* CLSCTX_ALL */, &IID_IMMDeviceEnumerator, &en) < 0 || !en) goto out;
    if (vf<HR (WINAPI*)(void*, int, int, void**)>(en, 4)(en, 0 /* eRender */, 0 /* eConsole */, &dev) < 0 || !dev) goto out;
    if (vf<HR (WINAPI*)(void*, const GUID*, DWORD, void*, void**)>(dev, 3)(dev, &IID_IAudioClient, 0x17, 0, &ac) < 0 || !ac) goto out;
    if (vf<HR (WINAPI*)(void*, u8**)>(ac, 8)(ac, &fmt) < 0 || !fmt) goto out;
    {
        u16 tag = (u16)pm_r16(fmt); ch = (int)pm_r16(fmt + 2); rate = (int)pm_r32(fmt + 4); bits = (int)pm_r16(fmt + 14);
        if (tag == 0xFFFE) { GUID sub; mem_copy(&sub, fmt + 24, 16); isFloat = !mem_cmp_ne(&sub, &KSDATAFORMAT_SUBTYPE_IEEE_FLOAT, 16); }
        else isFloat = tag == 3;
        if (ch < 1 || ch > 8 || (isFloat && bits != 32) || (!isFloat && bits != 16)) goto out;
    }
    if (vf<HR (WINAPI*)(void*, int, DWORD, long long, long long, const u8*, const GUID*)>(ac, 3)(ac, 0 /* SHARED */, 0x00020000 /* LOOPBACK */, 200000 /* 20 ms */, 0, fmt, 0) < 0) goto out;
    if (vf<HR (WINAPI*)(void*, const GUID*, void**)>(ac, 14)(ac, &IID_IAudioCaptureClient, &cap) < 0 || !cap) goto out;
    if (vf<HR (WINAPI*)(void*)>(ac, 10)(ac) < 0) goto out;
    started = true;
    lk(); G.info.audioOn = true; ul();
    while (!G.astop) {
        Sleep(5);
        for (;;) {
            u32 next = 0; if (vf<HR (WINAPI*)(void*, u32*)>(cap, 5)(cap, &next) < 0 || !next) break;
            u8* data = 0; u32 frames = 0; DWORD flags = 0;
            if (vf<HR (WINAPI*)(void*, u8**, u32*, DWORD*, u64*, u64*)>(cap, 3)(cap, &data, &frames, &flags, 0, 0) < 0) break;
            u64 us = now_us();
            int done = 0;
            while (done < (int)frames) {
                int take = (int)frames - done; if (take > 480) take = 480;
                if (flags & 2 /* SILENT */) mem_zero(s16, (usize)take * 4);
                else if (isFloat) pm_audio_s16((const float*)data + (usize)done * ch, take, ch, s16);
                else { const short* sp = (const short*)data + (usize)done * ch; for (int i = 0; i < take; i++) { s16[i * 2] = sp[i * ch]; s16[i * 2 + 1] = ch > 1 ? sp[i * ch + 1] : sp[i * ch]; } }
                lk();
                ASlot& s = G.a[(G.aseq + 1) % ARING];
                mem_copy(s.pcm, s16, (usize)take * 4); s.n = take; s.rate = rate; s.us = us; s.seq = ++G.aseq;
                ul();
                done += take;
            }
            vf<HR (WINAPI*)(void*, u32)>(cap, 4)(cap, frames);
            SetEvent(G.ev);
        }
    }
out:
    if (started) vf<HR (WINAPI*)(void*)>(ac, 11)(ac);
    if (fmt) F.coFree(fmt);
    rel(cap); rel(ac); rel(dev); rel(en);
    lk(); G.info.audioOn = false; ul();
    F.coUninit();
    (void)fbuf;
    return 0;
}

// ---------------------------------------------------------------- public: start, stop, read
void gs_start(const GsCfg& c) {
    init_once();
    if (!load_fns()) { lk(); G.info.hw = false; wcopy(G.info.why, 200, L"Windows' graphics or Media Foundation libraries didn't load."); G.info.running = true; ul(); return; }
    lk();
    bool same = G.th && c.mon == G.cfg.mon && c.w == G.cfg.w && c.fps == G.cfg.fps && c.codecs == G.cfg.codecs;   // the bit rate alone changes without a restart
    bool audioWas = G.cfg.audio;
    G.cfg = c; G.kbpsWant = c.kbps; if (!same) G.cfgVer++;
    ul();
    if (!G.th) { G.stop = 0; DWORD id; G.th = CreateThread(0, 0, video_thread, 0, 0, &id); if (G.th) SetThreadPriority(G.th, 2 /* HIGHEST */); }
    if (c.audio && !G.ath) { G.astop = 0; DWORD id; G.ath = CreateThread(0, 0, audio_thread, 0, 0, &id); }
    if (!c.audio && G.ath) { G.astop = 1; WaitForSingleObject(G.ath, 3000); CloseHandle(G.ath); G.ath = 0; }
    (void)audioWas;
}
void gs_stop() {
    init_once();
    if (G.th) { G.stop = 1; WaitForSingleObject(G.th, 5000); CloseHandle(G.th); G.th = 0; }
    if (G.ath) { G.astop = 1; WaitForSingleObject(G.ath, 3000); CloseHandle(G.ath); G.ath = 0; }
    gs_release_input();
    lk(); for (int i = 0; i < RING; i++) { if (G.v[i].d) mem_free(G.v[i].d); G.v[i].d = 0; G.v[i].cap = 0; G.v[i].n = 0; G.v[i].seq = 0; } G.info.running = false; ul();
    if (g_pkt) { mem_free(g_pkt); g_pkt = 0; g_pktCap = 0; }
}
void gs_key() { init_once(); lk(); G.keyReq = true; ul(); }
HANDLE gs_event() { init_once(); return G.ev; }
int gs_video(u32 after, u8* out, int cap, u32& seq, bool& key, u64& us, int& codec, int& w, int& h) {
    init_once(); lk();
    int res = 0;
    if (G.vseq > after) {
        u32 want = after + 1, oldest = G.vseq >= RING - 1 ? G.vseq - (RING - 2) : 1;
        if (want < oldest) {   // fell behind: the newest key frame instead
            want = 0; for (u32 s = G.vseq; s >= oldest && s > 0; s--) if (G.v[s % RING].seq == s && G.v[s % RING].key) { want = s; break; }
            if (!want) { G.keyReq = true; ul(); return 0; }
        }
        VSlot& s = G.v[want % RING];
        if (s.seq == want && s.n <= cap) { mem_copy(out, s.d, (usize)s.n); res = s.n; seq = s.seq; key = s.key; us = s.us; codec = s.codec; w = s.w; h = s.h; }
        else if (s.seq == want) { seq = s.seq; res = -1; }   // too big for the caller's buffer: skipped
    }
    ul(); return res;
}
int gs_audio(u32 after, u8* out, int cap, u32& seq, u64& us, int& rate) {
    init_once(); lk();
    int res = 0;
    if (G.aseq > after) {
        u32 want = after + 1, oldest = G.aseq >= ARING - 1 ? G.aseq - (ARING - 2) : 1;
        if (want < oldest) want = G.aseq > 4 ? G.aseq - 4 : oldest;   // behind: skip ahead (a short gap beats ever-growing delay)
        ASlot& s = G.a[want % ARING];
        if (s.seq == want && s.n * 4 <= cap) { mem_copy(out, s.pcm, (usize)s.n * 4); res = s.n * 4; seq = s.seq; us = s.us; rate = s.rate; }
    }
    ul(); return res;
}
bool gs_cursor(int& x, int& y, bool& vis, u32& shapeSeq) { init_once(); lk(); x = G.cx; y = G.cy; vis = G.cvis; shapeSeq = G.shapeSeq; ul(); return true; }
int gs_shape(u8* rgba, int cap, int& w, int& h, int& hx, int& hy) {
    init_once(); lk(); int n = G.sw * G.sh * 4; if (n <= 0 || n > cap) { ul(); return 0; }
    mem_copy(rgba, G.shape, (usize)n); w = G.sw; h = G.sh; hx = G.shx; hy = G.shy; ul(); return n;
}

// ---------------------------------------------------------------- input: SendInput, and gamepads
struct MouseIn { DWORD type, pad; LONG dx, dy; DWORD data, flags, time, pad2; ULONG_PTR extra; };
struct KeyIn   { DWORD type, pad; WORD vk, scan; DWORD flags, time, pad2; ULONG_PTR extra; u8 tail[8]; };
static_assert(sizeof(MouseIn) == 40 && sizeof(KeyIn) == 40, "INPUT is 40 bytes on x64");
typedef UINT (WINAPI *SendInput_t)(UINT, void*, int);
typedef UINT (WINAPI *MapVK_t)(UINT, UINT);
static SendInput_t g_send; static MapVK_t g_map;
static bool g_keyDown[256]; static bool g_btnDown[5];
static bool ext_key(int vk) { return (vk >= 0x21 && vk <= 0x28) || vk == 0x2D || vk == 0x2E || vk == 0x5B || vk == 0x5C || vk == 0x5D || vk == 0x6F || vk == 0x90 || vk == 0xA3 || vk == 0xA5; }
static void send_key(int vk, bool down) {
    if (!g_send) return;
    KeyIn k; mem_zero(&k, sizeof k); k.type = 1; k.vk = (WORD)vk;
    k.scan = g_map ? (WORD)g_map((UINT)vk, 0 /* VK_TO_VSC */) : 0;
    k.flags = (ext_key(vk) ? 1 : 0) | (down ? 0 : 2) | (k.scan ? 8 /* SCANCODE: games reading raw input see the key */ : 0);
    if (k.flags & 8) k.vk = 0;
    g_send(1, &k, (int)sizeof k);
    g_keyDown[vk & 255] = down;
}
static void send_mouse(DWORD flags, LONG dx, LONG dy, DWORD data) {
    if (!g_send) return;
    MouseIn m; mem_zero(&m, sizeof m); m.type = 0; m.dx = dx; m.dy = dy; m.flags = flags; m.data = data;
    g_send(1, &m, (int)sizeof m);
}
// ViGEmBus: one virtual Xbox 360 controller per pad the viewer has
typedef void* (WINAPI *SdGetClassDevs_t)(const GUID*, const wchar_t*, HWND, DWORD);
typedef BOOL (WINAPI *SdEnumIf_t)(void*, void*, const GUID*, DWORD, void*);
typedef BOOL (WINAPI *SdIfDetail_t)(void*, void*, void*, DWORD, DWORD*, void*);
typedef BOOL (WINAPI *SdDestroy_t)(void*);
struct Ovl { ULONG_PTR a, b; DWORD off, offHi; HANDLE ev; };
static struct { bool tried; HANDLE dev, ev; u32 serial[4]; bool plugged[4]; PadKeys keys[4]; bool any; } V;
static bool vig_ioctl(DWORD code, void* in, DWORD n) {
    Ovl o; mem_zero(&o, sizeof o); o.ev = V.ev; DWORD got = 0;
    if (!DeviceIoControl(V.dev, code, in, n, 0, 0, &got, &o) && GetLastError() != 997 /* IO_PENDING */) return false;
    return GetOverlappedResult(V.dev, &o, &got, TRUE) != 0;
}
static bool vig_open() {
    if (V.tried) return V.dev != 0;
    V.tried = true;
    HMODULE sa = sys(L"setupapi.dll");
    SdGetClassDevs_t gcd = fnp<SdGetClassDevs_t>(sa, "SetupDiGetClassDevsW"); SdEnumIf_t enm = fnp<SdEnumIf_t>(sa, "SetupDiEnumDeviceInterfaces");
    SdIfDetail_t det = fnp<SdIfDetail_t>(sa, "SetupDiGetDeviceInterfaceDetailW"); SdDestroy_t des = fnp<SdDestroy_t>(sa, "SetupDiDestroyDeviceInfoList");
    if (!gcd || !enm || !det || !des) return false;
    void* set = gcd(&GUID_DEVINTERFACE_VIGEM, 0, 0, 0x2 | 0x10 /* PRESENT | DEVICEINTERFACE */);
    if (!set || set == (void*)(LONG_PTR)-1) return false;
    struct { DWORD cb; GUID g; DWORD flags; ULONG_PTR res; } ifd; static_assert(sizeof ifd == 32, "SP_DEVICE_INTERFACE_DATA");
    for (DWORD i = 0; !V.dev; i++) {
        mem_zero(&ifd, sizeof ifd); ifd.cb = sizeof ifd;
        if (!enm(set, 0, &GUID_DEVINTERFACE_VIGEM, i, &ifd)) break;
        static u8 buf[2048]; mem_zero(buf, sizeof buf); *(DWORD*)buf = 8;   // SP_DEVICE_INTERFACE_DETAIL_DATA_W.cbSize on x64
        DWORD need = 0;
        if (!det(set, &ifd, buf, sizeof buf, &need, 0)) continue;
        HANDLE h = CreateFileW((const wchar_t*)(buf + 4), 0xC0000000 /* READ | WRITE */, 3, 0, 3 /* OPEN_EXISTING */, 0x80 | 0x20000000 | 0x80000000 | 0x40000000 /* NORMAL | NO_BUFFERING | WRITE_THROUGH | OVERLAPPED */, 0);
        if (h == INVALID_HANDLE_VALUE) continue;
        V.dev = h;
    }
    des(set);
    if (!V.dev) return false;
    V.ev = CreateEventW(0, TRUE, FALSE, 0);
    struct { u32 size, ver; } cv = {8, 1};
    if (!vig_ioctl(0x2AA00C, &cv, 8)) { CloseHandle(V.dev); V.dev = 0; return false; }
    return true;
}
static bool vig_plug(int i) {
    if (V.plugged[i]) return true;
    if (!vig_open()) return false;
    for (u32 s = 1; s < 64; s++) {
        bool used = false; for (int k = 0; k < 4; k++) if (V.plugged[k] && V.serial[k] == s) used = true;
        if (used) continue;
        struct { u32 size, serial; int type; u16 vid, pid; } p = {16, s, 0 /* Xbox 360 wired */, 0x045E, 0x028E};
        if (vig_ioctl(0x2AA004, &p, 16)) {
            V.serial[i] = s; V.plugged[i] = true; V.any = true;
            struct { u32 size, serial; } w = {8, s};
            if (!vig_ioctl(0x2AA010, &w, 8) && GetLastError() != 87) {}   // older drivers don't have "wait until ready"
            lk(); G.info.vigem = true; G.info.padN++; ul();
            return true;
        }
    }
    return false;
}
static void vig_unplug_all() {
    for (int i = 0; i < 4; i++) if (V.plugged[i]) { struct { u32 size, serial; } u = {8, V.serial[i]}; vig_ioctl(0x2AA008, &u, 8); V.plugged[i] = false; }
    lk(); G.info.padN = 0; ul();
}
static void pad_input(const PmIn& e) {
    int idx = e.a & 3, lt = e.c >> 8, rt = e.c & 255;
    if (vig_plug(idx)) {
        struct { u32 size, serial; u16 buttons; u8 lt, rt; short lx, ly, rx, ry; } r;
        static_assert(sizeof r == 20, "XUSB_SUBMIT_REPORT");
        r.size = 20; r.serial = V.serial[idx]; r.buttons = (u16)e.b; r.lt = (u8)lt; r.rt = (u8)rt;
        r.lx = (short)e.pad[0]; r.ly = (short)e.pad[1]; r.rx = (short)e.pad[2]; r.ry = (short)e.pad[3];
        vig_ioctl(0x2AA808, &r, 20);
        return;
    }
    PadOut o[24]; int n = pad_to_keys(V.keys[idx], e.b, lt, rt, e.pad[0], e.pad[1], e.pad[2], e.pad[3], o, 24);
    for (int i = 0; i < n; i++) {
        if (o[i].kind == 1) send_key(o[i].a, o[i].b != 0);
        else if (o[i].kind == 2) { send_mouse(o[i].a == 0 ? (o[i].b ? 0x2 : 0x4) : (o[i].b ? 0x8 : 0x10), 0, 0, 0); g_btnDown[o[i].a] = o[i].b != 0; }
        else send_mouse(0x1, o[i].a, o[i].b, 0);
    }
}
void gs_input(const PmIn& e, int mon) {
    init_once();
    if (!g_send) { HMODULE u = sys(L"user32.dll"); g_send = fnp<SendInput_t>(u, "SendInput"); g_map = fnp<MapVK_t>(u, "MapVirtualKeyW"); }
    switch (e.t) {
        case PM_MABS: {
            ScreenMon m[SCR_MON_MAX]; int mc = screen_monitors(m, SCR_MON_MAX); if (mc < 1) return; if (mon < 0 || mon >= mc) mon = 0;
            int vx = GetSystemMetrics(76), vy = GetSystemMetrics(77), vw = GetSystemMetrics(78), vh = GetSystemMetrics(79); if (vw < 2 || vh < 2) return;
            long long ax = m[mon].x + (long long)e.a * (m[mon].w - 1) / 65535, ay = m[mon].y + (long long)e.b * (m[mon].h - 1) / 65535;
            send_mouse(0x1 | 0x8000 | 0x4000, (LONG)((ax - vx) * 65535 / (vw - 1)), (LONG)((ay - vy) * 65535 / (vh - 1)), 0);
            break; }
        case PM_MREL: send_mouse(0x1, e.a, e.b, 0); break;   // relative: games with the pointer locked
        case PM_BTN: {
            static const DWORD dn[5] = {0x2, 0x8, 0x20, 0x80, 0x80}, up[5] = {0x4, 0x10, 0x40, 0x100, 0x100};
            send_mouse(e.b ? dn[e.a] : up[e.a], 0, 0, e.a == 3 ? 1 : e.a == 4 ? 2 : 0);
            g_btnDown[e.a] = e.b != 0; break; }
        case PM_WHEEL: if (e.a) send_mouse(0x0800, 0, 0, (DWORD)(LONG)e.a); if (e.b) send_mouse(0x1000, 0, 0, (DWORD)(LONG)e.b); break;
        case PM_KEY: send_key(e.b, e.a != 0); break;
        case PM_CHAR: if (g_send) { KeyIn k[2]; mem_zero(k, sizeof k); k[0].type = k[1].type = 1; k[0].scan = k[1].scan = (WORD)e.a; k[0].flags = 4; k[1].flags = 4 | 2; g_send(2, k, (int)sizeof k[0]); } break;
        case PM_PAD: pad_input(e); break;
    }
}
void gs_release_input() {
    for (int vk = 1; vk < 256; vk++) if (g_keyDown[vk]) send_key(vk, false);
    static const DWORD up[5] = {0x4, 0x10, 0x40, 0x100, 0x100};
    for (int b = 0; b < 5; b++) if (g_btnDown[b]) { send_mouse(up[b], 0, 0, b == 3 ? 1 : b == 4 ? 2 : 0); g_btnDown[b] = false; }
    if (V.any) vig_unplug_all();
    mem_zero(V.keys, sizeof V.keys);
}
void gs_info(GsInfo& i) {
    init_once();
    if (!V.tried) vig_open();   // so the Play page can say whether a virtual controller is available
    lk(); i = G.info; i.vigem = V.dev != 0; ul();
}
void gs_bitrate(int kbps) { init_once(); lk(); G.kbpsWant = kbps; G.cfg.kbps = kbps; ul(); }

// ---------------------------------------------------------------- what this PC can do, before anyone connects (the Play page)
static GsProbe g_probe; static HANDLE g_probeTh;
static DWORD WINAPI probe_thread(void*) {
    GsProbe r; mem_zero(&r, sizeof r);
    if (load_fns()) {
        F.coInit(0, 0); F.mfStart(0x00020070, 0);
        static const int order[3] = {PC_H264, PC_HEVC, PC_AV1};
        for (int k = 0; k < 3; k++) {
            int c = order[k]; const GUID& sub = c == PC_AV1 ? MFVideoFormat_AV1 : c == PC_HEVC ? MFVideoFormat_HEVC : MFVideoFormat_H264;
            RegTypeInfo in = {MFMediaType_Video, MFVideoFormat_NV12}, out = {MFMediaType_Video, sub};
            void** acts = 0; u32 n = 0;
            if (F.mftEnum(MFT_CATEGORY_VIDEO_ENCODER, 0x4 | 0x40, &in, &out, &acts, &n) >= 0 && acts) {
                for (u32 i = 0; i < n; i++) {
                    if (!r.has[c]) {
                        wchar_t* nm = 0; u32 nl = 0;
                        if (vf<HR (WINAPI*)(void*, const GUID*, wchar_t**, u32*)>(acts[i], 13)(acts[i], &MFT_FRIENDLY_NAME_Attribute, &nm, &nl) >= 0 && nm) { wcopy(r.name[c], 64, nm); F.coFree(nm); }
                        r.has[c] = true;
                    }
                    rel(acts[i]);
                }
                F.coFree(acts);
            }
        }
        F.coUninit();
    }
    r.vigem = vig_open();
    r.state = 2;
    lk(); g_probe = r; ul();
    return 0;
}
void gs_probe(GsProbe& out) {
    init_once();
    if (!g_probeTh) { lk(); g_probe.state = 1; ul(); DWORD id; g_probeTh = CreateThread(0, 0, probe_thread, 0, 0, &id); }
    lk(); out = g_probe; ul();
}
