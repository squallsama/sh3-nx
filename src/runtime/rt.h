/* Host runtime for the recompiled sh3.exe: guest memory, threads and the Win32 bridges. */
#pragma once
#include "recomp_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Guest <-> host pointers. Guest address 0 stays NULL. */
#define GPTR(va) ((va) ? (void *)XBOX_PTR(va) : NULL)
static inline uint32_t GVA(const void *p) {
    return p ? (uint32_t)((uintptr_t)p - (uintptr_t)g_xbox_mem_offset) : 0;
}
#define GSTR(va) ((const char *)GPTR(va))

/* Arguments of a bridged call: the guest pushed them, then the return address. */
#define ARG(n) MEM32(g_esp + 4 + 4 * (n))
#define ARGF(n) MEMF(g_esp + 4 + 4 * (n))

/* A bridge is a void(void) guest-callable function, found by its export name.
 * WINAPI(cname, "export", n): stdcall, the bridge pops n arguments.
 * CDECL(cname, "export"): the caller pops the arguments.
 * The body reads ARG(i) and returns EAX. */
typedef struct Bridge { const char *name; void (*fn)(void); } Bridge;
#define BRIDGE_REG(cname, ename) \
    static const Bridge cname##_reg __attribute__((used, section("game_bridges"), aligned(8))) = { ename, cname }
static inline uint64_t rt_ticks(void) {
#if defined(__aarch64__)
    uint64_t v;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(v));
    return v;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
#endif
}
uint64_t rt_ticks_per_sec(void);
extern __thread uint64_t rt_bridge_ticks, rt_sleep_ticks;  /* this thread's time in bridges, and in Sleep */
extern __thread int rt_bridge_depth;
static inline uint64_t rt_bridge_enter(void) { return rt_bridge_depth++ ? 0 : rt_ticks(); }
static inline void rt_bridge_leave(uint64_t t0) { if (!--rt_bridge_depth) rt_bridge_ticks += rt_ticks() - t0; }
#define WINAPI(cname, ename, n) \
    static uint32_t cname##_impl(void); \
    static void cname(void) { uint64_t _t = rt_bridge_enter(); uint32_t _r = cname##_impl(); rt_bridge_leave(_t); \
                              g_eax = _r; g_esp += 4 + 4 * (n); } \
    BRIDGE_REG(cname, ename); \
    static uint32_t cname##_impl(void)
#define CDECL(cname, ename) WINAPI(cname, ename, 0)

/* x87 stack, for bridges that return a double in ST(0) or take one there. */
static inline void rt_fpush(double v) { g_fp_top = (g_fp_top + 7) & 7; g_fp_stack[g_fp_top] = v; }
static inline double rt_fpop(void) { double v = g_fp_stack[g_fp_top]; g_fp_top = (g_fp_top + 1) & 7; return v; }

/* rt_core.c */
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
_Noreturn void rt_fatal(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void rt_dump_thread(void);
extern int rt_frame;                 /* frames presented so far */
extern int rt_trace;                 /* SH3_TRACE=1: log every bridged call */
extern int rt_show_fps;
extern int rt_scene_scale;           /* rtscale= in sh3.ini: the game's render targets drawn this many times bigger, 0 auto (d3d8_res.c) */
extern uint32_t rt_res_w, rt_res_h;
extern int rt_msaa;                  /* msaa= in sh3.ini: samples of the back buffer, 0/1 off (d3d8_res.c) */
extern int rt_aniso;                 /* aniso= in sh3.ini: anisotropic filtering, 0 off (d3d8_shader.c) */
extern int rt_vsync;                 /* vsync= in sh3.ini: 0 (default) lets the game's own timer pace */
extern int rt_fps_cap;               /* fpscap= in sh3.ini: 60 (default) or 30 frames a second (d3d8.c, sh3.c) */
extern int rt_variable_fps;          /* framerate= in sh3.ini: 1 variable (default), 0 the game's own ticks */
extern int rt_frame_variable;        /* this frame skipped the game's wait: Present paces it (sh3.c, d3d8.c) */              /* fps=1 in sh3.ini: frame rate counter */
extern char rt_game_dir[512];        /* folder with sh3.exe and data/ */
uint32_t galloc(uint32_t size);      /* guest heap, 16-byte aligned, zeroed */
void gfree(uint32_t va);
uint32_t grealloc(uint32_t va, uint32_t size);
uint32_t gsize(uint32_t va);
uint32_t gstrdup(const char *s);
uint32_t rt_heap_used(void);   /* bytes of the guest heap handed out so far */
recomp_func_t rt_resolve(uint32_t va);
/* Calls guest code at va with args (pushed right to left). cdecl: we pop them; stdcall: the callee does. */
uint32_t guest_call(uint32_t va, int nargs, const uint32_t *args, int stdcall);
/* A host function the guest can call through a pointer (vtables, callbacks). */
uint32_t rt_host_fn(const char *name, void (*fn)(void));

/* COM objects live in guest memory: vtable pointer at +0, then the object's own fields.
 * Methods are stdcall with `this` as ARG(0); METHOD(cname, n) pops n arguments including this. */
#define METHOD(cname, n) \
    static uint32_t cname##_impl(void); \
    static void cname(void) { uint64_t _t = rt_bridge_enter(); uint32_t _r = cname##_impl(); rt_bridge_leave(_t); \
                              g_eax = _r; g_esp += 4 + 4 * (n); } \
    static uint32_t cname##_impl(void)
#define THIS ARG(0)
typedef struct { const char *name; void (*fn)(void); } ComEntry;  /* fn NULL: stops the port when called */
uint32_t com_vtable(const ComEntry *e, int n);
uint32_t com_new(uint32_t vtable, uint32_t size);  /* zeroed object of size bytes, vtable set */

/* user32.c: vsnprintf with the arguments read from the guest va_list at args. */
int rt_format(char *out, size_t n, const char *fmt, uint32_t args);

/* user32.c */
extern struct SDL_Window *rt_window;
void rt_pump_events(void);
void rt_window_open(void);

/* kernel32.c */
void rt_thread_init_main(uint32_t stack_size);
/* Runs fn(arg) on a new host thread that has its own guest registers, stack and TIB, so fn can guest_call. */
void rt_spawn(void (*fn)(void *), void *arg, uint32_t stack_size);
/* Maps a guest path (backslashes, drive letters, any case) to a host path under rt_game_dir. */
const char *rt_path(const char *guest, char *out, size_t n);
void rt_set_last_error(uint32_t e);
