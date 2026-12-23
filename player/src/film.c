#include "film.h"
#include <stdio.h>
#include <string.h>

void film_copy(const struct film *f, struct surface *s) {
    const AVFrame *p = f->pic;
    uint32_t w = f->w, h = f->h;
    for (uint32_t y = 0; y < h; y++) memcpy(s->y + (size_t)y * s->pitch, p->data[0] + (ptrdiff_t)y * p->linesize[0], w);
    for (uint32_t y = 0; y < h / 2; y++) {
        uint8_t *restrict o = s->uv + (size_t)y * s->pitch;
        const uint8_t *restrict u = p->data[1] + (ptrdiff_t)y * p->linesize[1], *restrict v = p->data[2] + (ptrdiff_t)y * p->linesize[2];
        for (uint32_t x = 0; x < w / 2; x++) { o[2 * x] = u[x]; o[2 * x + 1] = v[x]; }
    }
}

int film_open(struct film *f, const char *path, uint32_t w, uint32_t h) {
    memset(f, 0, sizeof *f);
    f->w = w; f->h = h;
    av_log_set_level(AV_LOG_WARNING);
    int e = avformat_open_input(&f->fmt, path, 0, 0);
    if (e < 0) { fprintf(stderr, "can't open %s: %s\n", path, av_err2str(e)); return -1; }
    if ((e = avformat_find_stream_info(f->fmt, 0)) < 0) { fprintf(stderr, "can't read %s: %s\n", path, av_err2str(e)); return -1; }
    const AVCodec *codec = 0;
    f->vs = av_find_best_stream(f->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (f->vs < 0 || !codec) { fprintf(stderr, "no H.264 video in %s\n", path); return -1; }
    AVStream *st = f->fmt->streams[f->vs];
    if (st->codecpar->width != (int)w || st->codecpar->height != (int)h) {
        fprintf(stderr, "%s is %dx%d and the screen needs %ux%u. Run player/convert.sh on it first\n", path, st->codecpar->width, st->codecpar->height, w, h);
        return -1;
    }
    f->tick = av_q2d(st->time_base) * 1e3;
    f->frame_ms = st->avg_frame_rate.num ? 1e3 / av_q2d(st->avg_frame_rate) : 1e3 / 30;
    f->dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(f->dec, st->codecpar);
    f->dec->thread_count = 3;
    if ((e = avcodec_open2(f->dec, codec, 0)) < 0) { fprintf(stderr, "decoder: %s\n", av_err2str(e)); return -1; }
    f->pkt = av_packet_alloc();
    f->pic = av_frame_alloc();
    return 0;
}

/* hand every finished frame to `sink`; returns 0 to go on, -1 on error, 1 when told to stop */
static int drain(struct film *f, film_sink sink, void *ctx) {
    for (;;) {
        int e = avcodec_receive_frame(f->dec, f->pic);
        if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) return 0;
        if (e < 0) { fprintf(stderr, "decode: %s\n", av_err2str(e)); return -1; }
        if (f->pic->format != AV_PIX_FMT_YUV420P) { fprintf(stderr, "unsupported pixel format. Run player/convert.sh first\n"); return -1; }
        f->last = f->base + (f->pic->best_effort_timestamp - f->fmt->streams[f->vs]->start_time) * f->tick;
        f->decoded++;
        int r = sink(f, ctx);
        av_frame_unref(f->pic);
        if (r) return r;
    }
}
int film_pass(struct film *f, film_sink sink, void *ctx) {
    int e, r;
    long before = f->decoded;
    while ((e = av_read_frame(f->fmt, f->pkt)) >= 0) {
        if (f->pkt->stream_index == f->vs) {
            e = avcodec_send_packet(f->dec, f->pkt);
            av_packet_unref(f->pkt);
            if (e < 0) { fprintf(stderr, "decode: %s\n", av_err2str(e)); return -1; }
            if ((r = drain(f, sink, ctx))) return r;
        } else av_packet_unref(f->pkt);
    }
    if (e != AVERROR_EOF) { fprintf(stderr, "read: %s\n", av_err2str(e)); return -1; }
    avcodec_send_packet(f->dec, 0);
    if ((r = drain(f, sink, ctx))) return r;
    if (f->decoded == before) { fprintf(stderr, "no frames decoded\n"); return -1; }
    avcodec_flush_buffers(f->dec);
    f->base = f->last + f->frame_ms; /* the next loop follows on without a gap */
    e = avformat_seek_file(f->fmt, f->vs, INT64_MIN, f->fmt->streams[f->vs]->start_time, INT64_MAX, 0);
    if (e < 0) { fprintf(stderr, "rewind: %s\n", av_err2str(e)); return -1; }
    return 0;
}
