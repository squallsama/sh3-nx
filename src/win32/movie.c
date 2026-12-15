/* The FMVs. data/movie/*.000 are MPEG-1 system streams (MPEG-1 video, MPEG audio) behind the game's own cipher:
 * on the PC the game decrypts them in a DirectShow source filter of its own (0x405680, 0x405530) and lets
 * DirectShow decode and show them. Here they are decrypted the same way and decoded with FFmpeg, and played
 * before the game's own movie start (0x404B40, wrapped in sh3.c), which then cannot build its filter graph and
 * goes on as after a movie. Any button skips (a new press: one held from before the movie does not). */
#include "../runtime/rt.h"
#include <SDL2/SDL.h>

#ifdef __SWITCH__
#include "../d3d8/gl.h"
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <time.h>

void ds_track_write(const float *lr, int frames);
void ds_track_clear(void);
uint32_t ds_track_played(void);
int ds_out_rate(void);
int ds_track_ready(void);  /* opens the mixer's device if the game has not yet: 0 without sound */
void res_bind_targets(void);
void gl_state_invalidate(void);
extern unsigned gl_tex_epoch;

/* ---- the cipher (0x405680, 0x405640, 0x405530) ----
 * A 32 KB header, XORed with an LCG (x * 0x5D588B65 + 1) seeded from four of its own bytes, decrypts to zeros
 * but for those bytes. The generator's next 1024 values are a 4 KB key that the data after the header is
 * XORed with, by its offset from the header's end. */
#define MOVIE_HEADER 0x8000
typedef struct {
    FILE *f;
    int64_t size, pos;  /* data bytes (after the header), and the read position in them */
    uint8_t key[4096];
} Enc;

static int enc_open(Enc *e, const char *path) {
    memset(e, 0, sizeof *e);
    if (!(e->f = fopen(path, "rb"))) return 0;
    uint8_t *h = malloc(MOVIE_HEADER);
    if (!h || fread(h, 1, MOVIE_HEADER, e->f) != MOVIE_HEADER) { free(h); fclose(e->f); return 0; }
    uint32_t st = (uint32_t)h[0x55E2] << 24 | (uint32_t)h[0x2A5C] << 16 | (uint32_t)h[0x3D40] << 8 | h[0x2DDE];
    for (int i = 0; i < MOVIE_HEADER / 4; i++) {
        st = st * 0x5D588B65u + 1;
        uint32_t v;
        memcpy(&v, h + 4 * i, 4);
        v ^= st;
        memcpy(h + 4 * i, &v, 4);
    }
    h[0x2DDE] = h[0x3D40] = h[0x2A5C] = h[0x55E2] = 0;
    int ok = 1;
    for (int i = 0; i < MOVIE_HEADER && ok; i++) ok = !h[i];
    free(h);
    if (!ok) { fclose(e->f); return 0; }
    for (int i = 0; i < 1024; i++) {
        st = st * 0x5D588B65u + 1;
        memcpy(e->key + 4 * i, &st, 4);
    }
    fseek(e->f, 0, SEEK_END);
    e->size = ftell(e->f) - MOVIE_HEADER;
    fseek(e->f, MOVIE_HEADER, SEEK_SET);
    return 1;
}

static int enc_read(void *opaque, uint8_t *buf, int n) {
    Enc *e = opaque;
    if (e->pos >= e->size) return AVERROR_EOF;
    if (n > e->size - e->pos) n = (int)(e->size - e->pos);
    fseek(e->f, MOVIE_HEADER + e->pos, SEEK_SET);
    int got = (int)fread(buf, 1, n, e->f);
    if (got <= 0) return AVERROR_EOF;
    for (int i = 0; i < got; i++) buf[i] ^= e->key[(e->pos + i) & 4095];
    e->pos += got;
    return got;
}

static int64_t enc_seek(void *opaque, int64_t off, int whence) {
    Enc *e = opaque;
    if (whence & AVSEEK_SIZE) return e->size;
    switch (whence & 3) {
    case SEEK_SET: e->pos = off; break;
    case SEEK_CUR: e->pos += off; break;
    case SEEK_END: e->pos = e->size + off; break;
    }
    if (e->pos < 0) e->pos = 0;
    return e->pos;
}

/* ---- skipping ---- */
static SDL_GameController *movie_pad(void) {
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if (SDL_IsGameController(i)) return SDL_GameControllerOpen(i);
    return NULL;
}
static int any_button(SDL_GameController *c) {
    static const SDL_GameControllerButton b[] = {SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
                                                 SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
                                                 SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_BACK};
    if (!c) return 0;
    for (size_t i = 0; i < sizeof b / sizeof *b; i++)
        if (SDL_GameControllerGetButton(c, b[i])) return 1;
    return 0;
}

static double now_s(void) { return (double)rt_ticks() / (double)rt_ticks_per_sec(); }

/* ---- showing a frame ---- */
static GLuint tex, fbo;
static void show(const uint8_t *rgba, int w, int h) {
    glBindTexture(GL_TEXTURE_2D, tex);
    gl_tex_epoch++;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    int ww, wh;
    SDL_GL_GetDrawableSize(rt_window, &ww, &wh);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    float s = fminf((float)ww / w, (float)wh / h);
    int dw = (int)(w * s), dh = (int)(h * s), dx = (ww - dw) / 2, dy = (wh - dh) / 2;
    /* the frame's row 0 is its top, the window's row 0 its bottom */
    glBlitFramebuffer(0, 0, w, h, dx, dy + dh, dx + dw, dy, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    SDL_GL_SwapWindow(rt_window);
}

int movie_play(const char *guest_path) {
    char path[512];
    rt_path(guest_path, path, sizeof path);
    Enc enc;
    if (!enc_open(&enc, path)) {
        rt_log("movie: %s (asked for %s): not found or not a movie", path, guest_path);
        return 0;
    }
    rt_log("movie: %s (%lld bytes)", path, (long long)enc.size);

    AVFormatContext *fc = avformat_alloc_context();
    unsigned char *iobuf = av_malloc(1 << 16);
    AVIOContext *io = avio_alloc_context(iobuf, 1 << 16, 0, &enc, enc_read, NULL, enc_seek);
    fc->pb = io;
    AVCodecContext *vc = NULL, *ac = NULL;
    struct SwsContext *sws = NULL;
    SwrContext *swr = NULL;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *fr = av_frame_alloc();
    uint8_t *rgba = NULL;
    float *pcm = NULL;
    int pcm_cap = 0, vs = -1, as = -1, w = 0, h = 0, played_any = 0;
    if (avformat_open_input(&fc, NULL, NULL, NULL) < 0 || avformat_find_stream_info(fc, NULL) < 0) {
        rt_log("movie: FFmpeg cannot read the stream");
        goto done;
    }
    vs = av_find_best_stream(fc, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    as = av_find_best_stream(fc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (vs < 0) goto done;
    {
        const AVCodecParameters *p = fc->streams[vs]->codecpar;
        const AVCodec *codec = avcodec_find_decoder(p->codec_id);
        vc = avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(vc, p);
        vc->thread_count = 3;
        if (avcodec_open2(vc, codec, NULL) < 0) goto done;
        w = p->width;
        h = p->height;
    }
    if (as >= 0) {
        const AVCodecParameters *p = fc->streams[as]->codecpar;
        const AVCodec *codec = avcodec_find_decoder(p->codec_id);
        ac = avcodec_alloc_context3(codec);
        avcodec_parameters_to_context(ac, p);
        if (!codec || avcodec_open2(ac, codec, NULL) < 0) { avcodec_free_context(&ac); as = -1; }
    }
    rt_log("movie: %dx%d %s, audio %s", w, h, avcodec_get_name(vc->codec_id), as >= 0 ? avcodec_get_name(ac->codec_id) : "none");
    rgba = malloc((size_t)w * h * 4);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    gl_tex_epoch++;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);

    SDL_GameController *pad = movie_pad();
    int held = any_button(pad), skip = 0;
    const int rate = ds_out_rate();
    if (as >= 0 && !ds_track_ready()) as = -1;  /* no sound device: the video on the wall clock */
    const uint32_t played0 = ds_track_played();
    /* The video follows the soundtrack's clock; if that clock stands still (3 s before it first moves, a device can
     * take a while to start; 1 s once it has), the video goes on by the wall clock and the sound is still fed. */
    uint32_t clock_seen = played0;
    double clock_moved = now_s(), cur_pts = 0;
    int wall = as < 0, clock_started = 0;
    uint64_t written = 0;  /* audio frames queued */
    double start = now_s(), vbase = -1;  /* wall clock without audio; first video pts */
    ds_track_clear();

    while (!skip && av_read_frame(fc, pkt) >= 0) {
        if (pkt->stream_index == as && ac && avcodec_send_packet(ac, pkt) >= 0) {
            while (avcodec_receive_frame(ac, fr) >= 0) {
                if (!swr) {
                    AVChannelLayout out = AV_CHANNEL_LAYOUT_STEREO;
                    swr_alloc_set_opts2(&swr, &out, AV_SAMPLE_FMT_FLT, rate, &fr->ch_layout, fr->format, fr->sample_rate, 0, NULL);
                    swr_init(swr);
                }
                int n = swr_get_out_samples(swr, fr->nb_samples);
                if (n > pcm_cap) { pcm = realloc(pcm, (size_t)n * 8); pcm_cap = n; }
                uint8_t *outp[1] = {(uint8_t *)pcm};
                int got = swr_convert(swr, outp, n, (const uint8_t **)fr->extended_data, fr->nb_samples);
                /* keep at most about 2 s queued: the mixer's queue holds 4 */
                while (!wall && got > 0 && written - (ds_track_played() - played0) > (uint64_t)rate * 2 && !skip) {
                    SDL_Delay(5);
                    rt_pump_events();
                    int b = any_button(pad);
                    if (b && !held) skip = 1;
                    held = b;
                    if (ds_track_played() != clock_seen) { clock_seen = ds_track_played(); clock_moved = now_s(); clock_started = 1; }
                    else if (now_s() - clock_moved > (clock_started ? 1.0 : 3.0)) {
                        rt_log("movie: the sound clock stands still, video by the wall clock");
                        wall = 1;
                        start = now_s() - cur_pts;
                    }
                }
                if (got > 0) { ds_track_write(pcm, got); written += got; }
            }
        } else if (pkt->stream_index == vs && avcodec_send_packet(vc, pkt) >= 0) {
            while (avcodec_receive_frame(vc, fr) >= 0) {
                double pts = fr->best_effort_timestamp != AV_NOPTS_VALUE
                                 ? fr->best_effort_timestamp * av_q2d(fc->streams[vs]->time_base) : 0;
                if (vbase < 0) vbase = pts;
                pts -= vbase;
                if (!sws)
                    sws = sws_getContext(fr->width, fr->height, fr->format, w, h, AV_PIX_FMT_RGBA, SWS_BILINEAR, NULL, NULL, NULL);
                uint8_t *dst[1] = {rgba};
                int stride[1] = {w * 4};
                sws_scale(sws, (const uint8_t *const *)fr->data, fr->linesize, 0, fr->height, dst, stride);
                /* wait for the frame's time on the audio clock (the wall clock when there is no audio) */
                for (;;) {
                    if (!wall && written) {
                        if (ds_track_played() != clock_seen) { clock_seen = ds_track_played(); clock_moved = now_s(); clock_started = 1; }
                        else if (now_s() - clock_moved > (clock_started ? 1.0 : 3.0)) {
                            rt_log("movie: the sound clock stands still, video by the wall clock");
                            wall = 1;
                            start = now_s() - cur_pts;
                        }
                    }
                    double clock = !wall && written ? (double)(ds_track_played() - played0) / rate : now_s() - start;
                    if (clock >= pts || skip) break;
                    rt_pump_events();
                    int b = any_button(pad);
                    if (b && !held) skip = 1;
                    held = b;
                    double left = pts - clock;
                    SDL_Delay(left > 0.004 ? 2 : 1);
                }
                if (skip) break;
                cur_pts = pts;
                show(rgba, w, h);
                played_any = 1;
                rt_pump_events();
                int b = any_button(pad);
                if (b && !held) skip = 1;
                held = b;
            }
        }
        av_packet_unref(pkt);
    }
    /* let the last audio play out unless skipped */
    for (double t_end = now_s(); !skip && !wall && written > (uint64_t)(ds_track_played() - played0) && now_s() - t_end < 5.0;) {
        rt_pump_events();
        int b = any_button(pad);
        if (b && !held) skip = 1;
        held = b;
        SDL_Delay(5);
    }
    ds_track_clear();
    /* a press that skipped is not passed on to the game */
    while (any_button(pad)) { rt_pump_events(); SDL_Delay(5); }
    if (pad) SDL_GameControllerClose(pad);
    rt_log("movie: %s; video by the %s clock, sound clock %s", skip ? "skipped" : "ended", wall ? "wall" : "sound",
           clock_started ? "started" : "never started");

done:
    if (fbo) { glDeleteFramebuffers(1, &fbo); fbo = 0; }
    if (tex) { glDeleteTextures(1, &tex); tex = 0; }
    gl_tex_epoch++;
    gl_state_invalidate();
    res_bind_targets();
    sws_freeContext(sws);
    swr_free(&swr);
    free(rgba);
    free(pcm);
    av_frame_free(&fr);
    av_packet_free(&pkt);
    avcodec_free_context(&vc);
    avcodec_free_context(&ac);
    avformat_close_input(&fc);
    if (io) { av_freep(&io->buffer); avio_context_free(&io); }
    fclose(enc.f);
    return played_any;
}
#else
int movie_play(const char *guest_path) { (void)guest_path; return 0; }  /* the Linux build skips them */
#endif
