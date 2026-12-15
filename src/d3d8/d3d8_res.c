/* Textures, surfaces and buffers. The game locks a guest memory copy; GL work happens lazily on the
 * render thread (at bind or draw time), so a loader thread may create and fill resources. */
#include "d3d8.h"
#include <stdlib.h>

static Res *table[1 << 16];
static uint32_t next_slot = 1;

/* NULL for NULL, and for anything that is not a live resource object (a released texture the game
 * still has bound, say), which is logged once. */
Res *res_of(uint32_t obj) {
    if (!obj) return NULL;
    uint32_t slot = MEM32(obj + 4);
    Res *r = slot < (1u << 16) ? table[slot] : NULL;
    if (r && r->obj == obj) return r;
    static uint32_t warned;
    if (warned != obj) rt_log("D3D: %08X is not a live resource (slot %08X)", obj, slot), warned = obj;
    return NULL;
}

/* ---- formats ---- */
typedef struct { uint32_t fmt; int bpp, block; GLenum ifmt, gfmt, type; GLint swz[4]; } Fmt;
#define RGBA {GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA}
#define RGB1 {GL_RED, GL_GREEN, GL_BLUE, GL_ONE}
static const Fmt fmts[] = {
    {FMT_A8R8G8B8, 4, 0, GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE, RGBA},
    {FMT_X8R8G8B8, 4, 0, GL_RGBA8, GL_BGRA, GL_UNSIGNED_BYTE, RGB1},
    {FMT_R5G6B5, 2, 0, GL_RGB565, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, RGB1},
    {FMT_X1R5G5B5, 2, 0, GL_RGB5_A1, GL_BGRA, GL_UNSIGNED_SHORT_1_5_5_5_REV, RGB1},
    {FMT_A1R5G5B5, 2, 0, GL_RGB5_A1, GL_BGRA, GL_UNSIGNED_SHORT_1_5_5_5_REV, RGBA},
    {FMT_A4R4G4B4, 2, 0, GL_RGBA4, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4_REV, RGBA},
    {FMT_X4R4G4B4, 2, 0, GL_RGBA4, GL_BGRA, GL_UNSIGNED_SHORT_4_4_4_4_REV, RGB1},
    {FMT_A8, 1, 0, GL_R8, GL_RED, GL_UNSIGNED_BYTE, {GL_ZERO, GL_ZERO, GL_ZERO, GL_RED}},
    {FMT_L8, 1, 0, GL_R8, GL_RED, GL_UNSIGNED_BYTE, {GL_RED, GL_RED, GL_RED, GL_ONE}},
    {FMT_A8L8, 2, 0, GL_RG8, GL_RG, GL_UNSIGNED_BYTE, {GL_RED, GL_RED, GL_RED, GL_GREEN}},
    {FMT_V8U8, 2, 0, GL_RG8_SNORM, GL_RG, GL_BYTE, {GL_RED, GL_GREEN, GL_ONE, GL_ONE}},
    {FMT_P8, 1, 0, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, RGBA},  /* expanded through the palette */
    {FMT_DXT1, 0, 8, 0x83F1, 0, 0, RGBA},
    {FMT_DXT2, 0, 16, 0x83F2, 0, 0, RGBA},
    {FMT_DXT3, 0, 16, 0x83F2, 0, 0, RGBA},
    {FMT_DXT4, 0, 16, 0x83F3, 0, 0, RGBA},
    {FMT_DXT5, 0, 16, 0x83F3, 0, 0, RGBA},
    {FMT_D16, 2, 0, GL_DEPTH24_STENCIL8, 0, 0, RGBA}, {FMT_D16_LOCKABLE, 2, 0, GL_DEPTH24_STENCIL8, 0, 0, RGBA},
    {FMT_D24S8, 4, 0, GL_DEPTH24_STENCIL8, 0, 0, RGBA}, {FMT_D24X8, 4, 0, GL_DEPTH24_STENCIL8, 0, 0, RGBA},
    {FMT_D24X4S4, 4, 0, GL_DEPTH24_STENCIL8, 0, 0, RGBA}, {FMT_D32, 4, 0, GL_DEPTH24_STENCIL8, 0, 0, RGBA},
    {FMT_D15S1, 2, 0, GL_DEPTH24_STENCIL8, 0, 0, RGBA},
};
static const Fmt *fmt_info(uint32_t f) {
    for (size_t i = 0; i < sizeof fmts / sizeof *fmts; i++)
        if (fmts[i].fmt == f) return &fmts[i];
    rt_fatal("unsupported D3D format %u (0x%08X)", f, f);
}
static int is_depth_fmt(uint32_t f) { return f >= FMT_D16_LOCKABLE && f <= FMT_D16; }

static void level_size(const Fmt *f, uint32_t w, uint32_t h, uint32_t *pitch, uint32_t *size) {
    if (f->block) {
        *pitch = (w + 3) / 4 * f->block;
        *size = *pitch * ((h + 3) / 4);
    } else {
        *pitch = w * f->bpp;
        *size = *pitch * h;
    }
}

/* ---- objects ---- */
static uint32_t vt_tex, vt_cube, vt_surf, vt_vb, vt_ib;

static Res *new_res(int kind, uint32_t vtable) {
    uint32_t slot = 0;
    for (uint32_t i = 0; i < (1u << 16) && !slot; i++) {
        uint32_t s = (next_slot + i) & 0xFFFF;
        if (s && !table[s]) slot = s;
    }
    if (!slot) rt_fatal("too many D3D resources");
    next_slot = slot + 1;
    Res *r = calloc(1, sizeof *r);
    r->kind = kind;
    r->refs = 1;
    r->obj = com_new(vtable, 16);
    MEM32(r->obj + 4) = slot;
    table[slot] = r;
    return r;
}

static void free_res(Res *r) {
    if (r->tex && !r->parent) glDeleteTextures(1, &r->tex);
    if (r->buf) glDeleteBuffers(1, &r->buf);
    if (r->mem) gfree(r->mem);
    for (int f = 0; f < 6; f++)
        for (int l = 0; l < 14; l++)
            if (r->surf[f][l]) free_res(res_of(r->surf[f][l]));
    table[MEM32(r->obj + 4)] = NULL;
    gfree(r->obj);
    free(r);
}

void res_addref(uint32_t obj) {
    Res *r = res_of(obj);
    if (!r) return;
    if (r->parent) r = r->parent;  /* a texture level shares its texture's count */
    r->refs++;
}
void res_release(uint32_t obj) {
    Res *r = res_of(obj);
    if (!r) return;
    if (r->parent) r = r->parent;
    /* ponytail: objects are freed at zero, but GL names deleted off the render thread would leak;
     * all game releases seen so far come from the render thread. */
    if (--r->refs == 0) free_res(r);
}

uint32_t res_surface(uint32_t w, uint32_t h, uint32_t fmt, int is_rt, int is_depth) {
    Res *r = new_res(RES_SURFACE, vt_surf);
    r->fmt = fmt;
    r->w = w;
    r->h = h;
    r->is_rt = is_rt;
    r->is_depth = is_depth || is_depth_fmt(fmt);
    level_size(fmt_info(fmt), w, h, &r->pitch, &r->size);
    if (!r->is_rt && !r->is_depth) r->mem = galloc(r->size);  /* image surfaces live in guest memory only */
    return r->obj;
}

uint32_t res_texture(uint32_t w, uint32_t h, uint32_t levels, uint32_t usage, uint32_t fmt, uint32_t pool, int cube) {
    Res *t = new_res(cube ? RES_CUBE : RES_TEXTURE, cube ? vt_cube : vt_tex);
    uint32_t max = 1;
    while ((w >> max) || (h >> max)) max++;
    if (!levels || levels > max) levels = max;
    if (levels > 14) levels = 14;
    *t = (Res){t->kind, t->obj, 1, fmt, usage, pool, w, h, levels};
    t->is_rt = usage & 1;
    t->is_depth = (usage & 2) || is_depth_fmt(fmt);
    const Fmt *f = fmt_info(fmt);
    for (int face = 0; face < (cube ? 6 : 1); face++)
        for (uint32_t l = 0; l < levels; l++) {
            Res *s = new_res(RES_SURFACE, vt_surf);
            s->fmt = fmt;
            s->w = w >> l ? w >> l : 1;
            s->h = h >> l ? h >> l : 1;
            s->parent = t;
            s->level = l;
            s->face = face;
            s->is_rt = t->is_rt;
            s->is_depth = t->is_depth;
            level_size(f, s->w, s->h, &s->pitch, &s->size);
            if (!s->is_rt && !s->is_depth) s->mem = galloc(s->size);
            t->surf[face][l] = s->obj;
        }
    return t->obj;
}

uint32_t res_buffer(int kind, uint32_t size, uint32_t usage, uint32_t fmt_or_fvf, uint32_t pool) {
    Res *b = new_res(kind, kind == RES_VB ? vt_vb : vt_ib);
    b->size = size;
    b->usage = usage;
    b->fmt = fmt_or_fvf;
    b->pool = pool;
    b->mem = galloc(size);
    b->dirty = 1;
    return b->obj;
}

/* ---- bigger render targets (rtscale= in sh3.ini) ----
 * The game draws its whole scene into a 512x512 texture, runs its effects through 256x256 ones and stretches the
 * result over the screen, so at 1080p the 3D image was a 512-pixel one blown up. Render targets of 128x128 and up
 * and the depth surfaces the game makes get GL textures this many times bigger; the game still sees their D3D
 * size (descriptions, locks, viewports), and the viewport, scissor, copies and locks are scaled in between. */
int d3d_rt_scale = 1;
static int scene_scale(void) {
    int k = rt_scene_scale > 0 ? rt_scene_scale : (int)((rt_res_h + 180) / 360);  /* auto: 720p x2, 1080p x3, 1440p x4 */
    return k < 1 ? 1 : k > 4 ? 4 : k;
}
static int scale_of(Res *s) {
    Res *t = s->parent ? s->parent : s;
    return t->scale > 1 ? t->scale : 1;
}
void res_scale_target(uint32_t obj) {
    Res *r = res_of(obj);
    int k = scene_scale();
    if (!r || k < 2 || r->kind == RES_CUBE || r->w < 16 || r->h < 16) return;
    /* the small ones (the status screen's 64x64, PC Fix's StatusScreenResolution) to at least 512 */
    uint32_t side = r->w < r->h ? r->w : r->h;
    if (side < 128) k = (int)((512 + side - 1) / side) > 16 ? 16 : (int)((512 + side - 1) / side);
    static int logged;
    if (!logged++) rt_log("render targets: drawn x%d", k);
    r->scale = k;
    for (uint32_t l = 0; l < 14; l++)
        if (r->surf[0][l]) res_of(r->surf[0][l])->scale = k;
}

/* ---- GL side ---- */

static GLenum face_target(Res *t, int face) {
    return t->kind == RES_CUBE ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + face : GL_TEXTURE_2D;
}

/* Creates the GL texture of a texture or standalone surface, with every level allocated. */
static void gl_ensure(Res *t) {
    if (t->tex) return;
    const Fmt *f = fmt_info(t->fmt);
    GLenum target = t->kind == RES_CUBE ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
    glGenTextures(1, &t->tex);
    gl_tex_epoch++, glBindTexture(target, t->tex);
    uint32_t levels = t->kind == RES_SURFACE ? 1 : t->levels;
    glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, levels - 1);
    glTexParameteriv(target, GL_TEXTURE_SWIZZLE_RGBA, f->swz);
    const uint32_t k = (uint32_t)scale_of(t), bw = t->w * k, bh = t->h * k;
    for (int face = 0; face < (t->kind == RES_CUBE ? 6 : 1); face++)
        for (uint32_t l = 0; l < levels; l++) {
            uint32_t w = bw >> l ? bw >> l : 1, h = bh >> l ? bh >> l : 1, pitch, size;
            if (t->is_depth)
                glTexImage2D(face_target(t, face), l, GL_DEPTH24_STENCIL8, w, h, 0, GL_DEPTH_STENCIL,
                             GL_UNSIGNED_INT_24_8, NULL);
            else if (f->block) {
                level_size(f, w, h, &pitch, &size);
                glCompressedTexImage2D(face_target(t, face), l, f->ifmt, w, h, 0, size, NULL);
            } else glTexImage2D(face_target(t, face), l, f->ifmt, w, h, 0, f->gfmt, f->type, NULL);
        }
}

static GLuint surface_tex(Res *s) { if (s->parent) { gl_ensure(s->parent); return s->parent->tex; } gl_ensure(s); return s->tex; }

/* Scaled targets: their D3D-sized image goes through a scratch texture, stretched by a blit. */
static GLuint scr_tex, scr_fb[2];
static uint32_t scr_w, scr_h;
static GLenum scr_ifmt;
static void scratch(uint32_t w, uint32_t h, GLenum ifmt) {
    if (!scr_tex) { glGenTextures(1, &scr_tex); glGenFramebuffers(2, scr_fb); }
    gl_tex_epoch++, glBindTexture(GL_TEXTURE_2D, scr_tex);
    if (scr_w != w || scr_h != h || scr_ifmt != ifmt) {
        glTexImage2D(GL_TEXTURE_2D, 0, ifmt, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        scr_w = w, scr_h = h, scr_ifmt = ifmt;
    }
}
static void rebind_fbo(void);
/* D3D-sized pixels (x, y, w, h in D3D units, rows of row_len pixels) into a scaled target's level. */
static void upload_scaled(Res *s, int x, int y, int w, int h, const void *px, int row_len) {
    const Fmt *f = fmt_info(s->fmt);
    const int k = scale_of(s);
    scratch(w, h, f->ifmt);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, row_len);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, f->gfmt, f->type, px);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, scr_fb[0]);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, scr_tex, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, scr_fb[1]);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface_tex(s), s->level);
    glDisable(GL_SCISSOR_TEST);
    glBlitFramebuffer(0, 0, w, h, x * k, y * k, (x + w) * k, (y + h) * k, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    rebind_fbo();
}

/* Uploads one level from its guest copy. */
static void upload_level(Res *t, Res *s) {
    const Fmt *f = fmt_info(s->fmt);
    GLenum target = face_target(t, s->face);
    if (scale_of(s) > 1 && !f->block && s->fmt != FMT_P8) {  /* a locked render target texture */
        d3d_stats.tex_uploads++;
        upload_scaled(s, 0, 0, s->w, s->h, GPTR(s->mem), s->w);
        s->dirty = 0;
        return;
    }
    d3d_stats.tex_uploads++;
    d3d_stats.tex_bytes += s->size;
    gl_tex_epoch++, glBindTexture(t->kind == RES_CUBE ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, t->tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (f->block) glCompressedTexSubImage2D(target, s->level, 0, 0, s->w, s->h, f->ifmt, s->size, GPTR(s->mem));
    else if (s->fmt == FMT_P8) {
        /* The indices through the current palette. PALETTEENTRY is R,G,B,flags in memory, and flags
         * is the alpha (D3DPTEXTURECAPS_ALPHAPALETTE, as on the GeForce-class cards the game was made
         * for); it used to be forced opaque, which turns any alpha-masked P8 texture into solid blocks
         * (issue #1, Heather's hair in the real-time cutscenes). A palette with no alpha set at all is
         * opaque, not invisible. */
        uint32_t *rgba = malloc(4u * s->w * s->h);
        const uint8_t *src = GPTR(s->mem);
        static const uint32_t none[256];
        const uint32_t *pal = dev->palette[dev->cur_palette] ? dev->palette[dev->cur_palette] : none;
        uint32_t has_alpha = 0;
        for (int i = 0; i < 256; i++) has_alpha |= pal[i] & 0xFF000000u;
        uint32_t opaque = has_alpha ? 0 : 0xFF000000u;
        for (uint32_t i = 0; i < s->w * s->h; i++) rgba[i] = pal[src[i]] | opaque;
        glTexSubImage2D(target, s->level, 0, 0, s->w, s->h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        free(rgba);
    } else glTexSubImage2D(target, s->level, 0, 0, s->w, s->h, f->gfmt, f->type, GPTR(s->mem));
    s->dirty = 0;
}

void res_upload_dirty(Res *t) {
    gl_ensure(t);
    if (t->fmt == FMT_P8) {
        /* D3D resolves a paletted texture at draw time, with the palette then current: a GL copy
         * expanded under another palette, or one SetPaletteEntries has changed since, is redone. */
        uint32_t ver = dev->pal_version[dev->cur_palette];
        if (t->pal_idx != dev->cur_palette || t->pal_ver != ver) {
            t->pal_idx = dev->cur_palette;
            t->pal_ver = ver;
            t->dirty = 1;
            for (int face = 0; face < (t->kind == RES_CUBE ? 6 : 1); face++)
                for (uint32_t l = 0; l < t->levels; l++) res_of(t->surf[face][l])->dirty = 1;
        }
    }
    if (!t->dirty) return;
    t->dirty = 0;
    for (int face = 0; face < (t->kind == RES_CUBE ? 6 : 1); face++)
        for (uint32_t l = 0; l < t->levels; l++) {
            Res *s = res_of(t->surf[face][l]);
            if (s->dirty) upload_level(t, s);
        }
}

static void mark_dirty(Res *s) {
    s->dirty = 1;
    if (s->parent) s->parent->dirty = 1;
}

/* A depth surface smaller than the render target clips a GL framebuffer to their intersection, where D3D8
 * drivers drew the whole target: SH3 renders its scene into 512x512 with the 640x480 auto depth, which left
 * the bottom 32 rows black. Such a pass gets a depth texture as big as both instead.
 * ponytail: one spare, re-made when the size changes. */
static GLuint spare_depth(uint32_t w, uint32_t h) {
    static GLuint tex;
    static uint32_t sw, sh;
    if (!tex || sw != w || sh != h) {
        if (!tex) glGenTextures(1, &tex);
        gl_tex_epoch++, glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, w, h, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
        sw = w;
        sh = h;
    }
    return tex;
}

/* ---- MSAA on the back buffer (msaa= in sh3.ini) ----
 * The back buffer is drawn into multisampled renderbuffers of its size, color and depth-stencil, and resolved into
 * its texture before anything reads that: Present, a copy or lock, another target (whose depth may be the auto
 * depth: it gets the resolved depth too). The other render targets stay single-sampled. A write into the texture
 * around the renderbuffers (a copy to the back buffer, a locked one) turns MSAA off until the next full clear. */
static GLuint ms_fbo, ms_color, ms_depth, ms_resolve_fbo;
static uint32_t ms_w, ms_h;
static int ms_samples, ms_bound, ms_dirty, ms_stale, ms_failed, ms_depth_on;
void gl_state_invalidate(void);  /* d3d8.c */

static int ms_ready(Res *bb) {
    if (rt_msaa < 2 || ms_failed) return 0;
    if (ms_fbo && ms_w == bb->w && ms_h == bb->h) return 1;
    if (!ms_fbo) {
        GLint max = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &max);
        ms_samples = rt_msaa < max ? rt_msaa : max;
        if (ms_samples < 2) { ms_failed = 1; rt_log("msaa: not available (max samples %d)", max); return 0; }
        glGenFramebuffers(1, &ms_fbo);
        glGenFramebuffers(1, &ms_resolve_fbo);
        glGenRenderbuffers(1, &ms_color);
        glGenRenderbuffers(1, &ms_depth);
    }
    ms_w = bb->w;
    ms_h = bb->h;
    glBindRenderbuffer(GL_RENDERBUFFER, ms_color);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, ms_samples, GL_RGBA8, ms_w, ms_h);
    glBindRenderbuffer(GL_RENDERBUFFER, ms_depth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, ms_samples, GL_DEPTH24_STENCIL8, ms_w, ms_h);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, ms_fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, ms_color);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ms_depth);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        rt_log("msaa: framebuffer incomplete %04X, off", st);
        ms_failed = 1;
        return 0;
    }
    /* Self-test: a known color cleared into the renderbuffer must come out of a resolve into the back buffer's
     * texture; if the driver drops the resolve, the game would show a frozen image, so MSAA stays off. */
    Res *bb_t = bb;
    while (glGetError() != GL_NO_ERROR) {}
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, ms_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, ms_resolve_fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface_tex(bb_t), 0);
    glBlitFramebuffer(0, 0, ms_w, ms_h, 0, 0, ms_w, ms_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum err = glGetError();
    uint8_t px[4] = {0};
    glBindFramebuffer(GL_READ_FRAMEBUFFER, ms_resolve_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(ms_w / 2, ms_h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, ms_resolve_fbo);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);  /* the back buffer starts black, as before */
    gl_state_invalidate();
    glBindFramebuffer(GL_FRAMEBUFFER, dev->fbo);
    int ok = !err && abs(px[0] - 64) < 4 && abs(px[1] - 128) < 4 && abs(px[2] - 191) < 4;
    rt_log("msaa: %d samples at %ux%u, resolve test %s (error %04X, pixel %u %u %u)", ms_samples, ms_w, ms_h,
           ok ? "ok" : "FAILED, off", err, px[0], px[1], px[2]);
    if (!ok) { ms_failed = 1; return 0; }
    ms_stale = 1;  /* the texture has the image until the next full clear */
    return 0;
}

void res_msaa_resolve(void) {
    if (!ms_dirty) return;
    ms_dirty = 0;
    d3d_stats.ms_resolves++;
    int depth_on = ms_depth_on;
    ms_depth_on = 0;
    static int checks = 4, depth_broken;  /* GL errors are read on the first resolves only: each read waits */
    Res *bb = res_of(dev->backbuffer), *ad = res_of(dev->autodepth);
    glDisable(GL_SCISSOR_TEST);
    if (checks) while (glGetError() != GL_NO_ERROR) {}
    glBindFramebuffer(GL_READ_FRAMEBUFFER, ms_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, ms_resolve_fbo);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface_tex(bb), 0);
    glBlitFramebuffer(0, 0, ms_w, ms_h, 0, 0, ms_w, ms_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum err = checks ? glGetError() : GL_NO_ERROR;
    if (err != GL_NO_ERROR) {  /* the image would be lost: back to drawing into the texture */
        rt_log("msaa: color resolve failed (%04X), off", err);
        ms_failed = 1;
        ms_stale = 1;
    } else if (depth_on && !depth_broken && ad && ad->w == bb->w && ad->h == bb->h) {
        /* the auto depth gets the depth drawn with the back buffer, for a later pass into another target */
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, surface_tex(ad), 0);
        glBlitFramebuffer(0, 0, ms_w, ms_h, 0, 0, ms_w, ms_h, GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT, GL_NEAREST);
        err = checks ? glGetError() : GL_NO_ERROR;
        if (err != GL_NO_ERROR) { rt_log("msaa: depth resolve failed (%04X), color only", err); depth_broken = 1; }
    }
    if (checks) checks--;
    gl_state_invalidate();
    glBindFramebuffer(GL_FRAMEBUFFER, ms_bound && !ms_failed ? ms_fbo : dev->fbo);
}

/* The game clears the auto depth while another target is bound and then draws the back buffer against it: the
 * renderbuffer's depth-stencil, which stands in for the auto depth there, is cleared the same way. The clear values
 * and write masks are the ones the caller set for its own clear. */
void res_msaa_clear_depth(GLbitfield bits) {
    if (!ms_fbo || ms_failed || ms_bound || dev->ds != dev->autodepth || !bits) return;
    glBindFramebuffer(GL_FRAMEBUFFER, ms_fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ms_depth);
    glDisable(GL_SCISSOR_TEST);
    glClear(bits);
    glBindFramebuffer(GL_FRAMEBUFFER, dev->fbo);
    if (d3d_trace_now()) rt_log("trace:   msaa depth cleared too (%04X)", bits);
}

/* A write into the back buffer's texture around the renderbuffers: keep what was drawn, then MSAA waits for a
 * full clear. */
static void ms_written(Res *s) {
    if (!ms_fbo || s != res_of(dev->backbuffer)) return;
    d3d_stats.ms_writes++;
    ms_stale = 1;
}

int res_msaa_clear(int depth) {
    if (!ms_stale || dev->rt != dev->backbuffer || (dev->ds && !depth)) return 0;
    Res *bb = res_of(dev->backbuffer);
    if (dev->vp_x != 0 || dev->vp_y != 0 || dev->vp_w < bb->w || dev->vp_h < bb->h) return 0;
    ms_stale = 0;
    d3d_stats.ms_clears++;
    res_bind_targets();
    return ms_bound;
}

void res_bind_targets(void) {
    Res *rt = res_of(dev->rt), *ds = res_of(dev->ds);
    if (dev->rt == dev->backbuffer && ms_ready(rt) && !ms_stale) {
        d3d_rt_scale = 1;
        glBindFramebuffer(GL_FRAMEBUFFER, ms_fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ds ? ms_depth : 0);
        ms_bound = ms_dirty = 1;
        d3d_stats.ms_binds++;
        ms_depth_on |= ds != NULL;
        return;
    }
    if (ms_bound) { ms_bound = 0; res_msaa_resolve(); }
    GLuint depth = ds ? surface_tex(ds) : 0;
    int depth_level = ds ? ds->level : 0;
    const uint32_t kr = (uint32_t)scale_of(rt), kd = ds ? (uint32_t)scale_of(ds) : 1;
    const uint32_t rw = rt->w * kr, rh = rt->h * kr, dw = ds ? ds->w * kd : 0, dh = ds ? ds->h * kd : 0;
    d3d_rt_scale = (int)kr;
    if (ds && (dw < rw || dh < rh)) {
        depth = spare_depth(dw > rw ? dw : rw, dh > rh ? dh : rh);
        depth_level = 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, dev->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, rt->parent ? face_target(rt->parent, rt->face) : GL_TEXTURE_2D,
                           surface_tex(rt), rt->level);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, depth, depth_level);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) rt_log("framebuffer incomplete: %04X (rt %ux%u fmt %u)", st, rt->w, rt->h, rt->fmt);
}

/* Reads a render target back into the surface's guest copy, for locks of rendered images. */
static void rebind_fbo(void) { glBindFramebuffer(GL_FRAMEBUFFER, ms_bound ? ms_fbo : dev->fbo); }

static void readback(Res *s) {
    if (s == res_of(dev->backbuffer)) res_msaa_resolve();
    const Fmt *f = fmt_info(s->fmt);
    d3d_stats.readbacks++;
    if (!s->mem) s->mem = galloc(s->size);
    GLuint fb;
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface_tex(s), s->level);
    const int k = scale_of(s);
    if (k > 1) {  /* shrunk to its D3D size first */
        scratch(s->w, s->h, f->ifmt);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, scr_fb[1]);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, scr_tex, 0);
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(0, 0, s->w * k, s->h * k, 0, 0, s->w, s->h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, scr_fb[1]);
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, s->w, s->h, f->gfmt, f->type, GPTR(s->mem));
    glDeleteFramebuffers(1, &fb);
    rebind_fbo();
}

/* With log=1, the first copies, front buffer reads and locks of render targets, for the transitions. */
static int copies_logged, frames_traced;
extern int d3d_trace_until;
static void trace_around(void) { if (frames_traced < 8 && d3d_trace_until < rt_frame) { d3d_trace_until = rt_frame + 1; frames_traced += 2; } }
static const char *res_desc(Res *r, char *buf, size_t n) {
    if (!r) return "none";
    snprintf(buf, n, "%s %ux%u x%d fmt %u%s", r == res_of(dev->backbuffer) ? "back buffer" : r->is_rt ? "target" : r->is_depth ? "depth" : "image",
             r->w, r->h, scale_of(r), r->fmt, r->parent ? " (texture level)" : "");
    return buf;
}

/* The last presented frame. Direct3D's front buffer is what was last shown, not the back buffer the game has
 * already cleared for the next frame; the game uses it for the transition cross-fades and the save thumbnail. */
static GLuint front_tex, front_fbo;
static uint32_t front_w, front_h;

void res_snapshot_front(void) {  /* called by Present with the back buffer bound for reading */
    Res *bb = res_of(dev->backbuffer);
    if (!bb) return;
    if (!front_tex || front_w != bb->w || front_h != bb->h) {
        if (front_tex) { glDeleteTextures(1, &front_tex); glDeleteFramebuffers(1, &front_fbo); }
        front_w = bb->w;
        front_h = bb->h;
        glGenTextures(1, &front_tex);
        gl_tex_epoch++, glBindTexture(GL_TEXTURE_2D, front_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, front_w, front_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glGenFramebuffers(1, &front_fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, front_fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, front_tex, 0);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, front_fbo);
    glBlitFramebuffer(0, 0, front_w, front_h, 0, 0, front_w, front_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
}

/* GetFrontBuffer: the last presented image into an A8R8G8B8 image surface. */
uint32_t res_read_front(uint32_t dst_o) {
    Res *src = res_of(dev->backbuffer), *dst = res_of(dst_o);
    if (copies_logged < 60) { copies_logged++; trace_around(); char a[96]; rt_log("front buffer -> %s (frame %d)", res_desc(dst, a, sizeof a), rt_frame); }
    res_msaa_resolve();
    if (!dst || !dst->mem || dst->fmt != FMT_A8R8G8B8) return D3DERR_INVALIDCALL;
    GLuint fb;
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb);
    /* the presented frame when there is one, else the back buffer */
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           front_tex && front_w == src->w && front_h == src->h ? front_tex : surface_tex(src), 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ROW_LENGTH, dst->pitch / 4);
    glReadPixels(0, 0, src->w < dst->w ? src->w : dst->w, src->h < dst->h ? src->h : dst->h, GL_BGRA,
                 GL_UNSIGNED_BYTE, GPTR(dst->mem));
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glDeleteFramebuffers(1, &fb);
    for (uint32_t i = 0; i < dst->size; i += 4) *(uint8_t *)GPTR(dst->mem + i + 3) = 0xFF;
    mark_dirty(dst);
    res_bind_targets();
    return 0;
}

uint32_t res_copy_rects(uint32_t src_o, uint32_t rects, uint32_t n, uint32_t dst_o, uint32_t points) {
    Res *src = res_of(src_o), *dst = res_of(dst_o);
    if (copies_logged < 60) {
        copies_logged++;
        trace_around();
        char a[96], b[96];
        const int32_t *r0 = rects ? (const int32_t *)GPTR(rects) : NULL;
        const int32_t *p0 = points ? (const int32_t *)GPTR(points) : NULL;
        rt_log("copy: %s -> %s, %u rects, first %d,%d-%d,%d to %d,%d (frame %d)", res_desc(src, a, sizeof a), res_desc(dst, b, sizeof b), n,
               r0 ? r0[0] : 0, r0 ? r0[1] : 0, r0 ? r0[2] : -1, r0 ? r0[3] : -1, p0 ? p0[0] : -1, p0 ? p0[1] : -1, rt_frame);
    }
    if (src->fmt != dst->fmt && !(src->is_rt && dst->is_rt)) return D3DERR_INVALIDCALL;
    if (src == res_of(dev->backbuffer) || dst == res_of(dev->backbuffer)) res_msaa_resolve();
    ms_written(dst);
    int32_t whole[4] = {0, 0, (int32_t)src->w, (int32_t)src->h};
    if (!n) n = 1;
    for (uint32_t i = 0; i < n; i++) {
        const int32_t *r = rects ? (const int32_t *)GPTR(rects + 16 * i) : whole;  /* RECT l t r b */
        int32_t dx = points ? ((int32_t *)GPTR(points + 8 * i))[0] : r[0];
        int32_t dy = points ? ((int32_t *)GPTR(points + 8 * i))[1] : r[1];
        int w = r[2] - r[0], h = r[3] - r[1];
        if (src->is_rt && dst->is_rt) {  /* GPU to GPU */
            GLuint fb[2];
            glGenFramebuffers(2, fb);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, fb[0]);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface_tex(src), src->level);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fb[1]);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surface_tex(dst), dst->level);
            glDisable(GL_SCISSOR_TEST);
            const int ks = scale_of(src), kd = scale_of(dst);
            glBlitFramebuffer(r[0] * ks, r[1] * ks, r[2] * ks, r[3] * ks, dx * kd, dy * kd, (dx + w) * kd, (dy + h) * kd,
                              GL_COLOR_BUFFER_BIT, ks == kd ? GL_NEAREST : GL_LINEAR);
            glDeleteFramebuffers(2, fb);
            res_bind_targets();
            continue;
        }
        if (src->is_rt) readback(src);
        const Fmt *f = fmt_info(src->fmt);
        if (dst->mem) {  /* row copies between guest copies */
            int bpp = f->block ? f->block : f->bpp, div = f->block ? 4 : 1;
            for (int y = 0; y < h / div; y++)
                memcpy(GPTR(dst->mem + (dy / div + y) * dst->pitch + dx / div * bpp),
                       GPTR(src->mem + (r[1] / div + y) * src->pitch + r[0] / div * bpp), w / div * bpp);
            mark_dirty(dst);
        } else if (scale_of(dst) > 1) {  /* guest copy into a scaled render target */
            upload_scaled(dst, dx, dy, w, h, GPTR(src->mem + r[1] * src->pitch + r[0] * f->bpp), src->w);
        } else {         /* guest copy into a render target */
            gl_tex_epoch++, glBindTexture(GL_TEXTURE_2D, surface_tex(dst));
            glPixelStorei(GL_UNPACK_ROW_LENGTH, src->w);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexSubImage2D(GL_TEXTURE_2D, dst->level, dx, dy, w, h, f->gfmt, f->type,
                            GPTR(src->mem + r[1] * src->pitch + r[0] * f->bpp));
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        }
    }
    if (ms_bound && dst == res_of(dev->backbuffer)) res_bind_targets();
    return 0;
}

/* ---- COM methods ---- */

#define RES ((Res *)res_of(THIS))
METHOD(r_QueryInterface, 3) { return E_NOINTERFACE; }
METHOD(r_AddRef, 1) { res_addref(THIS); return RES->parent ? RES->parent->refs : RES->refs; }
METHOD(r_Release, 1) {
    Res *r = RES->parent ? RES->parent : RES;
    uint32_t left = r->refs - 1;
    res_release(THIS);
    return left;
}
METHOD(r_GetDevice, 2) { MEM32(ARG(1)) = dev->obj; return 0; }
METHOD(r_SetPrivateData, 5) { return 0; }
METHOD(r_GetPrivateData, 4) { return D3DERR_NOTAVAILABLE; }
METHOD(r_FreePrivateData, 2) { return 0; }
METHOD(r_SetPriority, 2) { return 0; }
METHOD(r_GetPriority, 1) { return 0; }
METHOD(r_PreLoad, 1) { return 0; }
METHOD(r_GetType, 1) {
    static const uint32_t type[] = {0, 3, 5, 1, 6, 7};
    return type[RES->kind];
}
METHOD(t_SetLOD, 2) { return 0; }
METHOD(t_GetLOD, 1) { return 0; }
METHOD(t_GetLevelCount, 1) { return RES->levels; }

static void surface_desc(Res *s, uint32_t d) {
    uint32_t usage = s->is_rt ? 1 : s->is_depth ? 2 : 0;
    uint32_t v[8] = {s->fmt, 1, usage, s->parent ? s->parent->pool : 0, s->size, 0, s->w, s->h};
    memcpy(GPTR(d), v, 32);
}
static Res *level_of(Res *t, int face, uint32_t l) { return l < t->levels ? res_of(t->surf[face][l]) : NULL; }

static uint32_t lock_surface(Res *s, uint32_t locked, uint32_t rect) {
    if (!s) return D3DERR_INVALIDCALL;
    if ((s->is_rt || s->is_depth) && s->w > 1 && copies_logged < 60) {
        copies_logged++;
        char a[96];
        rt_log("lock: %s%s (frame %d)", res_desc(s, a, sizeof a), rect ? " (a rect)" : "", rt_frame);
    }
    if (!s->mem) readback(s);
    uint32_t off = 0;
    if (rect) {
        const int32_t *r = GPTR(rect);
        const Fmt *f = fmt_info(s->fmt);
        off = f->block ? r[1] / 4 * s->pitch + r[0] / 4 * f->block : r[1] * s->pitch + r[0] * f->bpp;
    }
    MEM32(locked) = s->pitch;
    MEM32(locked + 4) = s->mem + off;
    return 0;
}
static uint32_t unlock_surface(Res *s) {
    if (!s) return D3DERR_INVALIDCALL;
    if (s->parent || !s->is_rt) mark_dirty(s);
    else if (scale_of(s) > 1) upload_scaled(s, 0, 0, s->w, s->h, GPTR(s->mem), s->w);
    else {  /* a locked render target: push the guest copy back */
        const Fmt *f = fmt_info(s->fmt);
        ms_written(s);
        if (ms_bound && s == res_of(dev->backbuffer)) res_bind_targets();
        gl_tex_epoch++, glBindTexture(GL_TEXTURE_2D, surface_tex(s));
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, s->w, s->h, f->gfmt, f->type, GPTR(s->mem));
    }
    return 0;
}

METHOD(t_GetLevelDesc, 3) { Res *s = level_of(RES, 0, ARG(1)); if (!s) return D3DERR_INVALIDCALL; surface_desc(s, ARG(2)); return 0; }
METHOD(t_GetSurfaceLevel, 3) {
    Res *s = level_of(RES, 0, ARG(1));
    if (!s) return D3DERR_INVALIDCALL;
    res_addref(s->obj);
    MEM32(ARG(2)) = s->obj;
    return 0;
}
METHOD(t_LockRect, 5) { return lock_surface(level_of(RES, 0, ARG(1)), ARG(2), ARG(3)); }
METHOD(t_UnlockRect, 2) { return unlock_surface(level_of(RES, 0, ARG(1))); }
METHOD(t_AddDirtyRect, 2) { RES->dirty = 1; return 0; }

METHOD(c_GetCubeMapSurface, 4) {
    Res *s = level_of(RES, ARG(1) % 6, ARG(2));
    if (!s) return D3DERR_INVALIDCALL;
    res_addref(s->obj);
    MEM32(ARG(3)) = s->obj;
    return 0;
}
METHOD(c_LockRect, 6) { return lock_surface(level_of(RES, ARG(1) % 6, ARG(2)), ARG(3), ARG(4)); }
METHOD(c_UnlockRect, 3) { return unlock_surface(level_of(RES, ARG(1) % 6, ARG(2))); }
METHOD(c_AddDirtyRect, 3) { RES->dirty = 1; return 0; }

METHOD(s_GetContainer, 3) {
    Res *p = RES->parent;
    if (!p) return E_NOINTERFACE;
    res_addref(p->obj);
    MEM32(ARG(2)) = p->obj;
    return 0;
}
METHOD(s_GetDesc, 2) { surface_desc(RES, ARG(1)); return 0; }
METHOD(s_LockRect, 4) { return lock_surface(RES, ARG(1), ARG(2)); }
METHOD(s_UnlockRect, 1) { return unlock_surface(RES); }

METHOD(b_Lock, 5) {
    Res *b = RES;
    MEM32(ARG(3)) = b->mem + (ARG(1) < b->size ? ARG(1) : 0);
    return 0;
}
METHOD(b_Unlock, 1) { RES->dirty = 1; return 0; }
METHOD(vb_GetDesc, 2) {
    Res *b = RES;
    uint32_t v[6] = {FMT_VERTEXDATA, 6, b->usage, b->pool, b->size, b->fmt};
    memcpy(GPTR(ARG(1)), v, 24);
    return 0;
}
METHOD(ib_GetDesc, 2) {
    Res *b = RES;
    uint32_t v[5] = {b->fmt, 7, b->usage, b->pool, b->size};
    memcpy(GPTR(ARG(1)), v, 20);
    return 0;
}

#define RESOURCE(i) \
    {i "::QueryInterface", r_QueryInterface}, {i "::AddRef", r_AddRef}, {i "::Release", r_Release}, \
    {i "::GetDevice", r_GetDevice}, {i "::SetPrivateData", r_SetPrivateData}, {i "::GetPrivateData", r_GetPrivateData}, \
    {i "::FreePrivateData", r_FreePrivateData}, {i "::SetPriority", r_SetPriority}, {i "::GetPriority", r_GetPriority}, \
    {i "::PreLoad", r_PreLoad}, {i "::GetType", r_GetType}
static const ComEntry tex_vt[] = {
    RESOURCE("IDirect3DTexture8"), {"IDirect3DTexture8::SetLOD", t_SetLOD}, {"IDirect3DTexture8::GetLOD", t_GetLOD},
    {"IDirect3DTexture8::GetLevelCount", t_GetLevelCount}, {"IDirect3DTexture8::GetLevelDesc", t_GetLevelDesc},
    {"IDirect3DTexture8::GetSurfaceLevel", t_GetSurfaceLevel}, {"IDirect3DTexture8::LockRect", t_LockRect},
    {"IDirect3DTexture8::UnlockRect", t_UnlockRect}, {"IDirect3DTexture8::AddDirtyRect", t_AddDirtyRect},
};
static const ComEntry cube_vt[] = {
    RESOURCE("IDirect3DCubeTexture8"), {"IDirect3DCubeTexture8::SetLOD", t_SetLOD},
    {"IDirect3DCubeTexture8::GetLOD", t_GetLOD}, {"IDirect3DCubeTexture8::GetLevelCount", t_GetLevelCount},
    {"IDirect3DCubeTexture8::GetLevelDesc", t_GetLevelDesc},
    {"IDirect3DCubeTexture8::GetCubeMapSurface", c_GetCubeMapSurface},
    {"IDirect3DCubeTexture8::LockRect", c_LockRect}, {"IDirect3DCubeTexture8::UnlockRect", c_UnlockRect},
    {"IDirect3DCubeTexture8::AddDirtyRect", c_AddDirtyRect},
};
static const ComEntry surf_vt[] = {
    {"IDirect3DSurface8::QueryInterface", r_QueryInterface}, {"IDirect3DSurface8::AddRef", r_AddRef},
    {"IDirect3DSurface8::Release", r_Release}, {"IDirect3DSurface8::GetDevice", r_GetDevice},
    {"IDirect3DSurface8::SetPrivateData", r_SetPrivateData}, {"IDirect3DSurface8::GetPrivateData", r_GetPrivateData},
    {"IDirect3DSurface8::FreePrivateData", r_FreePrivateData}, {"IDirect3DSurface8::GetContainer", s_GetContainer},
    {"IDirect3DSurface8::GetDesc", s_GetDesc}, {"IDirect3DSurface8::LockRect", s_LockRect},
    {"IDirect3DSurface8::UnlockRect", s_UnlockRect},
};
static const ComEntry vb_vt[] = {
    RESOURCE("IDirect3DVertexBuffer8"), {"IDirect3DVertexBuffer8::Lock", b_Lock},
    {"IDirect3DVertexBuffer8::Unlock", b_Unlock}, {"IDirect3DVertexBuffer8::GetDesc", vb_GetDesc},
};
static const ComEntry ib_vt[] = {
    RESOURCE("IDirect3DIndexBuffer8"), {"IDirect3DIndexBuffer8::Lock", b_Lock},
    {"IDirect3DIndexBuffer8::Unlock", b_Unlock}, {"IDirect3DIndexBuffer8::GetDesc", ib_GetDesc},
};

void res_init_vtables(void) {
    vt_tex = com_vtable(tex_vt, sizeof tex_vt / sizeof *tex_vt);
    vt_cube = com_vtable(cube_vt, sizeof cube_vt / sizeof *cube_vt);
    vt_surf = com_vtable(surf_vt, sizeof surf_vt / sizeof *surf_vt);
    vt_vb = com_vtable(vb_vt, sizeof vb_vt / sizeof *vb_vt);
    vt_ib = com_vtable(ib_vt, sizeof ib_vt / sizeof *ib_vt);
}
