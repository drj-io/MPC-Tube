/* Phone and web videos only have a full picture every few seconds, so starting in the middle, going backwards or changing
 * speed means decoding everything in between. A ready copy has only full pictures (JPEGs), already the right size, turned
 * the way the MPC draws its screen, and at a steady frame rate. Any frame is then one read and one decode away.
 *
 * Colors are BT.601, 16 to 235: what the MPC's screen layer expects. */
#define _GNU_SOURCE
#include "ready.h"
#include "sound.h"
#include <errno.h>
#include <fcntl.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SCREEN_W 1280.0
#define SCREEN_H 800.0
static const char MAGIC[8] = {'T', 'U', 'B', 'E', 'V', 'I', 'D', '2'};   /* 1 had no sound in it */
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

/* ---- turning ---- */
static void turn(uint8_t *restrict o, int os, const uint8_t *restrict in, int is, int w, int h, int quarter) { /* w, h: of the input. quarter turns clockwise */
    if (quarter == 0) { for (int y = 0; y < h; y++) memcpy(o + (ptrdiff_t)y * os, in + (ptrdiff_t)y * is, w); return; }
    if (quarter == 2) {
        for (int y = 0; y < h; y++) {
            uint8_t *d = o + (ptrdiff_t)(h - 1 - y) * os; const uint8_t *s = in + (ptrdiff_t)y * is;
            for (int x = 0; x < w; x++) d[w - 1 - x] = s[x];
        }
        return;
    }
    enum { B = 16 }; /* small squares, to stay inside the processor's cache */
    for (int by = 0; by < h; by += B) for (int bx = 0; bx < w; bx += B) {
        int ye = by + B < h ? by + B : h, xe = bx + B < w ? bx + B : w;
        for (int y = by; y < ye; y++) {
            const uint8_t *s = in + (ptrdiff_t)y * is;
            if (quarter == 1) for (int x = bx; x < xe; x++) o[(ptrdiff_t)x * os + h - 1 - y] = s[x];
            else for (int x = bx; x < xe; x++) o[(ptrdiff_t)(w - 1 - x) * os + y] = s[x];
        }
    }
}

/* ---- colors ---- */
/* The scaler's own conversion goes through RGB and takes several times longer than the scaling. In YUV it's one small
 * matrix: brightness shifts a little with the color, and the colors turn a little. All values times 1024. */
struct tint { int needed, y, yo, yu, yv, uu, uv, vu, vv; };
static struct tint tint_make(int space, int full) { /* to BT.601, 16-235 */
    double kr = .2126, kb = .0722;
    if (space == AVCOL_SPC_SMPTE170M || space == AVCOL_SPC_BT470BG || space == AVCOL_SPC_FCC) { kr = .299; kb = .114; }
    if (space == AVCOL_SPC_BT2020_NCL || space == AVCOL_SPC_BT2020_CL) { kr = .2627; kb = .0593; }
    double kg = 1 - kr - kb, r = .299, b = .114, g = 1 - r - b;
    /* a unit of u or v in the old colors, as red, green and blue, and then as y, u and v in the new ones */
    double ub = 2 * (1 - kb), ug = -2 * kb * (1 - kb) / kg, vr = 2 * (1 - kr), vg = -2 * kr * (1 - kr) / kg;
    double yu = g * ug + b * ub, yv = r * vr + g * vg, uu = (ub - yu) / (2 * (1 - b)), uv = -yv / (2 * (1 - b)), vu = -yu / (2 * (1 - r)), vv = (vr - yv) / (2 * (1 - r));
    double sy = full ? 219 / 255. : 1, sc = full ? 224 / 255. : 1, c = 1024 * sc, yc = 1024 * (full ? 219 / 255. : 219 / 224.);
    struct tint t = {.y = (int)lround(1024 * sy), .yo = full ? 16 * 1024 : 0, .yu = (int)lround(yu * yc), .yv = (int)lround(yv * yc),
                     .uu = (int)lround(uu * c), .uv = (int)lround(uv * c), .vu = (int)lround(vu * c), .vv = (int)lround(vv * c)};
    t.needed = t.y != 1024 || abs(t.yu) > 4 || abs(t.yv) > 4;
    return t;
}
static inline uint8_t byte(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
static void tint_rows(const struct tint *t, uint8_t *restrict y, uint8_t *restrict y2, uint8_t *restrict u, uint8_t *restrict v, int half) {
    int16_t add[2048 * 2];
    for (int x = 0; x < half; x++) {
        int a = u[x] - 128, b = v[x] - 128;
        add[2 * x] = add[2 * x + 1] = (int16_t)((a * t->yu + b * t->yv) >> 7); /* eighths */
        u[x] = byte(((a * t->uu + b * t->uv + 512) >> 10) + 128); v[x] = byte(((a * t->vu + b * t->vv + 512) >> 10) + 128);
    }
    for (int x = 0; x < 2 * half; x++) y[x] = byte((y[x] * t->y + t->yo + add[x] * 128 + 512) >> 10);
    for (int x = 0; x < 2 * half; x++) y2[x] = byte((y2[x] * t->y + t->yo + add[x] * 128 + 512) >> 10);
}

/* ---- making one ---- */
struct maker {
    const char *from;                           /* the video, and where its sound is looked for */
    AVFormatContext *fmt;
    AVCodecContext *dec, *enc;
    struct SwsContext *sws;
    AVFrame *pic, *small, *turned;
    AVPacket *pkt, *out;
    AVStream *st;
    FILE *f;
    int vs, screen, quarter, sw, sh;            /* screen: how this MPC's screen is turned. sw, sh: scaled, before turning */
    struct tint tint;
    double step;                                /* ms per output frame */
    struct ready_at *packets; uint32_t npackets, cappackets;
    uint32_t *grid; uint32_t ngrid, capgrid;    /* output frame -> packet: a repeated picture costs nothing */
    uint32_t pictures;
    int have;                                   /* `turned` holds a picture waiting to be written */
    double have_at;
    uint64_t pos;
    uint32_t biggest;
    struct ready_cost *c;
};
static int oops(const char *what, int e) { fprintf(stderr, "%s: %s\n", what, av_err2str(e)); return -1; }

static int packets_out(struct maker *m) {
    int e;
    while ((e = avcodec_receive_packet(m->enc, m->out)) >= 0) {
        if (m->npackets == m->cappackets) {
            uint32_t cap = m->cappackets ? m->cappackets * 2 : 1024;
            void *p = realloc(m->packets, cap * sizeof *m->packets);
            if (!p) return -1;
            m->packets = p; m->cappackets = cap;
        }
        m->packets[m->npackets++] = (struct ready_at){.at = m->pos, .size = (uint32_t)m->out->size};
        if ((uint32_t)m->out->size > m->biggest) m->biggest = (uint32_t)m->out->size;
        if (fwrite(m->out->data, 1, m->out->size, m->f) != (size_t)m->out->size) { fprintf(stderr, "can't write: %s\n", strerror(errno)); return -1; }
        m->pos += m->out->size;
        av_packet_unref(m->out);
    }
    return e == AVERROR(EAGAIN) || e == AVERROR_EOF ? 0 : oops("jpeg", e);
}
/* the waiting picture is the right one for every output frame before `until` */
static int flush_until(struct maker *m, double until) {
    if (!m->have) return 0;
    uint32_t first = m->ngrid;
    while (m->ngrid * m->step < until - m->step / 2) {
        if (m->ngrid == m->capgrid) {
            uint32_t cap = m->capgrid ? m->capgrid * 2 : 1024;
            void *p = realloc(m->grid, cap * sizeof *m->grid);
            if (!p) return -1;
            m->grid = p; m->capgrid = cap;
        }
        m->grid[m->ngrid++] = m->pictures;
    }
    if (m->ngrid == first) return 0; /* faster than we play: nobody would see it */
    double t = now();
    int e = sws_scale_frame(m->sws, m->small, m->pic);
    if (e < 0) return oops("scale", e);
    if (m->tint.needed) for (int y = 0; y < m->sh; y += 2)
        tint_rows(&m->tint, m->small->data[0] + (ptrdiff_t)y * m->small->linesize[0], m->small->data[0] + (ptrdiff_t)(y + 1) * m->small->linesize[0],
                  m->small->data[1] + (ptrdiff_t)(y / 2) * m->small->linesize[1], m->small->data[2] + (ptrdiff_t)(y / 2) * m->small->linesize[2], m->sw / 2);
    double t2 = now(); m->c->scale_ms += t2 - t; t = t2;
    if ((e = av_frame_make_writable(m->turned)) < 0) return oops("memory", e);
    for (int p = 0; p < 3; p++)
        turn(m->turned->data[p], m->turned->linesize[p], m->small->data[p], m->small->linesize[p], p ? m->sw / 2 : m->sw, p ? m->sh / 2 : m->sh, m->quarter);
    t2 = now(); m->c->turn_ms += t2 - t; t = t2;
    m->turned->pts = m->pictures++;
    m->turned->quality = m->enc->global_quality;
    if ((e = avcodec_send_frame(m->enc, m->turned)) < 0) return oops("jpeg", e);
    e = packets_out(m);
    m->c->code_ms += now() - t;
    return e;
}
static int setup_output(struct maker *m, const char *to, int threads) { /* once the first picture tells us what we've got */
    AVFrame *p = m->pic;
    int e;
    double angle = 0;
    const AVPacketSideData *sd = av_packet_side_data_get(m->st->codecpar->coded_side_data, m->st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
    if (sd && sd->size >= 36) angle = av_display_rotation_get((const int32_t *)sd->data); /* counterclockwise */
    int meta = isnan(angle) ? 0 : ((int)lround(-angle / 90) % 4 + 4) % 4;
    m->quarter = (meta + m->screen) % 4;
    double sar = p->sample_aspect_ratio.num > 0 && p->sample_aspect_ratio.den > 0 ? av_q2d(p->sample_aspect_ratio) : 1;
    double w = p->width * sar, h = p->height;                      /* as it should look, before the phone's turn */
    double lw = meta % 2 ? h : w, lh = meta % 2 ? w : h;           /* as you see it */
    double s = fmax(SCREEN_W / lw, SCREEN_H / lh);
    if (s > 1) s = 1;
    if (w * h * s * s > READY_PIXELS) s = sqrt(READY_PIXELS / (w * h));
    m->sw = (int)lround(w * s / 2) * 2; m->sh = (int)lround(h * s / 2) * 2;
    if (m->sw < 16) m->sw = 16;
    if (m->sh < 16) m->sh = 16;

    /* the "J" formats only mean 0-255, and the scaler would act on it: tint_rows does that */
    int format = p->format == AV_PIX_FMT_YUVJ420P ? AV_PIX_FMT_YUV420P : p->format == AV_PIX_FMT_YUVJ422P ? AV_PIX_FMT_YUV422P : p->format == AV_PIX_FMT_YUVJ444P ? AV_PIX_FMT_YUV444P : p->format;
    m->sws = sws_alloc_context();
    av_opt_set_int(m->sws, "srcw", p->width, 0); av_opt_set_int(m->sws, "srch", p->height, 0); av_opt_set_int(m->sws, "src_format", format, 0);
    av_opt_set_int(m->sws, "dstw", m->sw, 0); av_opt_set_int(m->sws, "dsth", m->sh, 0); av_opt_set_int(m->sws, "dst_format", AV_PIX_FMT_YUV420P, 0);
    av_opt_set_int(m->sws, "sws_flags", SWS_BILINEAR, 0); av_opt_set_int(m->sws, "threads", threads, 0);
    int full = p->color_range == AVCOL_RANGE_JPEG || format != p->format, space = p->colorspace;
    if (space == AVCOL_SPC_UNSPECIFIED || space == AVCOL_SPC_RGB) space = p->height >= 720 ? AVCOL_SPC_BT709 : AVCOL_SPC_SMPTE170M; /* the usual guess */
    m->tint = tint_make(space, full);
    av_opt_set_int(m->sws, "src_range", 0, 0); av_opt_set_int(m->sws, "dst_range", 0, 0); /* sizes only: tint_rows does the colors */
    if ((e = sws_init_context(m->sws, 0, 0)) < 0) return oops("scaler", e);
    m->small->format = m->turned->format = AV_PIX_FMT_YUV420P;
    m->small->width = m->sw; m->small->height = m->sh;
    m->turned->width = m->quarter % 2 ? m->sh : m->sw; m->turned->height = m->quarter % 2 ? m->sw : m->sh;
    if (av_frame_get_buffer(m->small, 0) < 0 || av_frame_get_buffer(m->turned, 0) < 0) { fprintf(stderr, "not enough memory\n"); return -1; }

    const AVCodec *j = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    if (!j || !(m->enc = avcodec_alloc_context3(j))) { fprintf(stderr, "no jpeg\n"); return -1; }
    m->enc->width = m->turned->width; m->enc->height = m->turned->height;
    m->enc->pix_fmt = AV_PIX_FMT_YUV420P; m->enc->color_range = AVCOL_RANGE_MPEG;
    m->enc->strict_std_compliance = FF_COMPLIANCE_UNOFFICIAL; /* 16-235 inside a JPEG: only we ever read it */
    m->enc->time_base = (AVRational){1, 1000};
    m->enc->flags |= AV_CODEC_FLAG_QSCALE; m->enc->global_quality = FF_QP2LAMBDA * 3;
    m->enc->thread_count = threads;
    AVDictionary *o = 0;
    av_dict_set(&o, "huffman", "default", 0);
    e = avcodec_open2(m->enc, j, &o);
    av_dict_free(&o);
    if (e < 0) return oops("jpeg", e);
    m->f = fopen(to, "wbe");
    if (!m->f) { fprintf(stderr, "can't write %s: %s\n", to, strerror(errno)); return -1; }
    struct ready_head none = {0}; /* the real one goes in last */
    m->pos = sizeof none;
    return fwrite(&none, sizeof none, 1, m->f) == 1 ? 0 : -1;
}
/* m->pic holds a new picture */
static int picture(struct maker *m, AVFrame *in, const char *tmp, int threads) {
    if (!m->enc) { av_frame_move_ref(m->pic, in); return setup_output(m, tmp, threads) ? -1 : (m->have = 1, m->have_at = 0, 0); }
    return 0;
}
static int64_t write_sound(struct maker *m);   /* below: the sound goes in after the pictures */
static int run(struct maker *m, const char *tmp, int threads, ready_progress tell, void *ctx) {
    AVFrame *in = av_frame_alloc();
    double start = NAN, length = m->fmt->duration > 0 ? m->fmt->duration / 1e3 : 0, gap = m->step;
    int e = 0, r = 0, eof = 0;
    while (!r) {
        double t = now();
        if (!eof) {
            e = av_read_frame(m->fmt, m->pkt);
            if (e < 0) { eof = 1; avcodec_send_packet(m->dec, 0); if (e != AVERROR_EOF) oops("read", e); }
            else {
                if (m->pkt->stream_index == m->vs) avcodec_send_packet(m->dec, m->pkt); /* a damaged bit is skipped */
                av_packet_unref(m->pkt);
            }
        }
        while (!r && (e = avcodec_receive_frame(m->dec, in)) >= 0) {
            m->c->read_ms += now() - t;
            m->c->in++;
            double at = in->best_effort_timestamp == AV_NOPTS_VALUE ? NAN : in->best_effort_timestamp * av_q2d(m->st->time_base) * 1e3;
            if (isnan(start)) start = isnan(at) ? 0 : at;
            at = isnan(at) ? m->have_at + gap : at - start;
            if (!m->enc) r = picture(m, in, tmp, threads);
            else if (in->width != m->pic->width || in->height != m->pic->height || in->format != m->pic->format) { av_frame_unref(in); } /* changed shape halfway: keep the old picture */
            else if (at > m->have_at) {
                r = flush_until(m, at);
                gap = at - m->have_at;
                av_frame_unref(m->pic); av_frame_move_ref(m->pic, in);
                m->have_at = at;
            } else av_frame_unref(in);
            if (!r && tell && tell(length > 0 ? fmin(m->have_at / length, 1) : 0, ctx)) r = 1;
            t = now();
        }
        if (!r && eof) break;
    }
    av_frame_free(&in);
    if (r) return r;
    if (!m->have) { fprintf(stderr, "no pictures in it\n"); return -1; }
    if (flush_until(m, fmax(m->have_at + fmin(gap, 1000), (m->ngrid + 1) * m->step))) return -1;
    avcodec_send_frame(m->enc, 0);
    if (packets_out(m)) return -1;
    if (m->npackets != m->pictures) { fprintf(stderr, "lost pictures: %u of %u\n", m->npackets, m->pictures); return -1; }
    struct ready_head h = {.w = m->turned->width, .h = m->turned->height, .frames = m->ngrid, .biggest = m->biggest, .frame_ms = m->step, .index = m->pos};
    memcpy(h.magic, MAGIC, 8);
    int bad = 0;
    for (uint32_t k = 0; k < m->ngrid; k++) bad |= fwrite(&m->packets[m->grid[k]], sizeof *m->packets, 1, m->f) != 1;
    if (!bad) {   /* the sound goes last, so a silent copy is exactly the file it always was, with the header saying so */
        long at = ftell(m->f);
        int64_t n = at < 0 ? 0 : write_sound(m);
        if (n > 0) { h.sound = (uint64_t)at; h.sound_frames = (uint32_t)n; }
        else if (fseek(m->f, at < 0 ? 0 : at, SEEK_SET)) bad = 1;   /* nothing, or it gave up halfway: leave no half sound behind */
        m->c->sound_ms = n > 0 ? (double)n * 1e3 / READY_RATE : 0;
    }
    bad |= fseek(m->f, 0, SEEK_SET) || fwrite(&h, sizeof h, 1, m->f) != 1 || fflush(m->f) || fsync(fileno(m->f));
    if (bad) { fprintf(stderr, "can't write: %s\n", strerror(errno)); return -1; }
    m->c->out = m->ngrid; m->c->bytes = m->pos;
    return 0;
}

/* ---- the sound ----
 * Decoded once here, where there is time, and kept as plain interleaved stereo int16 at READY_RATE, so playing it is a
 * read and nothing else. The sound is either inside the video (someone's own file) or in a file beside it (a download:
 * see sound.h). Anything that goes wrong leaves the copy silent, which is what copies were until now. */
static int sound_from(const char *path, AVFormatContext **fmt, AVCodecContext **dec, int *stream) {
    const AVCodec *codec = 0;
    if (avformat_open_input(fmt, path, 0, 0) < 0) return -1;
    if (avformat_find_stream_info(*fmt, 0) < 0) return -1;
    *stream = av_find_best_stream(*fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (*stream < 0 || !codec || !(*dec = avcodec_alloc_context3(codec))) return -1;
    if (avcodec_parameters_to_context(*dec, (*fmt)->streams[*stream]->codecpar) < 0) return -1;
    (*dec)->thread_count = 1;
    return avcodec_open2(*dec, codec, 0) < 0 ? -1 : 0;
}
static int64_t write_sound(struct maker *m) {
    char beside[1100];
    AVFormatContext *fmt = 0;
    AVCodecContext *dec = 0;
    SwrContext *swr = 0;
    AVFrame *in = av_frame_alloc();
    AVPacket *pkt = av_packet_alloc();
    uint8_t *out = 0;
    int stream = -1, out_cap = 0;
    int64_t frames = 0;
    if (!in || !pkt) goto done;
    if (sound_from(m->from, &fmt, &dec, &stream)) {   /* nothing inside the video: a download keeps it beside */
        avcodec_free_context(&dec); avformat_close_input(&fmt);
        if (sound_beside(m->from, beside, sizeof beside) || sound_from(beside, &fmt, &dec, &stream)) goto done;
    }
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_S16, READY_RATE, &dec->ch_layout, dec->sample_fmt, dec->sample_rate, 0, 0) < 0 || swr_init(swr) < 0) goto done;
    for (unsigned i = 0; i < fmt->nb_streams; i++) if ((int)i != stream) fmt->streams[i]->discard = AVDISCARD_ALL;
    for (int eof = 0; !eof;) {
        int e = av_read_frame(fmt, pkt);
        if (e < 0) { eof = 1; avcodec_send_packet(dec, 0); }
        else { if (pkt->stream_index == stream) avcodec_send_packet(dec, pkt); av_packet_unref(pkt); }
        while (avcodec_receive_frame(dec, in) >= 0) {
            int want = (int)swr_get_out_samples(swr, in->nb_samples) + 64, need = want * 4;
            if (need > out_cap) { uint8_t *bigger = realloc(out, (size_t)need); if (!bigger) { frames = 0; goto done; } out = bigger; out_cap = need; }
            int got = swr_convert(swr, &out, want, (const uint8_t **)in->extended_data, in->nb_samples);
            av_frame_unref(in);
            if (got < 0) { frames = 0; goto done; }
            if (got && fwrite(out, 4, (size_t)got, m->f) != (size_t)got) { frames = 0; goto done; }
            frames += got;
            if (frames > (int64_t)READY_RATE * READY_LONGEST_S) { frames = 0; goto done; }
        }
    }
    for (;;) {   /* whatever the resampler still holds */
        int got = swr_convert(swr, &out, out_cap / 4, 0, 0);
        if (got <= 0) break;
        if (fwrite(out, 4, (size_t)got, m->f) != (size_t)got) { frames = 0; goto done; }
        frames += got;
    }
done:
    free(out);
    swr_free(&swr);
    av_frame_free(&in); av_packet_free(&pkt);
    avcodec_free_context(&dec); avformat_close_input(&fmt);
    return frames;
}

int ready_make(const char *from, const char *to, int screen, int threads, ready_progress tell, void *ctx, struct ready_cost *cost) {
    struct ready_cost none;
    struct maker m = {.from = from, .c = cost ? cost : &none, .screen = screen};
    memset(m.c, 0, sizeof *m.c);
    double t = now();
    char tmp[1100];
    if (snprintf(tmp, sizeof tmp, "%s.part", to) >= (int)sizeof tmp) return -1;
    int r = -1, e = avformat_open_input(&m.fmt, from, 0, 0);
    if (e < 0) { oops("can't open it", e); goto out; }
    if ((e = avformat_find_stream_info(m.fmt, 0)) < 0) { oops("can't read it", e); goto out; }
    const AVCodec *codec = 0;
    m.vs = av_find_best_stream(m.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (m.vs < 0 || !codec) { fprintf(stderr, "no video in it that we can play\n"); goto out; }
    m.st = m.fmt->streams[m.vs];
    for (unsigned i = 0; i < m.fmt->nb_streams; i++) if ((int)i != m.vs) m.fmt->streams[i]->discard = AVDISCARD_ALL;
    AVRational rate = av_guess_frame_rate(m.fmt, m.st, 0);
    double fps = rate.num > 0 && rate.den > 0 ? av_q2d(rate) : READY_FPS;
    while (fps > READY_FPS + .01) fps /= 2; /* 60 becomes 30, 50 becomes 25: every other frame, evenly */
    if (fps < 1) fps = READY_FPS;
    m.step = 1e3 / fps;
    m.dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(m.dec, m.st->codecpar);
    m.dec->thread_count = threads;
    if ((int64_t)m.dec->width * m.dec->height > 2 * 1920 * 1088) m.dec->skip_loop_filter = AVDISCARD_NONREF; /* 4K shrinks to a third, so the smoothing would never show. Only on pictures no other picture builds on */
    if ((e = avcodec_open2(m.dec, codec, 0)) < 0) { oops("decoder", e); goto out; }
    m.pic = av_frame_alloc(); m.small = av_frame_alloc(); m.turned = av_frame_alloc(); m.pkt = av_packet_alloc(); m.out = av_packet_alloc();
    r = run(&m, tmp, threads, tell, ctx);
out:
    if (m.f && fclose(m.f) && !r) { fprintf(stderr, "can't write: %s\n", strerror(errno)); r = -1; }
    if (!r && rename(tmp, to)) { fprintf(stderr, "can't write %s: %s\n", to, strerror(errno)); r = -1; }
    if (r && m.f) unlink(tmp);
    av_frame_free(&m.pic); av_frame_free(&m.small); av_frame_free(&m.turned); av_packet_free(&m.pkt); av_packet_free(&m.out);
    avcodec_free_context(&m.dec); avcodec_free_context(&m.enc); sws_freeContext(m.sws); avformat_close_input(&m.fmt);
    free(m.packets); free(m.grid);
    m.c->total_ms = now() - t;
    return r;
}

/* ---- using one ---- */
static int all_of(int fd, void *to, size_t n, uint64_t at) {
    for (size_t got = 0; got < n;) {
        ssize_t r = pread(fd, (char *)to + got, n - got, (off_t)(at + got));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}
int ready_open(struct ready *r, const char *path) {
    *r = (struct ready){.fd = open(path, O_RDONLY | O_CLOEXEC)};
    if (r->fd < 0) return -1;
    struct ready_head *h = &r->head;
    if (all_of(r->fd, h, sizeof *h, 0) || memcmp(h->magic, MAGIC, 8) || !h->frames || h->frames > 10000000 || h->w < 16 || h->h < 16 || h->w > 4096 || h->h > 4096 ||
        !h->biggest || h->biggest > 32 << 20 || !(h->frame_ms > 1 && h->frame_ms <= 1000) || !(r->at = malloc(h->frames * sizeof *r->at)) ||
        all_of(r->fd, r->at, h->frames * sizeof *r->at, h->index)) { ready_close(r); return -1; }
    for (uint32_t k = 0; k < h->frames; k++) if (!r->at[k].size || r->at[k].size > h->biggest) { ready_close(r); return -1; }
    if (h->sound_frames) {   /* it says it has sound: it must really be in the file, after the index */
        struct stat st;
        const uint64_t end = h->sound + (uint64_t)h->sound_frames * 4;
        if (h->sound_frames > (uint32_t)READY_RATE * READY_LONGEST_S || h->sound < h->index + (uint64_t)h->frames * sizeof *r->at ||
            fstat(r->fd, &st) || (uint64_t)st.st_size < end) { ready_close(r); return -1; }
    } else if (h->sound) { ready_close(r); return -1; }
    return 0;
}
void ready_close(struct ready *r) { if (r->fd >= 0) close(r->fd); free(r->at); *r = (struct ready){.fd = -1}; }

uint32_t ready_sound(const struct ready *r, uint32_t from, int16_t *to, uint32_t frames) {
    const uint32_t have = r->head.sound_frames;
    uint32_t n = from >= have ? 0 : have - from < frames ? have - from : frames;
    if (n && all_of(r->fd, to, (size_t)n * 4, r->head.sound + (uint64_t)from * 4)) n = 0;
    if (n < frames) memset(to + (size_t)n * 2, 0, (size_t)(frames - n) * 4);
    return n;
}

int unpacker_open(struct unpacker *u) {
    const AVCodec *j = avcodec_find_decoder(AV_CODEC_ID_MJPEG);
    *u = (struct unpacker){.pkt = av_packet_alloc(), .pic = av_frame_alloc()};
    if (!j || !u->pkt || !u->pic || !(u->dec = avcodec_alloc_context3(j))) return -1;
    u->dec->thread_count = 1;
    u->dec->strict_std_compliance = FF_COMPLIANCE_UNOFFICIAL;
    return avcodec_open2(u->dec, j, 0) < 0 ? -1 : 0;
}
int unpacker_get(struct unpacker *u, const struct ready *r, uint32_t k) {
    if (k >= r->head.frames) return -1;
    av_packet_unref(u->pkt); av_frame_unref(u->pic);
    if (av_new_packet(u->pkt, (int)r->at[k].size) < 0 || all_of(r->fd, u->pkt->data, r->at[k].size, r->at[k].at)) return -1;
    if (avcodec_send_packet(u->dec, u->pkt) < 0 || avcodec_receive_frame(u->dec, u->pic) < 0) { avcodec_flush_buffers(u->dec); return -1; }
    if ((u->pic->format != AV_PIX_FMT_YUVJ420P && u->pic->format != AV_PIX_FMT_YUV420P) || u->pic->width != (int)r->head.w || u->pic->height != (int)r->head.h) return -1;
    return 0;
}
void unpacker_close(struct unpacker *u) { avcodec_free_context(&u->dec); av_packet_free(&u->pkt); av_frame_free(&u->pic); }
