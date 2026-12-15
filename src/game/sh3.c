/* Hand-written replacements of sh3.exe functions, by address: tools/regen.sh passes this file to the
 * recompiler (--exclude-manual), which then leaves these functions out of src/recomp/gen. */
#include "../runtime/rt.h"
#include "../runtime/host.h"
#include <math.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <ctype.h>

/* The static CRT's memcpy (memmove semantics) and its second copy: their jump tables sit past the end
 * the disassembler finds and are indexed backwards, so the lifted copies cannot follow them. */
static void crt_memmove(void) {
    uint32_t d = ARG(0), s = ARG(1), n = ARG(2);
    memmove((void *)XBOX_PTR(d), (const void *)XBOX_PTR(s), n);
    g_eax = d;
    g_esp += 4;  /* ret: cdecl */
}
void sub_00661D20(void) { crt_memmove(); }
void sub_0066F9C0(void) { crt_memmove(); }

/* ---- widescreen (ThirteenAG's SilentHill3.WidescreenFix, ported) ----
 * The display mode is always the screen's (resolution= in sh3.ini): the device is created and reset with it
 * whatever disp.ini or the options ask for. 0x72C780/84 is the mode the game wants, 0x72C788/8C the one it
 * lays the 2D out in; both feed D3DPRESENT_PARAMETERS at 0x72C664. */
extern uint32_t rt_res_w, rt_res_h;
extern float rt_logo_left_x;  /* d3d8.c: the x put in place of patch_exe.py's LOGO_LEFT_MARK */
static void force_mode(void) {
    MEM32(0x72C780) = MEM32(0x72C788) = rt_res_w;
    MEM32(0x72C784) = MEM32(0x72C78C) = rt_res_h;
}
extern void sub_004193A0_gen(void);
void sub_004193A0(void) { force_mode(); sub_004193A0_gen(); }  /* creates the device */
extern void sub_00419760_gen(void);
void sub_00419760(void) { force_mode(); sub_00419760_gen(); }  /* resets it after a mode change */
extern void sub_00416AE0_gen(void);
void sub_00416AE0(void) { ARG(0) = rt_res_w; ARG(1) = rt_res_h; sub_00416AE0_gen(); }  /* set mode (w, h) */
extern void sub_00416B70_gen(void);
void sub_00416B70(void) { ARG(0) = rt_res_w; ARG(1) = rt_res_h; sub_00416B70_gen(); }  /* set 2D size (w, h) */

/* The camera's projection scales, returned in ST(0): horizontal (0x43AB80) and vertical (0x43ABC0). Gameplay
 * widens the view (hor+); a cutscene (0x81FAB5) keeps its 4:3 width and loses some height instead. The
 * picked-up item and the mouse cursor (calls returning to 0x599C29, 0x4DDB98) keep the 4:3 width. */
#define ST0 g_fp_stack[g_fp_top & 7]
static double ws_aspect(void) { return (double)rt_res_w / rt_res_h; }
static double ws_fov(void) { return (4.0 / 3.0) / ws_aspect(); }  /* 1 at 4:3 */
extern void sub_0043AB80_gen(void);
void sub_0043AB80(void) {
    uint32_t from = MEM32(g_esp);
    sub_0043AB80_gen();
    if (!MEM8(0x81FAB5) && from != 0x599C29u && from != 0x4DDB98u) ST0 = (float)(ST0 * ws_fov());
}
extern void sub_0043ABC0_gen(void);
void sub_0043ABC0(void) { sub_0043ABC0_gen(); if (MEM8(0x81FAB5)) ST0 = (float)(ST0 / ws_fov()); }

/* float screen_x(int x) (0x682BA0): the 2D's x, in 1/16 units around 2048, to pixels. The 2D keeps a centered
 * 4:3 area; the elements meant to span the screen (ThirteenAG's list, by the call's return address) keep the
 * original mapping. */
static const uint32_t full_width_calls[] = {
    0x468B8A, 0x468BDF, 0x468C25, 0x468C71, 0x468E31, 0x468E78, 0x468EB7, 0x468F0C,
    0x47A684, 0x47A6D8, 0x47A726, 0x47A771, 0x47A7B9, 0x49FAF0, 0x5F6D27, 0x5F80F4,
};
void sub_00682BA0(void) {
    uint32_t from = MEM32(g_esp);
    int32_t x = (int32_t)ARG(0);
    int full = 0;
    for (size_t i = 0; i < sizeof full_width_calls / sizeof *full_width_calls; i++) full |= from == full_width_calls[i];
    /* the target's width: 0x402BA0 returns 0x72BFD0 when 0x72BFD8 is set (read here without a guest call,
     * which this function makes hundreds of times a frame), else asks 0x416900 */
    double w = (int32_t)(MEM32(0x72BFD8) ? MEM32(0x72BFD0) : guest_call(0x402BA0, 0, NULL, 0));
    double left = full ? 256.0 : 192.0 * ws_aspect(), scale = full ? 1.0 / 512 : 1.0 / (384.0 * ws_aspect());
    rt_fpush(w * (x * MEMF(0x68E6E0) - MEMF(0x68E6DC) + left) * scale);
    g_esp += 4;  /* ret: cdecl */
}

/* Cave 0x401ED8, called from 0x5F1D15 in place of `fstp [ecx-0x18]; fld st(0)`: the health indicator's
 * vertices keep their place in the 4:3 area at the right of the screen. */
void sub_00401ED8(void) {
    double x = rt_fpop();
    MEMF(g_ecx - 0x18) = (float)(x * ws_fov() + (rt_res_w - rt_res_h * 4.0 / 3.0));
    rt_fpush(ST0);
    g_esp += 4;
}

/* The pad's default bindings, (button << 8 | action) shorts at 0x7214E4 that the game copies when there is no
 * savedata/key.ini: laid out as in sh2-nx. Buttons are 0x0C + dinput.c's numbering (X A B Y LB RB LT RT Back
 * Start LS RS); actions 0 search view, 1 ready weapon, 2/3 strafe left/right, 4 map, 5 action, 6 dash, 7 light,
 * 8 pause, 9 zoom, 0x0A supplies, 0x0B inventory. The other 13 entries (stick, camera, menus) stay. */
static const uint16_t pad_defaults[12] = {
    0x0C06, 0x0D05, 0x0E07, 0x0F04,  /* Switch Y dash, A action, B light (and cancel), X map */
    0x1002, 0x1103, 0x1200, 0x1301,  /* L / R strafe, ZL search view, ZR ready weapon */
    0x150B, 0x1408, 0x160A, 0x1709,  /* + inventory, − pause (and skip), stick clicks supplies / zoom */
};

/* int can_do(what) (0x495B60): the pause menu (calls returning to 0x5E88E2 / 0x5E88F7) asks it whether Save (0x0D)
 * and Load (0x0E) are allowed, and it refuses while the screen fade (type 0x897E38, done flag 0x897E3C) runs. The
 * pause freezes the fade, so pausing during a fade-in (types 5, 9, 13: back from the save screen, a load or a door)
 * left Save / Load greyed out until the menu was closed and opened again. For the pause menu a fade-in counts as
 * done; fade-outs still refuse. */
extern void sub_00495B60_gen(void);
void sub_00495B60(void) {
    uint32_t from = MEM32(g_esp);
    uint8_t type = MEM8(0x897E38), done = MEM8(0x897E3C);
    int fade_in = type == 5 || type == 9 || type == 13;
    if (fade_in && (from == 0x5E88E2u || from == 0x5E88F7u)) MEM8(0x897E3C) = 1;
    sub_00495B60_gen();
    MEM8(0x897E3C) = done;
}

/* with log=1: the time the shadow volume builder (0x48E140) and the clipper (0x48C5B0) take, callees included,
 * logged with the frame split (d3d8.c) */
uint64_t sh3_time_shadow, sh3_time_clip;
extern void sub_0048E140_gen(void);
void sub_0048E140(void) {
    const uint64_t t = rt_ticks();
    sub_0048E140_gen();
    sh3_time_shadow += rt_ticks() - t;
}
extern void sub_0048C5B0_gen(void);
void sub_0048C5B0(void) {
    const uint64_t t = rt_ticks();
    sub_0048C5B0_gen();
    sh3_time_clip += rt_ticks() - t;
}

static int in_storeroom;  /* the hospital storeroom: the game's own 30 FPS (sub_00601CA0) */

/* The frame interval (0x5F15E0): once a frame the game sets how many 1/60 s ticks a frame lasts, 1 (60 FPS),
 * 2 (30 FPS) or 3, and the game moves that many ticks a frame. As shipped, one late frame dropped it to 30 FPS
 * for a second, so it kept falling back to 30; with the FusionFix byte in patch_exe.py it stays at one tick,
 * and a scene the console can't make in 16.7 ms (the flashlight's shadows) then ran at half speed. Here the
 * interval follows the time the frames really take to make, without the time asleep in the frame wait: up
 * when 8 of the last 12 frames needed more ticks than it gives, down after 30 frames in a row that needed fewer.
 * The modes that ask for one tick (bit 5 of 0x70E66A0, flag 0xBCC63E) are the game's own and stay as they are. */
extern void sub_005F15E0_gen(void);
void sub_005F15E0(void) {
    static uint64_t prev_t, prev_sleep;
    static uint8_t over_hist[12];
    static int hist_i, over_n, under_run, target = 1;
    const uint64_t now = rt_ticks(), slept = rt_sleep_ticks, hz = rt_ticks_per_sec();
    if (prev_t) {
        double work_ms = (double)((now - prev_t) - (slept - prev_sleep)) * 1000.0 / hz;
        int need = work_ms < 15.5 ? 1 : work_ms < 32.0 ? 2 : 3;
        int over = need > target;
        over_n += over - over_hist[hist_i];
        over_hist[hist_i] = (uint8_t)over;
        hist_i = (hist_i + 1) % 12;
        under_run = need < target ? under_run + 1 : 0;
        if (over_n >= 8 && target < 3) {
            target++;
            over_n = 0;
            memset(over_hist, 0, sizeof over_hist);
            under_run = 0;
        } else if (under_run >= 30 && target > 1) {
            target--;
            under_run = 0;
        }
    }
    prev_t = now;
    prev_sleep = slept;
    int own_mode = ((MEM32(0x70E66A0u) >> 5) & 1) || MEM8(0xBCC63Eu);
    sub_005F15E0_gen();
    if (in_storeroom || rt_fps_cap == 30) target = target < 2 ? 2 : target;  /* the storeroom, fpscap=30: two ticks a frame */
    if (!own_mode) {
        MEM32(0xBCC630u) = (uint32_t)target;
        MEM32(0x72C7E8u) = (uint32_t)target;  /* what 0x41B260 sets: the ticks the frame wait waits for */
    }
}

/* ---- variable frame time (ThirteenAG's SilentHill3.FusionFix, System.ixx) ----
 * The game moves in 1/60 s ticks and waits (0x41B2C0) for a whole number of them each frame, so a frame that
 * needs a little over 16.7 ms is shown at 30 FPS. Out of the in-engine cutscenes (0x81FAB5 == 2, whose animation,
 * camera and voices were timed for the native pacing) the wait is skipped and each frame moves the game by the
 * time that really passed, in fractions of a tick, which nearly all of the game reads as a float (fTicks); the
 * whole-tick counters still add up to the real time. Present paces those frames to 60 (d3d8.c).
 * The cutscenes keep whole ticks, but their wait is Present's too: the game's own overshot by about 0.3 ms a
 * frame (16.95 ms, 59 FPS), and each frame now moves the game by the whole ticks of the time that passed.
 * framerate=native in sh3.ini keeps the game's own pacing everywhere. */
/* The hospital storeroom (the mirror room, camera hu32.cam): its effects and sounds were timed for 30 FPS, so
 * there the game keeps its own pacing at two ticks a frame (PC Fix's LimitFPSInStoreroom; sub_00601CA0). */
static int variable_now(void) { return rt_variable_fps && MEM8(0x81FAB5) != 2 && !in_storeroom; }

extern void sub_0041B2C0_gen(void);
void sub_0041B2C0(void) {  /* the frame wait: an interval of 0 ticks returns at once */
    {   /* with log=1: the scene type and the game's own modes as they change (to tell menus apart) */
        static uint32_t last = 0xFFFFFFFFu;
        static int n;
        uint32_t now = MEM8(0x81FAB5) | MEM8(0x81FAB4) << 8 | ((MEM32(0x70E66A0u) >> 5) & 1) << 16 | (uint32_t)MEM8(0xBCC63Eu) << 24;
        if (now != last && n++ < 300)
            rt_log("mode: scene %u/%u, own bit %u, flag %u (frame %d)", now & 0xFF, now >> 8 & 0xFF, now >> 16 & 1, now >> 24, rt_frame);
        last = now;
    }
    rt_frame_variable = rt_variable_fps && !in_storeroom;
    if (rt_frame_variable) MEM32(0x72C7E8u) = 0;
    sub_0041B2C0_gen();
}

/* void set_ticks(int count) (0x60DA50): the frame's whole ticks in; out the tick count (0x70E67C0, copy
 * 0x70E67A4), the ticks as a float (0x70E67A8, copy 0x70E67B4), the frame's seconds (0x70E67AC) and its rate
 * (0x70E67C4). */
extern void sub_0060DA50_gen(void);
void sub_0060DA50(void) {
    static uint64_t prev;
    static double remainder, cut_remainder, tick_len = 1.0 / 60;
    const uint64_t now = rt_ticks();
    const double elapsed = prev ? (double)(now - prev) / (double)rt_ticks_per_sec() : 0.0;
    prev = now;
    if (!rt_variable_fps || in_storeroom) {
        sub_0060DA50_gen();
        return;
    }
    if (!variable_now()) {  /* a cutscene: whole ticks, rounded, the rest carried to the next frame */
        remainder = 0.0;
        cut_remainder += elapsed > 0 ? elapsed / tick_len : 1.0;
        int whole = (int)(cut_remainder + 0.5);
        if (whole < 1) whole = 1;
        if (whole > 3) { whole = 3; cut_remainder = 3.0; }  /* after a stall, no jump ahead */
        cut_remainder -= whole;
        ARG(0) = (uint32_t)whole;
        sub_0060DA50_gen();
        return;
    }
    cut_remainder = 0.0;
    ARG(0) = 1;  /* the debug pause and the 50 Hz mode decide as before */
    sub_0060DA50_gen();
    if (MEMF(0x70E67A8u) <= 0.0f) return;  /* paused */
    const double tick = MEMF(0x70E67ACu);  /* one tick in seconds: 1/60, or 1/50 in the 50 Hz mode */
    if (tick > 0) tick_len = tick;
    double frame_ticks = tick > 0 ? elapsed / tick : 1.0;
    if (frame_ticks < 0.01) frame_ticks = 0.01;
    if (frame_ticks > 3.0) frame_ticks = 3.0;  /* a long stall doesn't make the game jump ahead */
    /* a frame within 3% of a whole tick count is exactly that many ticks, as the game's own pacing gives: the
     * menus took one press twice with ticks of 1.003 */
    {
        const double n = floor(frame_ticks + 0.5);
        if (n >= 1 && fabs(frame_ticks - n) < 0.03 * n) frame_ticks = n;
    }
    /* whole ticks rounded, the rest (within half a tick) carried: frames paced at 1/60 s are a tick each, where
     * truncating sat on a tick's edge and gave some frames two ticks and the next none, and the menus took one
     * press twice */
    remainder += frame_ticks;
    const int whole = (int)floor(remainder + 0.5);
    remainder -= whole;
    MEM32(0x70E67C0u) = (uint32_t)whole;
    MEM32(0x70E67A4u) = (uint32_t)whole;
    MEMF(0x70E67A8u) = (float)frame_ticks;
    MEMF(0x70E67B4u) = (float)frame_ticks;
    MEMF(0x70E67ACu) = (float)(frame_ticks * tick);
    MEMF(0x70E67C4u) = (float)(1.0 / (frame_ticks * tick));
}

/* int movie_start(const char *path) (0x404B40): the FMVs are played here (src/win32/movie.c); the game's own
 * start then cannot build its DirectShow graph and goes on as after the movie. */
extern void sub_00404B40_gen(void);
int movie_play(const char *guest_path);
void sub_00404B40(void) {
    /* The PC release points the opening's slot (movie 1, at New Game) at data/arc.000, which is no movie, so the
     * opening (data/movie/op.000, on the disc all the same) never played: it plays here. */
    const char *path = ARG(0) ? GSTR(ARG(0)) : NULL;
    if (path) {
        /* the slot's name, whatever its case and slashes */
        char norm[64];
        size_t n = 0;
        for (; path[n] && n < sizeof norm - 1; n++) norm[n] = path[n] == '\\' ? '/' : (char)tolower((unsigned char)path[n]);
        norm[n] = 0;
        if (n >= 7 && !strcmp(norm + n - 7, "arc.000")) path = "data/movie/op.000";
        movie_play(path);
    }
    sub_00404B40_gen();
}

/* ---- the flashlight's shadow volumes, native ----
 * The volumes are built on the CPU every frame (0x48E140 and its kin), through two small functions called
 * millions of times a minute; lifted, their x87 code runs through the emulated register stack. These are the same
 * computations in plain float arithmetic: each x87 operation rounded to float (the game runs the FPU at 24 bits),
 * without fused multiply-adds. */
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
static inline float *gvec(uint32_t va) { return (float *)GPTR(va); }

/* int add_quad(const float *a, *b, *c, *d) (0x48C4E0): the triangles a b c and a c d onto the vertex buffer
 * at [0xB5445C], counted in 0xB544A0; full at 0x8000 / 2 vertices. */
void sub_0048C4E0(void) {
    uint32_t n = MEM32(0xB544A0u), dst = MEM32(0xB5445Cu);
    if ((int32_t)((n * 3 + 3) * 2) > 0x8000) {
        g_eax = dst;
        g_esp += 4;  /* ret: cdecl */
        return;
    }
    const uint32_t src[6] = {ARG(0), ARG(1), ARG(2), ARG(0), ARG(2), ARG(3)};
    for (int i = 0; i < 6; i++) memcpy(GPTR(dst + 12 * i), GPTR(src[i]), 12);
    MEM32(0xB5445Cu) = dst + 72;
    MEM32(0xB544A0u) = n + 1;
    g_eax = n + 1;
    g_esp += 4;
}

/* int extrude(float *out, const float *p0, const float *p1) (0x48C290): where the edge p0 -> p1 meets the far
 * plane z = K (returns 1), or p1 moved along the edge by a set length (returns 0 when K < p1.z, else 2). */
void sub_0048C290(void) {
    float *out = gvec(ARG(0));
    const float *p0 = gvec(ARG(1)), *p1 = gvec(ARG(2));
    const float K = MEMF(0x72C26Cu) * MEMF(0x6909F4u), zero = MEMF(0x68A868u);
    const float dx = p1[0] - p0[0], dy = p1[1] - p0[1], dz = p1[2] - p0[2];
    const float t = MEMF(0x68EBACu) * dz;
    if (dz < zero && p1[2] > K && (fabsf(dx) < t || fabsf(dy) < t)) {
        const float r = MEMF(0x68A754u) / dz;
        const float kz0 = K - p0[2], z1k = p1[2] - K;
        const float x = kz0 * p1[0] + z1k * p0[0];
        const float y = z1k * p0[1] + kz0 * p1[1];
        out[0] = x * r;
        out[1] = y * r;
        out[2] = K;
        g_eax = 1;
    } else {
        const float len = sqrtf((dy * dy + dx * dx) + dz * dz);
        const float s = len == zero ? MEMF(0x68A754u) : MEMF(0x690010u) / len;
        out[0] = dx * s + p1[0];
        out[1] = dy * s + p1[1];
        out[2] = s * dz + p1[2];
        g_eax = (K < p1[2] || K != K || p1[2] != p1[2]) ? 0 : 2;
    }
    g_esp += 4;
}
/* ---- D3DX's vector and matrix routines, native ----
 * D3DX reaches them through a table it fills for the CPU it finds (0x6487AA); these are the routines it puts
 * there, done in the same order: each x87 operation rounded to float (the game runs the FPU at 24 bits), no fused
 * multiply-adds, so the results are the same bits. 32 and 10 million calls in a profiled run. */

/* D3DXVECTOR4 *D3DXVec3Transform(out, const D3DXVECTOR3 *v, const D3DXMATRIX *m) (stub 0x62A874, 0x6483A7) */
void sub_0062A874(void) {
    const uint32_t out = MEM32(g_esp + 4), v = MEM32(g_esp + 8), m = MEM32(g_esp + 12);
    const float x = MEMF(v), y = MEMF(v + 4), z = MEMF(v + 8);
    float r[4];
    for (int c = 0; c < 4; c++)
        r[c] = ((x * MEMF(m + 4 * c) + y * MEMF(m + 16 + 4 * c)) + z * MEMF(m + 32 + 4 * c)) + MEMF(m + 48 + 4 * c);
    for (int c = 0; c < 4; c++) MEMF(out + 4 * c) = r[c];
    g_eax = out;
    g_esp += 16;  /* ret 0xC */
}

/* D3DXMATRIX *D3DXMatrixMultiply(out, const D3DXMATRIX *a, const D3DXMATRIX *b) (stub 0x62AF9C, 0x648639):
 * out[i][j] = (a[i][0] b[0][j] + a[i][2] b[2][j]) + (a[i][1] b[1][j] + a[i][3] b[3][j]); out may be a or b. */
void sub_0062AF9C(void) {
    const uint32_t out = MEM32(g_esp + 4), a = MEM32(g_esp + 8), b = MEM32(g_esp + 12);
    float A[16], B[16], R[16];
    memcpy(A, GPTR(a), sizeof A);
    memcpy(B, GPTR(b), sizeof B);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            const float p0 = A[4 * i] * B[j], p1 = A[4 * i + 1] * B[4 + j], p2 = A[4 * i + 2] * B[8 + j],
                        p3 = A[4 * i + 3] * B[12 + j];
            R[4 * i + j] = (p0 + p2) + (p1 + p3);
        }
    memcpy(GPTR(out), R, sizeof R);
    g_eax = out;
    g_esp += 16;  /* ret 0xC */
}
#pragma GCC pop_options

/* ---- fixes from Silent Hill 3 PC Fix 2.9.0 by Steam006 ----
 * Found by reading what its Silent_Hill_3_PC_Fix.dll does to sh3.exe and done here the port's way. */
#include "pcfix_text.h"
int sh3_fog_complexity = 170, sh3_sh2_eggs = 1, sh3_low_health_cube = 1;  /* fog=, sh2eggs=, lowhealthcube= in sh3.ini */
int sh3_rumble_scale = 300;  /* rumble= in sh3.ini, percent (dinput.c) */

static int name_is(const char *path, const char *name) {
    size_t lp = strlen(path), ln = strlen(name);
    return lp >= ln && !strcasecmp(path + lp - ln, name) && (lp == ln || path[lp - ln - 1] == '/' || path[lp - ln - 1] == '\\');
}

/* ---- replacement files (replace/ next to the NRO) ----
 * A file of the game's archives is read from replace/ when it is there, at any size: replace/<name as the game names
 * it> (data/pic/... and so on) or replace/<file name>. Textures, models, text and sounds can be modded without
 * rebuilding the archives (as PC Fix's ReplaceFiles). The archive file object (CreateFileStructClass, 0x6068F0)
 * keeps its read position at +0x10 and its size at +0x14, which the game sizes its buffer by. */
static char replace_path[16][256];  /* per file object slot (its byte at +4): the replacement, or "" */
static int replace_slot(uint32_t fs) { uint32_t i = MEM8(fs + 4); return i < 16 ? (int)i : -1; }

extern void sub_006068F0_gen(void);
void sub_006068F0(void) {  /* file object for an archive file name, or 0 */
    sub_006068F0_gen();
    uint32_t fs = g_eax;
    int slot = fs ? replace_slot(fs) : -1;
    if (slot < 0) return;
    replace_path[slot][0] = 0;
    static int have_dir = -1;  /* no replace/ folder: no lookups while areas load */
    struct stat st;
    if (have_dir < 0) have_dir = stat("replace", &st) == 0 && S_ISDIR(st.st_mode);
    if (!have_dir || !MEM32(fs + 8)) return;
    const char *name = GSTR(MEM32(fs + 8)), *base = strrchr(name, '/');
    const char *b2 = strrchr(name, '\\');
    if (!base || (b2 && b2 > base)) base = b2;
    base = base ? base + 1 : name;
    char p[256];
    for (int pass = 0; pass < 2; pass++) {
        snprintf(p, sizeof p, "replace/%s", pass ? base : name);
        for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
        if (stat(p, &st) == 0 && S_ISREG(st.st_mode)) {
            snprintf(replace_path[slot], sizeof replace_path[slot], "%s", p);
            rt_log("replace: %s from %s (%lld bytes, was %u)", name, p, (long long)st.st_size, MEM32(fs + 0x14));
            MEM32(fs + 0x14) = (uint32_t)st.st_size;
            return;
        }
    }
}

/* Reads a replaced file's bytes at the object's position into g_eax's count; 1 if the object has a replacement. */
static int replace_read(uint32_t fs, uint32_t buf, uint32_t size) {
    int slot = replace_slot(fs);
    if (slot < 0 || !replace_path[slot][0]) return 0;
    uint32_t pos = MEM32(fs + 0x10), total = MEM32(fs + 0x14), n = 0;
    FILE *f = fopen(replace_path[slot], "rb");
    if (f && pos < total) {
        if (size > total - pos) size = total - pos;
        fseek(f, pos, SEEK_SET);
        n = (uint32_t)fread(GPTR(buf), 1, size, f);
        MEM32(fs + 0x10) = pos + n;
    }
    if (f) fclose(f);
    g_eax = n;
    return 1;
}

/* int ArcFile::Read(buffer, size) (0x608F80, thiscall), the archive file object's read, which every way of
 * reading a file of the archives comes to: a replaced file is read from replace/. */
extern void sub_00608F80_gen(void);
void sub_00608F80(void) {
    if (replace_read(g_ecx, MEM32(g_esp + 4), MEM32(g_esp + 8))) { g_esp += 12; return; }  /* ret 8 */
    sub_00608F80_gen();
}

/* int SH3ReadFile(handle, buffer, size) (0x601CA0): a file of the game's archives into memory. After it:
 * the English text fixes (Hope House is Wish House, typos, a line the English sewer missed), each only where the
 * text still has the original bytes, so a translation is left alone; and the storeroom's pacing switch. */
extern void sub_00601CA0_gen(void);
void sub_00601CA0(void) {
    uint32_t handle = ARG(0), buf = ARG(1), size = ARG(2);
    uint32_t fs = handle && buf && (int32_t)size > 0 ? guest_call(0x6068B0u, 1, &handle, 0) : 0;
    sub_00601CA0_gen();  /* replaced files are read by sub_00608F80 */
    if (!fs || !MEM32(fs + 8)) return;
    const char *name = GSTR(MEM32(fs + 8));
    if (name_is(name, "hu32.cam")) in_storeroom = 1;
    else if (name_is(name, "hu21.cam") || name_is(name, "sys_title.tex")) in_storeroom = 0;
    for (size_t i = 0; i < sizeof text_fixes / sizeof *text_fixes; i++) {
        const TextFix *t = &text_fixes[i];
        if (t->off + t->len > size || !name_is(name, t->file)) continue;
        if (!memcmp(GPTR(buf + t->off), t->orig, t->len)) memcpy(GPTR(buf + t->off), t->repl, t->len);
    }
}

/* int fog_detail(texture) (0x4CB500): the width of a texture, from which the fog's complexity follows. PC Fix
 * returns 170 instead, finer fog (FogComplexity); fog=0 in sh3.ini keeps the game's. */
extern void sub_004CB500_gen(void);
void sub_004CB500(void) {
    sub_004CB500_gen();
    if (sh3_fog_complexity > 0) g_eax = (uint32_t)sh3_fog_complexity;
}

/* Called once after sh3.exe is loaded: the variables tools/patch_exe.py points code at. */
void game_init(void) {
    host_arena_commit(0x0EC00000u, 0x1000);
    MEMF(0x0EC00000u) = ws_aspect() > 1.5 ? 0.0f : 0.5f;  /* cutscene borders: none on a wide screen */
    /* logos and credits pictures (patch_exe.py): the left edge of the 4:3 area, which the right edge is
     * the target's width minus; on a 4:3 screen 0.5, as the game had */
    double inset = (rt_res_w - rt_res_h * 4.0 / 3.0) / 2;
    MEMF(0x0EC00004u) = inset > 0.5 ? (float)inset : 0.5f;
    rt_logo_left_x = inset > 0.5 ? (float)(inset - 0.5) : -0.5f;
    memcpy(GPTR(0x7214E4), pad_defaults, sizeof pad_defaults);
    /* PC Fix's NewLowHealthWarning: the low health icon's table cleared, a small cube in its place */
    if (sh3_low_health_cube) memset(GPTR(0x71FA40u), 0, 0x30);
}

/* Indirect calls and the dispatch table reach the generated bodies (sub_X_gen) of wrapped functions: calls
 * by address are routed here first. */
recomp_func_t recomp_lookup_manual(uint32_t va) {
    switch (va) {
    case 0x00661D20u: return sub_00661D20;
    case 0x0066F9C0u: return sub_0066F9C0;
    case 0x004193A0u: return sub_004193A0;
    case 0x00419760u: return sub_00419760;
    case 0x00416AE0u: return sub_00416AE0;
    case 0x00416B70u: return sub_00416B70;
    case 0x0043AB80u: return sub_0043AB80;
    case 0x0043ABC0u: return sub_0043ABC0;
    case 0x00682BA0u: return sub_00682BA0;
    case 0x00401ED8u: return sub_00401ED8;
    case 0x00495B60u: return sub_00495B60;
    case 0x005F15E0u: return sub_005F15E0;
    case 0x0041B2C0u: return sub_0041B2C0;
    case 0x00404B40u: return sub_00404B40;
    case 0x0048C4E0u: return sub_0048C4E0;
    case 0x0048C290u: return sub_0048C290;
    case 0x0048E140u: return sub_0048E140;
    case 0x0048C5B0u: return sub_0048C5B0;
    case 0x0060DA50u: return sub_0060DA50;
    case 0x00601CA0u: return sub_00601CA0;
    case 0x006068F0u: return sub_006068F0;
    case 0x00608F80u: return sub_00608F80;
    case 0x0062A874u: return sub_0062A874;
    case 0x0062AF9Cu: return sub_0062AF9C;
    case 0x004CB500u: return sub_004CB500;
    }
    return NULL;
}
