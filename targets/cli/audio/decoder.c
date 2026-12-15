// SPDX-License-Identifier: AGPL-3.0-or-later
#include "decoder.h"
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#endif
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>

void audio_init(void) { av_log_set_level(AV_LOG_ERROR); }

struct Decoder {
    const uint8_t *data;
    int64_t length, offset, left;
    AVIOContext *io;
    float *ring, first;
    int size, cursor, replay, pending, ended, failure;
    AVFormatContext *input;
    AVCodecContext *codec;
    AVPacket *packet;
    AVFrame *frame;
    SwrContext *swr;
    int stream, rate, stereo;
    float *samples;
    unsigned capacity;
    int sample_rate, format;
    AVChannelLayout layout;
    int pos, bytes;
};

void audio_destroy(Decoder *d) {
    if (!d) return;
    av_channel_layout_uninit(&d->layout);
    av_free(d->samples);
    swr_free(&d->swr);
    av_frame_free(&d->frame);
    av_packet_free(&d->packet);
    avcodec_free_context(&d->codec);
    avformat_close_input(&d->input);
    if (d->io) av_freep(&d->io->buffer);
    avio_context_free(&d->io);
    free(d->ring);
    free(d);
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
            AVChannelLayout output; av_channel_layout_default(&output,1+d->stereo);
            rc = swr_alloc_set_opts2(&d->swr, &output, AV_SAMPLE_FMT_FLT, d->rate,
                                     &f->ch_layout, f->format, f->sample_rate, 0, NULL);
            if (rc < 0 || (rc = swr_init(d->swr)) < 0) return rc;
        }
        // A shape change requires draining and reconfiguring. Reject it in
        // the reader instead of interpreting planar buffers with stale metadata.
        if (!flush && (f->sample_rate != d->sample_rate || f->format != d->format ||
                       av_channel_layout_compare(&d->layout, &f->ch_layout)))
            return AVERROR_INPUT_CHANGED;
        // Bound buffering to one decoded frame, even for long FLAC blocks.
        int need = swr_get_out_samples(d->swr, flush ? 0 : f->nb_samples);
        if (need <= 0) return need;
        if (need > INT_MAX / (int)sizeof(float) / 2) return AVERROR(ENOMEM);
        av_fast_malloc(&d->samples, &d->capacity, need * (1+d->stereo) * sizeof(float));
        if (!d->samples) return AVERROR(ENOMEM);
        uint8_t *out = (uint8_t *)d->samples;
        rc = swr_convert(d->swr, &out, need,
                         flush ? NULL : (const uint8_t **)f->extended_data,
                         flush ? 0 : f->nb_samples);
        av_frame_unref(f);
        if (rc != 0 || flush) return rc > 0 ? rc*(1+d->stereo) : rc;
    }
}


static int pull(Decoder *d, float *out, int count) {
    int used = 0;
    while (used < count && !d->ended) {
        if (d->pos == d->bytes) {
            int n = refill(d);
            if (n < 0) return d->failure = n;
            if (!n) { d->ended = 1; break; }
            d->pos = 0;
            d->bytes = n;
        }
        int n = FFMIN(count-used, d->bytes-d->pos);
        memcpy(out+used, d->samples+d->pos, n*sizeof(float));
        used += n;
        d->pos += n;
    }
    return used;
}

// The one-sample lookahead prevents an overlap-only final query at exact EOF.
int audio_next(Decoder *d, int64_t duration, int overlap) {
    if (duration <= overlap || overlap < 0) return AVERROR(EINVAL);
    int rc = pull(d, &d->first, 1);
    if (rc <= 0) return rc;
    if (d->ring) d->replay = d->size;
    else if (overlap) {
        d->ring = calloc(overlap, sizeof(float));
        if (!d->ring) return AVERROR(ENOMEM);
        d->size = overlap;
    }
    d->pending = 1;
    d->left = duration;
    return 1;
}

int audio_read(void *decoder, float *out, int count) {
    Decoder *d = decoder;
    if (d->failure) return d->failure;
    count = FFMIN(count,d->left);
    int used = 0;
    while (d->replay && used < count) {
        out[used++] = d->ring[d->cursor];
        d->cursor = (d->cursor+1)%d->size;
        d->replay--;
    }
    int fresh = used;
    if (d->pending && used < count) {
        out[used++] = d->first;
        d->pending = 0;
    }
    int n = pull(d,out+used,count-used);
    if (n<0) return n;
    used += n;
    while (d->size && fresh < used) {
        int copy = FFMIN(used-fresh,d->size-d->cursor);
        memcpy(d->ring+d->cursor,out+fresh,copy*sizeof(float));
        d->cursor = (d->cursor+copy)%d->size;
        fresh += copy;
    }
    d->left -= used;
    return used;
}

static int read_bytes(void *opaque, uint8_t *out, int n) {
    Decoder *d = opaque;
    if (d->data) {
        n = FFMIN(n,d->length-d->offset);
        memcpy(out,d->data+d->offset,n);
        d->offset += n;
    } else {
#ifdef _WIN32
        n = _read(0,out,n);
#else
        n = read(0,out,n);
#endif
        if (n<0) return AVERROR(errno);
    }
    return n ? n : AVERROR_EOF;
}

static int64_t seek_bytes(void *opaque, int64_t off, int whence) {
    Decoder *d = opaque;
    if (whence == AVSEEK_SIZE) return d->length;
    int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? d->offset :
                   whence == SEEK_END ? d->length : -1;
    if (base<0 || off < -base || off > d->length-base) return AVERROR(EINVAL);
    return d->offset = base+off;
}

static int deny_open(AVFormatContext *ctx, AVIOContext **io, const char *url,
                     int flags, AVDictionary **options) {
    (void)ctx; (void)io; (void)url; (void)flags; (void)options;
    return AVERROR(EACCES);
}

Decoder *audio_open(const char *path, const uint8_t *data, size_t size, int rate, int raw) {
    Decoder *d = calloc(1,sizeof(*d));
    if (!d) return NULL;
    d->rate = rate;
    d->left = INT64_MAX;
    const AVCodec *codec = NULL;
    int rc = AVERROR(ENOMEM);
    d->input = avformat_alloc_context();
    if (!d->input) goto fail;
    if (!path || data) {
        d->data = data;
        d->length = size;
#ifdef _WIN32
        if (!data) _setmode(0,_O_BINARY);
#endif
        uint8_t *buf = av_malloc(32768);
        if (!buf) goto fail;
        d->io = avio_alloc_context(buf,32768,0,d,read_bytes,NULL,data ? seek_bytes : NULL);
        if (!d->io) { av_free(buf); goto fail; }
        d->input->pb = d->io;
        d->input->io_open = deny_open;
        path = NULL;
    }
    AVDictionary *opts = NULL;
    if (raw) av_dict_set_int(&opts,"sample_rate",rate,0);
    rc = avformat_open_input(&d->input,path,raw ? av_find_input_format("f32le") : NULL,&opts);
    av_dict_free(&opts);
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
    return d;
fail:
    fprintf(stderr, "%s: %s\n", path ? path : "stream", av_err2str(rc));
    audio_destroy(d);
    errno = EIO;
    return NULL;
}

const void *audio_tag(Decoder *d, const void *prev, const char **key, const char **value) {
    const AVDictionaryEntry *e = av_dict_iterate(d->input->metadata, prev);
    if (e) { *key=e->key; *value=e->value; }
    return e;
}

void audio_free(void *bytes) { av_free(bytes); }

static int16_t pcm16(float f) {
    return (int16_t)lrintf(av_clipf(f * 32768.f, -32768.f, 32767.f));
}

static int encode(Decoder *d, AVIOContext *io, int wav, int channels, int64_t limit);

int audio_export(Decoder *d, const char *path, int wav) {
    AVIOContext *io = NULL;
    if (avio_open(&io,path,AVIO_FLAG_WRITE)<0) return -1;
    int rc = 0;
    if (wav) rc = encode(d,io,1,1,INT64_MAX);
    else {
        float samples[4096];
        int n;
        while ((n=audio_read(d,samples,4096))>0 && !io->error)
            avio_write(io,(uint8_t *)samples,n*sizeof(float));
        if (n<0 || io->error) rc=-1;
    }
    return avio_closep(&io)<0 ? -1 : rc;
}

static int encode(Decoder *d, AVIOContext *io, int wav, int channels, int64_t limit) {
    AVFormatContext *fmt = NULL;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    const AVCodec *codec = avcodec_find_encoder(wav ? AV_CODEC_ID_PCM_S16LE : AV_CODEC_ID_AAC);
    AVCodecContext *enc = avcodec_alloc_context3(codec);
    int rc=-1;
    if (!pkt || !frame || !codec || !enc ||
        avformat_alloc_output_context2(&fmt,NULL,wav ? "wav":"mp4",NULL)<0) goto end;
    fmt->pb=io;
    AVStream *stream=avformat_new_stream(fmt,NULL);
    if (!stream) goto end;
    enc->sample_rate=d->rate;
    enc->time_base=(AVRational){1,d->rate};
    enc->sample_fmt=wav ? AV_SAMPLE_FMT_S16 : AV_SAMPLE_FMT_FLTP;
    enc->bit_rate=192000;
    av_channel_layout_default(&enc->ch_layout,channels);
    enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (avcodec_open2(enc,codec,NULL)<0 ||
        avcodec_parameters_from_context(stream->codecpar,enc)<0) goto end;
    stream->time_base=enc->time_base;
    if (avformat_write_header(fmt,NULL)<0) goto end;
    frame->format=enc->sample_fmt;
    frame->ch_layout=enc->ch_layout;
    frame->sample_rate=d->rate;
    frame->nb_samples=1024;
    if (av_frame_get_buffer(frame,0)<0) goto end;
    int64_t written=0;
    for (;;) {
        float x[2048];
        int count=audio_read(d,x,channels*FFMIN(limit-written,1024));
        if (count<0) goto end;
        if (count) {
            frame->nb_samples=1024;
            if (av_frame_make_writable(frame)<0) goto end;
            for (int i=0;i<count;i++) {
                if (wav) ((int16_t *)frame->data[0])[i]=pcm16(x[i]);
                else ((float *)frame->data[i%channels])[i/channels]=x[i];
            }
            frame->pts=written;
            frame->nb_samples=count/channels;
            written+=frame->nb_samples;
        }
        if (avcodec_send_frame(enc,count ? frame : NULL)<0) goto end;
        int ret;
        while ((ret=avcodec_receive_packet(enc,pkt))>=0) {
            av_packet_rescale_ts(pkt,enc->time_base,stream->time_base);
            if (av_interleaved_write_frame(fmt,pkt)<0) goto end;
        }
        if (ret==AVERROR_EOF) break;
        if (ret!=AVERROR(EAGAIN) || !count) goto end;
    }
    if (written && av_write_trailer(fmt)>=0 && !io->error) rc=0;
end:
    avcodec_free_context(&enc);
    av_packet_free(&pkt);
    av_frame_free(&frame);
    avformat_free_context(fmt);
    return rc;
}

int audio_preview(Decoder *d, double start, double seconds, int wav, uint8_t **bytes) {
    if (!isfinite(start) || !isfinite(seconds) || start<0 || seconds<=0 ||
        start>INT_MAX || seconds>INT_MAX) return -1;
    d->stereo=1;
    int64_t skip=llround(start*d->rate)*2;
    while (skip>0) {
        float buf[4096];
        int n=audio_read(d,buf,FFMIN(skip,4096));
        if (n<=0) return -1;
        skip-=n;
    }
    AVIOContext *io=NULL;
    if (avio_open_dyn_buf(&io)<0) return -1;
    int rc=encode(d,io,wav,2,llround(seconds*d->rate));
    int size=avio_close_dyn_buf(io,bytes);
    return rc<0 ? -1 : size;
}
