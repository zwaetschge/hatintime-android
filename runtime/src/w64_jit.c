/*
 * w64_jit.c - Clean-room bridge between the Win64 runtime (CPU / eh64 / HLE / Mono / DXVK COM)
 * and the on-device Cranelift ARM64/x86-64 JIT backend (libtfjit.a / jit/).
 *
 * Compiled when W64_LAZY_JIT=1 (zero statically lifted game code in the APK).
 */
#ifdef W64_LAZY_JIT
#define _GNU_SOURCE
#include "w64.h"
#include "eh64.h"
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

/* ---- exact C ABI matching jit/src/cpu.rs ---- */
#define SE_OK 0
#define SE_TAIL_PENDING 257
#define SE_RETURN_PREDICTION_CAP64 256

typedef struct {
    uint64_t base, size;
    uint8_t *data;
    int32_t writable, _pad;
} SeRegion;

typedef struct {
    uint64_t guest_return, guest_rsp_after;
    void *host_continuation;
} SeReturnPrediction64;

typedef struct SeCpu SeCpu;
typedef int32_t (*SeDispatchFn64)(SeCpu *, uint64_t);
typedef int32_t (*SeNtFn64)(SeCpu *);
typedef int32_t (*SeCpuidFn64)(void *, uint32_t, uint32_t, uint32_t *);
typedef int32_t (*SeXgetbvFn64)(void *, uint32_t, uint64_t *);

struct SeCpu {
    uint64_t r[16];
    uint64_t rip;
    uint64_t flags;
    uint64_t defined_flags;
    uint8_t  xmm[16][16];
    SeRegion *regions;
    size_t   region_count;
    uint64_t steps;
    uint64_t step_limit;
    int32_t  error;
    int32_t  _pad0;
    SeDispatchFn64 dispatch;
    uint32_t call_depth;
    uint32_t call_limit;
    uint64_t gs_base;
    void    *platform_context;
    SeCpuidFn64  cpuid;
    SeXgetbvFn64 xgetbv;
    uint32_t last_error;
    uint32_t mxcsr;
    void    *execution_context;
    void    *safepoint;
    SeReturnPrediction64 return_predictions[SE_RETURN_PREDICTION_CAP64];
    uint32_t return_prediction_depth;
    uint32_t return_prediction_overflow;
    uint64_t return_prediction_hits;
    uint64_t return_prediction_misses;
    void    *region_gate;
    size_t  *region_count_shared;
};

_Static_assert(sizeof(SeCpu) == 6704, "SeCpu size mismatch with jit/src/cpu.rs");
_Static_assert(offsetof(SeCpu, rip) == 128, "SeCpu.rip offset mismatch");
_Static_assert(offsetof(SeCpu, xmm) == 152, "SeCpu.xmm offset mismatch");
_Static_assert(offsetof(SeCpu, dispatch) == 448, "SeCpu.dispatch offset mismatch");
_Static_assert(offsetof(SeCpu, gs_base) == 464, "SeCpu.gs_base offset mismatch");
_Static_assert(offsetof(SeCpu, mxcsr) == 500, "SeCpu.mxcsr offset mismatch");

/* Rust exports from jit/src/lib.rs */
extern void w64_jit_set_eh_hook(void *eh_call_fn);
extern void w64_jit_set_log_hook(void *log_fn);
extern void w64_jit_skip_va(uint64_t va);
extern int32_t w64_jit_in_same_func(uint64_t func_va, uint64_t target);
extern int32_t w64_jit_step_raw(SeCpu *c, uint64_t target);
extern int32_t w64_jit_init(uint64_t image_base, const uint8_t *image_bytes, size_t image_size, const char *cache_dir);
extern int32_t w64_jit_add_image(uint64_t image_base, const uint8_t *image_bytes, size_t image_size);
extern int32_t w64_jit_call(SeCpu *c, uint64_t target);
extern int32_t w64_jit_call_raw(SeCpu *c, uint64_t target);
extern void w64_jit_stats(uint64_t *compiled_out, uint64_t *cached_out);

extern int w64_has_override(uint64_t va);
extern void w64_for_each_override(void (*cb)(uint64_t va));
extern void dispatch(CPU *c, uint64_t target);

static void jit_log_cb(const char *msg)
{
    if (msg) w64_log("%s", msg);
}

/* ---- register sync between w64 CPU and Cranelift SeCpu ---- */
static inline void sync_w64_to_se(SeCpu *sc, const CPU *c)
{
    memcpy(sc->r, &c->rax, 16 * sizeof(uint64_t));
    sc->rip = c->rip;
    uint64_t fl = 2;
    if (c->cf) fl |= 1;
    if (c->pf) fl |= 4;
    if (c->af) fl |= 16;
    if (c->zf) fl |= 64;
    if (c->sf) fl |= 128;
    if (c->of) fl |= 2048;
    sc->flags = fl;
    sc->defined_flags = 0x8D5;
    memcpy(sc->xmm, c->xmm, 16 * 16);
    sc->mxcsr = c->mxcsr ? c->mxcsr : 0x1F80u;
    sc->gs_base = (uint64_t)(uintptr_t)w64_teb;
}

static inline void sync_se_to_w64(CPU *c, const SeCpu *sc)
{
    memcpy(&c->rax, sc->r, 16 * sizeof(uint64_t));
    c->rip = sc->rip;
    uint64_t fl = sc->flags;
    c->cf = (fl & 1) != 0;
    c->pf = (fl & 4) != 0;
    c->af = (fl & 16) != 0;
    c->zf = (fl & 64) != 0;
    c->sf = (fl & 128) != 0;
    c->of = (fl & 2048) != 0;
    memcpy(c->xmm, sc->xmm, 16 * 16);
    c->mxcsr = sc->mxcsr;
}

/* Baseline x86-64 + SSE2 CPUID so Unity / CRT / FMOD stay on baseline 128-bit SSE2 paths. */
static int32_t se_cpuid_cb(void *ctx, uint32_t leaf, uint32_t subleaf, uint32_t *out)
{
    (void)ctx; (void)subleaf;
    out[0] = out[1] = out[2] = out[3] = 0;
    switch (leaf) {
    case 0:
        out[0] = 1;
        out[1] = 0x756e6547u; /* "Genu" */
        out[3] = 0x49656e69u; /* "ineI" */
        out[2] = 0x6c65746eu; /* "ntel" */
        break;
    case 1:
        out[0] = 0x000306A9u;
        out[1] = 0x00040800u;
        out[2] = 0u;
        out[3] = (1u << 0) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 8) | (1u << 11)
               | (1u << 15) | (1u << 23) | (1u << 24) | (1u << 25) | (1u << 26);
        break;
    case 0x80000000u:
        out[0] = 0x80000001u;
        break;
    case 0x80000001u:
        out[2] = 1u;
        out[3] = (1u << 29) | (1u << 20) | (1u << 11);
        break;
    default:
        break;
    }
    return 1;
}

static int32_t se_xgetbv_cb(void *ctx, uint32_t xcr, uint64_t *out)
{
    (void)ctx;
    *out = (xcr == 0) ? 0x3ull : 0ull; /* x87 + SSE */
    return 1;
}

/* Called by Cranelift JIT when a guest CALL/JMP lands outside PE images
 * (HLE sentinels 0xE5E3xxxx, DXVK native COM vtables, Mono bridges) or on a skipped override VA. */
static int32_t se_dispatch_bridge(SeCpu *sc, uint64_t target)
{
    CPU *c = (CPU *)sc->execution_context;
    if (!c) c = w64_cpu();
    w64_module_t *tm = w64_module_by_va(target);
    if (tm && !w64_has_override(target)) {
        const uint8_t *b = (const uint8_t *)(uintptr_t)target;
        int ok_sz = (target + 7 < tm->base + tm->size);
        int rex = ok_sz && b[0] == 0x48;
        int is_thunk = ok_sz && b[rex] == 0xFF && b[rex + 1] == 0x25;
        if (!is_thunk) {
            sync_se_to_w64(c, sc);
            w64_fatal(c, "[jit] failed to compile guest target %#llx (in %s)",
                      (unsigned long long)target, tm->spec->name);
        }
    }
    uint64_t ret_addr = rd64(sc->r[4]);
    sync_se_to_w64(c, sc);
    dispatch(c, target);
    sync_w64_to_se(sc, c);
    sc->rip = ret_addr;
    return SE_OK;
}

/* C++ EH3/EH4 landing-pad wrapper invoked by Cranelift JIT ONLY for functions whose .pdata
 * unwind info has UNW_FLAG_EHANDLER or UNW_FLAG_UHANDLER. */
static int32_t w64_jit_eh_call(SeCpu *sc, uint64_t func_va, SeNtFn64 func)
{
    es3_ehframe_t ef;
    jmp_buf jb;
    uint32_t saved_depth = sc->call_depth;
    uint64_t resume_pc = 0;
    es3_eh_push(&ef, func_va, &jb);
    for (;;) {
        if (setjmp(jb) == 0) {
            int32_t rc = resume_pc ? w64_jit_step_raw(sc, resume_pc) : func(sc);
            /* Stay inside this EH frame across intra-function chunked tail transitions. */
            while (rc == SE_TAIL_PENDING && sc->error == SE_OK && w64_jit_in_same_func(func_va, sc->rip)) {
                rc = w64_jit_step_raw(sc, sc->rip);
            }
            es3_eh_pop(&ef);
            return rc;
        }
        CPU *c = (CPU *)sc->execution_context;
        if (!c) c = w64_cpu();
        sc->call_depth = saved_depth;
        sc->error = SE_OK;
        sync_w64_to_se(sc, c);
        resume_pc = ef.resume;
    }
}

static void skip_override_cb(uint64_t va)
{
    w64_jit_skip_va(va);
}

/* Lock-free registry of live SeCpu instances for Mono Boehm GC stop-the-world root scanning. */
#define JIT_GC_MAX 256
static _Atomic(SeCpu *) g_jit_cpus[JIT_GC_MAX];

static int jit_gc_reg_acquire(SeCpu *sc)
{
    for (int i = 0; i < JIT_GC_MAX; i++) {
        SeCpu *expected = NULL;
        if (atomic_compare_exchange_strong_explicit(&g_jit_cpus[i], &expected, sc,
                                                    memory_order_release, memory_order_relaxed)) {
            return i;
        }
    }
    return -1;
}

static void jit_gc_reg_release(int slot)
{
    if (slot >= 0 && slot < JIT_GC_MAX) {
        atomic_store_explicit(&g_jit_cpus[slot], NULL, memory_order_release);
    }
}

void w64_jit_gc_push_roots(void (*push_fn)(void *lo, void *hi))
{
    if (!push_fn) return;
    for (int i = 0; i < JIT_GC_MAX; i++) {
        SeCpu *sc = atomic_load_explicit(&g_jit_cpus[i], memory_order_acquire);
        if (!sc) continue;
        push_fn((void *)&sc->r[0], (void *)&sc->r[16]);
        if (sc->gs_base) {
            uint64_t hi = rd64(sc->gs_base + TEB_STACK_BASE);
            uint64_t lo = rd64(sc->gs_base + TEB_STACK_LIMIT);
            uint64_t sp = sc->r[4];
            if (lo && hi && sp >= lo && sp <= hi) {
                uint64_t bot = (sp >= lo + 256) ? (sp - 256) : lo;
                bot &= ~(uint64_t)7;
                if (bot < hi) push_fn((void *)(uintptr_t)bot, (void *)(uintptr_t)hi);
            }
        }
    }
}

static int g_jit_ready;

int w64_jit_setup(const char *userdir)
{
    if (g_nmods <= 0) return -1;
    char cdir[1200];
    snprintf(cdir, sizeof cdir, "%s/jit_cache", userdir && *userdir ? userdir : ".");
    mkdir(cdir, 0777);
    w64_jit_set_log_hook((void *)(uintptr_t)jit_log_cb);
    w64_jit_set_eh_hook((void *)(uintptr_t)w64_jit_eh_call);
    w64_for_each_override(skip_override_cb);
    if (w64_jit_init(g_mods[0].base, (const uint8_t *)(uintptr_t)g_mods[0].base,
                     (size_t)g_mods[0].size, cdir) != 0) {
        w64_log("[jit] w64_jit_init failed");
        return -1;
    }
    for (int i = 1; i < g_nmods; i++) {
        if (w64_jit_add_image(g_mods[i].base, (const uint8_t *)(uintptr_t)g_mods[i].base,
                              (size_t)g_mods[i].size) != 0) {
            w64_log("[jit] w64_jit_add_image failed for %s", g_mods[i].spec->name);
            return -1;
        }
    }
    uint64_t comp = 0, cached = 0;
    w64_jit_stats(&comp, &cached);
    w64_log("[jit] Lazy JIT ready (%d PE images, %llu cached functions from %s)",
            g_nmods, (unsigned long long)cached, cdir);
    g_jit_ready = 1;
    return 0;
}

static __thread SeCpu *t_secpu;
static __thread int t_secpu_gc_slot = -1;

void w64_jit_thread_detach(void)
{
    if (t_secpu_gc_slot >= 0) {
        jit_gc_reg_release(t_secpu_gc_slot);
        t_secpu_gc_slot = -1;
    }
    if (t_secpu) {
        free(t_secpu);
        t_secpu = NULL;
    }
}

int w64_jit_dispatch(CPU *c, uint64_t target)
{
    if (!g_jit_ready) return 0;
    SeCpu *sc = t_secpu;
    SeCpu local_sc;
    int gc_slot = -1;
    if (!sc) {
        sc = calloc(1, sizeof(SeCpu));
        t_secpu = sc;
        t_secpu_gc_slot = jit_gc_reg_acquire(sc);
    } else {
        /* Nested host->guest callback (e.g. Mono icall, WndProc, TLS callback, catch funclet):
         * use a fresh frame-local SeCpu so outer SeCpu call_depth/error stay intact. */
        memset(&local_sc, 0, sizeof local_sc);
        sc = &local_sc;
        gc_slot = jit_gc_reg_acquire(sc);
    }
    sc->dispatch = se_dispatch_bridge;
    sc->cpuid = se_cpuid_cb;
    sc->xgetbv = se_xgetbv_cb;
    sc->call_limit = 16384;
    sc->step_limit = UINT64_MAX;
    sc->error = SE_OK;
    sc->execution_context = c;
    sync_w64_to_se(sc, c);

    int32_t rc = w64_jit_call(sc, target);
    sync_se_to_w64(c, sc);
    if (gc_slot >= 0) jit_gc_reg_release(gc_slot);
    if (rc != SE_OK) {
        w64_fatal(c, "[jit] execution error rc=%d err=%d target=%#llx rip=%#llx",
                  rc, sc->error, (unsigned long long)target, (unsigned long long)sc->rip);
    }
    return 1;
}
#endif /* W64_LAZY_JIT */
