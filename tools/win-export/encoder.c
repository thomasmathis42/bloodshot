#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>

#include "convert.inc"
#define ENC_FPS 60
#define ENC_BITRATE 12000000
#define ENC_GOP 60
#define ENC_MAX_B_FRAMES 0

typedef struct EncState {
    int opened;
    int width;
    int height;
    int64_t next_pts;
    int had_error;
    int file_created;
    char out_path[1024];

    AVFormatContext *fmt_ctx;
    AVStream *stream;
    AVCodecContext *codec_ctx;

    AVFrame *nv12_frame;
    AVPacket *pkt;
} EncState;

static EncState g_enc;

static void enc_remove_partial(void) {
    if (g_enc.file_created && g_enc.out_path[0] != '\0') {
        remove(g_enc.out_path);
        g_enc.file_created = 0;
    }
}

static int enc_drain_packets(void) {
    for (;;) {
        int ret = avcodec_receive_packet(g_enc.codec_ctx, g_enc.pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            return 0;
        }
        if (ret < 0) {
            return ret;
        }
        av_packet_rescale_ts(g_enc.pkt, g_enc.codec_ctx->time_base, g_enc.stream->time_base);
        g_enc.pkt->stream_index = g_enc.stream->index;
        ret = av_interleaved_write_frame(g_enc.fmt_ctx, g_enc.pkt);
        av_packet_unref(g_enc.pkt);
        if (ret < 0) {
            return ret;
        }
    }
}

#include "pipeline.inc"

static int enc_reset_state(int remove_file) {
    int close_ret = 0;
    int q_rc = 0;
    if (g_q) {
        q_rc = end_queue();
        if (q_rc == -2) {
            // Worker thread timed out and was abandoned. Do not free AV contexts
            // that the live worker thread may still touch; just reset g_enc so a
            // subsequent session starts clean.
            av_frame_free(&g_enc.nv12_frame);
            graph_reset();
            memset(&g_enc, 0, sizeof(g_enc));
            return -2;
        }
    }
    if (g_enc.pkt) {
        av_packet_free(&g_enc.pkt);
    }
    if (g_enc.nv12_frame) {
        av_frame_free(&g_enc.nv12_frame);
    }
    if (g_enc.codec_ctx) {
        avcodec_free_context(&g_enc.codec_ctx);
    }
    if (g_enc.fmt_ctx) {
        if (g_enc.fmt_ctx->pb && !(g_enc.fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
            int r = avio_closep(&g_enc.fmt_ctx->pb);
            if (r < 0) close_ret = r;
        }
        avformat_free_context(g_enc.fmt_ctx);
        g_enc.fmt_ctx = NULL;
    }
    graph_reset();
    if (remove_file) {
        enc_remove_partial();
    }
    memset(&g_enc, 0, sizeof(g_enc));
    if (q_rc < 0) return q_rc;
    return close_ret;
}

int enc_open(const char *path, int w, int h) {
    int ret = -1;
    const AVCodec *codec = NULL;
    AVDictionary *codec_opts = NULL;
    AVDictionary *mux_opts = NULL;

    if (g_enc.opened) {
        return -1;
    }
    if (!path || path[0] == '\0' || w <= 0 || h <= 0 || (w & 1) != 0 || (h & 1) != 0) {
        return -2;
    }
    if (strlen(path) >= sizeof(g_enc.out_path)) {
        return -2;
    }
    // The writer has already reserved this temporary file with CREATE_NEW.
    memset(&g_enc, 0, sizeof(g_enc));
    g_enc.width = w;
    g_enc.height = h;
    strncpy(g_enc.out_path, path, sizeof(g_enc.out_path) - 1);

    ret = avformat_alloc_output_context2(&g_enc.fmt_ctx, NULL, "mp4", path);
    if (ret < 0 || !g_enc.fmt_ctx) {
        ret = -3;
        goto fail;
    }
    g_enc.fmt_ctx->flags |= AVFMT_FLAG_BITEXACT;

    codec = avcodec_find_encoder_by_name("h264_nvenc");
    if (!codec) {
        ret = -4;
        goto fail;
    }

    g_enc.stream = avformat_new_stream(g_enc.fmt_ctx, NULL);
    if (!g_enc.stream) {
        ret = -5;
        goto fail;
    }
    g_enc.stream->id = (int)(g_enc.fmt_ctx->nb_streams - 1);

    g_enc.codec_ctx = avcodec_alloc_context3(codec);
    if (!g_enc.codec_ctx) {
        ret = -6;
        goto fail;
    }

    g_enc.codec_ctx->codec_id = codec->id;
    g_enc.codec_ctx->codec_type = AVMEDIA_TYPE_VIDEO;
    g_enc.codec_ctx->width = w;
    g_enc.codec_ctx->height = h;
    g_enc.codec_ctx->pix_fmt = AV_PIX_FMT_NV12;
    g_enc.codec_ctx->time_base = (AVRational){1, ENC_FPS};
    g_enc.codec_ctx->framerate = (AVRational){ENC_FPS, 1};
    g_enc.codec_ctx->bit_rate = ENC_BITRATE;
    g_enc.codec_ctx->gop_size = ENC_GOP;
    g_enc.codec_ctx->max_b_frames = ENC_MAX_B_FRAMES;
    g_enc.codec_ctx->color_range = AVCOL_RANGE_MPEG;
    g_enc.codec_ctx->color_primaries = AVCOL_PRI_BT709;
    g_enc.codec_ctx->color_trc = AVCOL_TRC_BT709;
    g_enc.codec_ctx->colorspace = AVCOL_SPC_BT709;
    g_enc.codec_ctx->flags |= AV_CODEC_FLAG_BITEXACT;
    if (g_enc.fmt_ctx->oformat->flags & AVFMT_GLOBALHEADER) {
        g_enc.codec_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    }

    const char *preset = getenv("NVENC_PRESET");
    if (!preset || preset[0] == '\0') {
        preset = "p5";
    } else if (strcmp(preset, "P5") == 0 || strcmp(preset, "p5") == 0) {
        preset = "p5";
    } else if (strcmp(preset, "P4") == 0 || strcmp(preset, "p4") == 0) {
        preset = "p4";
    } else if (strcmp(preset, "P3") == 0 || strcmp(preset, "p3") == 0) {
        preset = "p3";
    } else if (strcmp(preset, "P2") == 0 || strcmp(preset, "p2") == 0) {
        preset = "p2";
    } else if (strcmp(preset, "P1") == 0 || strcmp(preset, "p1") == 0) {
        preset = "p1";
    } else {
        ret = -7;
        goto fail;
    }

    if (av_dict_set(&codec_opts, "profile", "high", 0) < 0 ||
        av_dict_set(&codec_opts, "preset", preset, 0) < 0 ||
        av_dict_set(&codec_opts, "rc", "cbr", 0) < 0) {
        ret = -7;
        goto fail;
    }

    ret = avcodec_open2(g_enc.codec_ctx, codec, &codec_opts);
    av_dict_free(&codec_opts);
    codec_opts = NULL;
    if (ret < 0) {
        ret = -8;
        goto fail;
    }

    ret = avcodec_parameters_from_context(g_enc.stream->codecpar, g_enc.codec_ctx);
    if (ret < 0) {
        ret = -9;
        goto fail;
    }
    g_enc.stream->time_base = (AVRational){1, ENC_FPS};
    g_enc.stream->avg_frame_rate = (AVRational){ENC_FPS, 1};
    g_enc.stream->codecpar->color_range = AVCOL_RANGE_MPEG;
    g_enc.stream->codecpar->color_primaries = AVCOL_PRI_BT709;
    g_enc.stream->codecpar->color_trc = AVCOL_TRC_BT709;
    g_enc.stream->codecpar->color_space = AVCOL_SPC_BT709;

    av_dict_set(&g_enc.stream->metadata, "encoder", "Lavc h264_nvenc", 0);
    g_enc.nv12_frame = av_frame_alloc();
    if (!g_enc.nv12_frame || graph_init(w, h) < 0) {
        ret = -10;
        goto fail;
    }
    g_enc.pkt = av_packet_alloc();
    if (!g_enc.pkt) {
        ret = -14;
        goto fail;
    }

    if (!(g_enc.fmt_ctx->oformat->flags & AVFMT_NOFILE)) {
        ret = avio_open(&g_enc.fmt_ctx->pb, path, AVIO_FLAG_WRITE);
        if (ret < 0) {
            ret = -15;
            goto fail;
        }
        g_enc.file_created = 1;
    }

    if (av_dict_set(&mux_opts, "movflags", "+faststart+write_colr", 0) < 0 ||
        av_dict_set(&mux_opts, "fflags", "+bitexact", 0) < 0) {
        ret = -16;
        goto fail;
    }

    ret = avformat_write_header(g_enc.fmt_ctx, &mux_opts);
    av_dict_free(&mux_opts);
    mux_opts = NULL;
    if (ret < 0) {
        ret = -17;
        goto fail;
    }

    if (begin_queue()) {
        ret = -18;
        goto fail;
    }
    g_enc.opened = 1;
    return 0;

fail:
    av_dict_free(&codec_opts);
    av_dict_free(&mux_opts);
    enc_reset_state(1);
    return ret;
}

int enc_frame(const unsigned char *bgra) {
    if (!g_enc.opened || !bgra || g_enc.had_error) {
        return -1;
    }

    double start = clock_ms();
    if (convert(bgra, g_enc.nv12_frame, g_enc.width, g_enc.height, g_enc.next_pts) < 0) {
        g_enc.had_error = 1;
        return -2;
    }
    if (g_q) g_q->filter_ms += clock_ms() - start;
    g_enc.nv12_frame->pts = g_enc.next_pts++;
    g_enc.nv12_frame->color_range = AVCOL_RANGE_MPEG;
    g_enc.nv12_frame->color_primaries = AVCOL_PRI_BT709;
    g_enc.nv12_frame->color_trc = AVCOL_TRC_BT709;
    g_enc.nv12_frame->colorspace = AVCOL_SPC_BT709;

    if (enqueue(g_enc.nv12_frame) != 0) {
        g_enc.had_error = 1;
        return -1;
    }
    return 0;
}

int enc_close(void) {
    int ret = 0;
    int q_ret = 0;
    int flush_ret = 0;
    int trailer_ret = 0;
    int close_ret = 0;

    if (!g_enc.opened) {
        return -1;
    }

    q_ret = end_queue();
    if (q_ret == -2) {
        // Queue timed out and was abandoned; do not flush/close/free contexts
        // that the live worker thread may still be touching.
        av_frame_free(&g_enc.nv12_frame);
        graph_reset();
        memset(&g_enc, 0, sizeof(g_enc));
        return -2;
    }
    if (q_ret != 0) {
        g_enc.had_error = 1;
    }

    if (!g_enc.had_error) {
        flush_ret = avcodec_send_frame(g_enc.codec_ctx, NULL);
        if (flush_ret >= 0 || flush_ret == AVERROR_EOF) {
            int drain_ret = enc_drain_packets();
            if (drain_ret < 0 && flush_ret >= 0) {
                flush_ret = drain_ret;
            }
        }
    }

    int had_error = g_enc.had_error;
    char out_path[sizeof(g_enc.out_path)];
    memcpy(out_path, g_enc.out_path, sizeof(out_path));
    int file_created = g_enc.file_created;

    trailer_ret = av_write_trailer(g_enc.fmt_ctx);
    close_ret = enc_reset_state(0);

    if (had_error || q_ret < 0) {
        ret = -1;
    } else if (flush_ret < 0 && flush_ret != AVERROR_EOF) {
        ret = flush_ret;
    } else if (trailer_ret < 0) {
        ret = trailer_ret;
    } else if (close_ret < 0) {
        ret = close_ret;
    }

    if (ret != 0 && file_created && out_path[0] != '\0') {
        remove(out_path);
    }
    return ret;
}
