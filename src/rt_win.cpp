// Tiny runtime replacing the C runtime: memory routines, heap, operator new/delete.
#include "win.h"
#include "util.h"

// __chkstk: the compiler calls this before any function whose stack frame is larger than a page, with the
// frame size in RAX. It touches each page between the stack pointer and the new frame, top to bottom, so
// Windows grows the stack one guard page at a time. Same contract as the C runtime's version: only R10 and
// R11 (and flags) may change. This lets the exe use the standard stack layout (1 MB reserved, 4 KB committed).
__asm__(
    ".text\n"
    ".globl __chkstk\n"
    ".def __chkstk; .scl 2; .type 32; .endef\n"
    ".p2align 4\n"
    "__chkstk:\n"
    ".seh_proc __chkstk\n"
    "    subq $16, %rsp\n"
    ".seh_stackalloc 16\n"
    ".seh_endprologue\n"
    "    movq %r10, (%rsp)\n"
    "    movq %r11, 8(%rsp)\n"
    "    xorq %r11, %r11\n"
    "    leaq 24(%rsp), %r10\n"        // caller's stack pointer (16 saved + 8 return address)
    "    subq %rax, %r10\n"            // lowest address the new frame will use
    "    cmovbq %r11, %r10\n"          // wrapped below zero: clamp to 0
    "    movq %gs:16, %r11\n"          // TEB->StackLimit: lowest committed address
    "    cmpq %r11, %r10\n"
    "    jae 2f\n"
    "    andw $0xF000, %r10w\n"        // round down to a page
    "1:\n"
    "    leaq -4096(%r11), %r11\n"
    "    movb $0, (%r11)\n"            // touch the next page down (commits it via the guard page)
    "    cmpq %r11, %r10\n"
    "    jne 1b\n"
    "2:\n"
    "    movq (%rsp), %r10\n"
    "    movq 8(%rsp), %r11\n"
    "    addq $16, %rsp\n"
    "    ret\n"
    ".seh_endproc\n");

extern "C" {
int _fltused = 1;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-prototypes"
void* memset(void* d, int c, usize n) {
    void* r = d;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return r;
}
void* memcpy(void* d, const void* s, usize n) {
    void* r = d;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void* memmove(void* d, const void* s, usize n) {
    unsigned char* dp = (unsigned char*)d; const unsigned char* sp = (const unsigned char*)s;
    if (dp == sp || n == 0) return d;
    if (dp < sp || dp >= sp + n) return memcpy(d, s, n);
    while (n) { n--; dp[n] = sp[n]; }
    return d;
}
int memcmp(const void* a, const void* b, usize n) {
    const unsigned char* x = (const unsigned char*)a; const unsigned char* y = (const unsigned char*)b;
    for (usize i = 0; i < n; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
#pragma clang diagnostic pop
}

static HANDLE g_heap;
static inline HANDLE heap() { if (!g_heap) g_heap = GetProcessHeap(); return g_heap; }

void* mem_alloc(usize n) { return HeapAlloc(heap(), HEAP_ZERO_MEMORY, n ? n : 1); }
void* mem_realloc(void* p, usize n) {
    if (!p) return mem_alloc(n);
    return HeapReAlloc(heap(), HEAP_ZERO_MEMORY, p, n ? n : 1);
}
void mem_free(void* p) { if (p) HeapFree(heap(), 0, p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }

void* operator new(usize n) { return mem_alloc(n); }
void* operator new[](usize n) { return mem_alloc(n); }
void operator delete(void* p) noexcept { mem_free(p); }
void operator delete[](void* p) noexcept { mem_free(p); }
void operator delete(void* p, usize) noexcept { mem_free(p); }
void operator delete[](void* p, usize) noexcept { mem_free(p); }

// Stack cookies (-fstack-protector-strong): functions with arrays or address-taken locals put a secret next to the return
// address and call __security_check_cookie before returning. The compiler XORs the stack pointer in and back out, so the
// check is a plain comparison with the global. A mismatch is a smashed stack: end the process at once with the same
// fast-fail code Windows uses for this (FAST_FAIL_STACK_COOKIE_CHECK_FAILURE = 2). Entry() in app.cpp picks the real
// random value before any protected code runs; this constant only covers the instants before that.
extern "C" {
unsigned long long __security_cookie = 0x2B992DDFA232ULL;
__attribute__((noinline, no_stack_protector)) void __cdecl __security_check_cookie(unsigned long long c) {
    if (c != __security_cookie) { __asm__ volatile("movl $2, %%ecx\n\tint $0x29" ::: "ecx", "memory"); __builtin_unreachable(); }
}
}

// ---- Control Flow Guard. With -mguard=cf the compiler routes every indirect call through __guard_dispatch_icall_fptr, and the
// linker (/guard:cf) lists every function whose address is taken in the load configuration below. The Windows loader fills
// both pointers with its own checker, which ends the process if a call goes anywhere that is not a listed function start.
// Without the loader (very old Windows) the stubs just make the call. The two pointers live in .00cfg, which the loader
// makes writable for the moment it patches them.
extern "C" {
__attribute__((naked, noinline, no_stack_protector)) void nft_guard_check_stub() { __asm__ volatile("ret"); }
__attribute__((naked, noinline, no_stack_protector)) void nft_guard_dispatch_stub() { __asm__ volatile("jmp *%rax"); }
__attribute__((section(".00cfg"), used)) void (*__guard_check_icall_fptr)() = nft_guard_check_stub;
__attribute__((section(".00cfg"), used)) void (*__guard_dispatch_icall_fptr)() = nft_guard_dispatch_stub;
/* IMAGE_LOAD_CONFIG_DIRECTORY64 (0x108 bytes) written as data so the CFG table, count and flags can point at the linker's own
   symbols, the way Microsoft's loadcfg does. Everything but the CFG fields is zero. */
__asm__(
    ".section .rdata,\"dr\"\n.globl _load_config_used\n.p2align 3\n_load_config_used:\n"
    ".long 0x108, 0\n.short 0, 0\n.long 0, 0, 0\n"                                  /* 0x00: Size, TimeDateStamp, version, flags, timeout */
    ".quad 0, 0, 0, 0, 0, 0\n.long 0\n.short 0, 0\n"                               /* 0x18: thresholds, lock prefix, limits, heap flags */
    ".quad 0, 0, 0, 0\n"                                                          /* 0x50: EditList, SecurityCookie, SEHandlerTable, count */
    ".quad __guard_check_icall_fptr, __guard_dispatch_icall_fptr, __guard_fids_table, __guard_fids_count\n"   /* 0x70 */
    ".long __guard_flags\n.short 0, 0, 0, 0, 0, 0\n.long 0\n"                         /* 0x90: GuardFlags, CodeIntegrity */
    ".quad 0, 0, 0, 0\n.quad 0, 0, 0, 0\n"                                          /* 0xA0, 0xC0 */
    ".long 0\n.short 0, 0\n.quad 0\n.long 0, 0\n.quad 0, 0\n.text\n");
}

void set_timer_lazy(HWND h, UINT_PTR id, UINT ms, ULONG tolMs) {
    typedef UINT_PTR (WINAPI *Sct_t)(HWND, UINT_PTR, UINT, void*, ULONG);
    HMODULE m = GetModuleHandleW(L"user32.dll");   // looked up each time: timers are set rarely, and this is safe from any thread
    Sct_t fn = m ? (Sct_t)GetProcAddress(m, "SetCoalescableTimer") : 0;
    if (fn && fn(h, id, ms, 0, tolMs)) return;
    SetTimer(h, id, ms, 0);
}
