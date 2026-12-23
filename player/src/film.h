/* Reads and decodes a converted MP4. See film.c. */
#pragma once
#include "display.h"
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>

struct film {
    AVFormatContext *fmt;
    AVCodecContext *dec;
    AVPacket *pkt;
    AVFrame *pic;
    int vs;
    double tick, frame_ms, base, last;
    long decoded;
    uint32_t w, h;
};

typedef int (*film_sink)(struct film *f, void *ctx);              /* called with a new picture in f->pic, due at f->last */

int film_open(struct film *f, const char *path, uint32_t w, uint32_t h); /* 0, or -1 with a message on stderr */
int film_pass(struct film *f, film_sink sink, void *ctx);         /* the whole film once, then rewind. 0, -1 on error, or what sink returned */
void film_copy(const struct film *f, struct surface *s);          /* f->pic into s, as NV12 */
