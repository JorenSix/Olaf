// SPDX-License-Identifier: AGPL-3.0-or-later
// Native macOS experiment. One decoder and resampler per open file.
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>

typedef struct {
    AVFormatContext *input;
    AVCodecContext *codec;
    AVPacket *packet;
    AVFrame *frame;
    SwrContext *swr;
    int stream, rate;
    float *samples;
    unsigned capacity;
    int sample_rate, format;
    AVChannelLayout layout;
    int pos, bytes;
} Decoder;

static int close_audio(void *opaque) {
    Decoder *d = opaque;
    av_channel_layout_uninit(&d->layout);
    av_free(d->samples);
    swr_free(&d->swr);
    av_frame_free(&d->frame);
    av_packet_free(&d->packet);
    avcodec_free_context(&d->codec);
    avformat_close_input(&d->input);
    free(d);
    return 0;
}

// Drain every packet before sending the next. At input EOF a null packet
// drains the codec, then null input drains the resampler's delayed samples.
static int refill(Decoder *d) {
    for (;;) {
        AVFrame *f = d->frame;
        int rc = avcodec_receive_frame(d->codec, f);
        if (rc == AVERROR(EAGAIN)) {
            rc = av_read_frame(d->input, d->packet);
            if (rc == AVERROR_EOF) {
                if (d->input->pb && d->input->pb->error) return d->input->pb->error;
                rc = avcodec_send_packet(d->codec, NULL);
            } else if (rc >= 0) {
                if (d->packet->stream_index == d->stream)
                    rc = avcodec_send_packet(d->codec, d->packet);
                av_packet_unref(d->packet);
            }
            if (rc < 0) return rc;
            continue;
        }
        const int flush = rc == AVERROR_EOF;
        if (rc < 0 && !flush) return rc;
        if (!d->swr) {
            if (flush) return AVERROR_INVALIDDATA;
            d->sample_rate = f->sample_rate;
            d->format = f->format;
            if ((rc = av_channel_layout_copy(&d->layout, &f->ch_layout)) < 0) return rc;
            AVChannelLayout mono = AV_CHANNEL_LAYOUT_MONO;
            rc = swr_alloc_set_opts2(&d->swr, &mono, AV_SAMPLE_FMT_FLT, d->rate,
                                     &f->ch_layout, f->format, f->sample_rate, 0, NULL);
            if (rc < 0 || (rc = swr_init(d->swr)) < 0) return rc;
        }
        // A shape change requires draining and reconfiguring. Reject it in
        // this trial instead of interpreting planar buffers with stale metadata.
        if (!flush && (f->sample_rate != d->sample_rate || f->format != d->format ||
                       av_channel_layout_compare(&d->layout, &f->ch_layout)))
            return AVERROR_INPUT_CHANGED;
        // Bound buffering to one decoded frame, even for long FLAC blocks.
        int need = swr_get_out_samples(d->swr, flush ? 0 : f->nb_samples);
        if (need <= 0) return need;
        if (need > INT_MAX / (int)sizeof(float)) return AVERROR(ENOMEM);
        av_fast_malloc(&d->samples, &d->capacity, need * sizeof(float));
        if (!d->samples) return AVERROR(ENOMEM);
        uint8_t *out = (uint8_t *)d->samples;
        rc = swr_convert(d->swr, &out, need,
                         flush ? NULL : (const uint8_t **)f->extended_data,
                         flush ? 0 : f->nb_samples);
        av_frame_unref(f);
        if (rc != 0 || flush) return rc;
    }
}

static int read_audio(void *opaque, char *out, int size) {
    Decoder *d = opaque;
    if (d->pos == d->bytes) {
        int n = refill(d);
        if (n < 0) {
            fprintf(stderr, "Audio decode failed: %s\n", av_err2str(n));
            errno = EIO;
            return -1;
        }
        if (!n) return 0;
        d->pos = 0;
        d->bytes = n * sizeof(float);
    }
    if (size > d->bytes - d->pos) size = d->bytes - d->pos;
    memcpy(out, (char *)d->samples + d->pos, size);
    d->pos += size;
    return size;
}

/** Open local audio as mono float PCM. The caller owns the stream via fclose. */
FILE *olaf_decode_open(const char *path, int rate) {
    Decoder *d = calloc(1, sizeof(*d));
    if (!d) return NULL;
    d->rate = rate;
    const AVCodec *codec = NULL;
    int rc = avformat_open_input(&d->input, path, NULL, NULL);
    if (rc < 0 || (rc = avformat_find_stream_info(d->input, NULL)) < 0) goto fail;
    rc = av_find_best_stream(d->input, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0);
    if (rc < 0) goto fail;
    d->stream = rc;
    d->packet = av_packet_alloc();
    d->frame = av_frame_alloc();
    d->codec = avcodec_alloc_context3(codec);
    rc = AVERROR(ENOMEM);
    if (!d->codec || !d->packet || !d->frame) goto fail;
    AVStream *stream = d->input->streams[d->stream];
    rc = avcodec_parameters_to_context(d->codec, stream->codecpar);
    if (rc < 0) goto fail;
    d->codec->thread_count = 1;
    d->codec->pkt_timebase = stream->time_base;
    rc = avcodec_open2(d->codec, codec, NULL);
    if (rc < 0) goto fail;
    FILE *file = funopen(d, read_audio, NULL, NULL, close_audio);
    if (file) return file;
    rc = AVERROR(errno);
fail:
    fprintf(stderr, "%s: %s\n", path, av_err2str(rc));
    close_audio(d);
    errno = EIO;
    return NULL;
}
