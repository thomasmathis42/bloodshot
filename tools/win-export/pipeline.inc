// One ordered NVENC session per QueueState. Transfer ownership of filtered frames
// to it so libavfilter can process the next input while NVENC accepts this one.
// Each session owns its own refcounted QueueState so a timeout never frees memory
// that a live worker thread may still access and never terminates the host process.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

enum { Depth = 5 };

#ifndef ENC_QUEUE_WAIT_MS
#define ENC_QUEUE_WAIT_MS 15000
#endif
#ifndef ENC_FEED_WAIT_MS
#define ENC_FEED_WAIT_MS 30000
#endif
#ifndef ENC_JOIN_WAIT_MS
#define ENC_JOIN_WAIT_MS 15000
#endif

typedef struct QueueState {
    AVFrame *queue[Depth];
    HANDLE empty;
    HANDLE filled;
    HANDLE thread;
    LONG refcount;
    LONG failed;
    LONG abandoned;
    unsigned pos;
    char partial[sizeof(g_enc.out_path)];
    double wait_ms;
    double filter_ms;
    double codec_ms;

    // Borrowed during normal execution; ownership stays with worker only if abandoned.
    AVCodecContext *codec_ctx;
    AVFormatContext *fmt_ctx;
    AVStream *stream;
    AVPacket *pkt;
} QueueState;

static QueueState *g_q;

static double clock_ms(void) {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return 1000.0 * t.QuadPart / f.QuadPart;
}

static void queue_destroy(QueueState *q) {
    if (!q) return;
    for (int i = 0; i < Depth; ++i) {
        if (q->queue[i]) av_frame_free(&q->queue[i]);
    }
    if (q->thread) { CloseHandle(q->thread); q->thread = NULL; }
    if (q->empty)  { CloseHandle(q->empty);  q->empty  = NULL; }
    if (q->filled) { CloseHandle(q->filled); q->filled = NULL; }
    // At the last reference the producer has detached and the worker is done.
    if (q->abandoned) {
        av_packet_free(&q->pkt);
        avcodec_free_context(&q->codec_ctx);
        if (q->fmt_ctx->pb) avio_closep(&q->fmt_ctx->pb);
        avformat_free_context(q->fmt_ctx);
        if (q->partial[0]) remove(q->partial);
    }
    free(q);
}

static void queue_release(QueueState *q) {
    if (!q) return;
    if (InterlockedDecrement(&q->refcount) == 0) {
        queue_destroy(q);
    }
}

static int queue_drain_packets(QueueState *q) {
    for (;;) {
        int ret = avcodec_receive_packet(q->codec_ctx, q->pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            return 0;
        }
        if (ret < 0) {
            return ret;
        }
        av_packet_rescale_ts(q->pkt, q->codec_ctx->time_base, q->stream->time_base);
        q->pkt->stream_index = q->stream->index;
        ret = av_interleaved_write_frame(q->fmt_ctx, q->pkt);
        av_packet_unref(q->pkt);
        if (ret < 0) {
            return ret;
        }
    }
}

static DWORD WINAPI feed(void *arg) {
    QueueState *q = (QueueState *)arg;
    unsigned n = 0;
    DWORD rc = 0;
    for (;;) {
        if (WaitForSingleObject(q->filled, ENC_FEED_WAIT_MS) != WAIT_OBJECT_0) {
            InterlockedExchange(&q->failed, 1);
            rc = 1;
            break;
        }
        if (InterlockedCompareExchange(&q->abandoned, 0, 0)) {
            rc = 1;
            break;
        }
        AVFrame *f = q->queue[n++ % Depth];
        if (!f || !f->buf[0]) {
            rc = 0;
            break;
        }
        double begin = clock_ms();
        if (avcodec_send_frame(q->codec_ctx, f) < 0 || queue_drain_packets(q) < 0) {
            InterlockedExchange(&q->failed, 1);
            av_frame_unref(f);
            ReleaseSemaphore(q->empty, 1, NULL);
            rc = 1;
            break;
        }
        q->codec_ms += clock_ms() - begin;
        av_frame_unref(f);
        ReleaseSemaphore(q->empty, 1, NULL);
    }
    queue_release(q);
    return rc;
}

static int begin_queue(void) {
    if (g_q) return -1;
    QueueState *q = (QueueState *)calloc(1, sizeof(*q));
    if (!q) return -1;
    q->refcount = 1;
    q->codec_ctx = g_enc.codec_ctx;
    q->fmt_ctx = g_enc.fmt_ctx;
    q->stream = g_enc.stream;
    q->pkt = g_enc.pkt;
    if (g_enc.file_created) memcpy(q->partial, g_enc.out_path, sizeof q->partial);

    q->empty = CreateSemaphoreA(NULL, Depth, Depth, NULL);
    q->filled = CreateSemaphoreA(NULL, 0, Depth, NULL);
    if (!q->empty || !q->filled) {
        queue_destroy(q);
        return -1;
    }
    for (int i = 0; i < Depth; ++i) {
        q->queue[i] = av_frame_alloc();
        if (!q->queue[i]) {
            queue_destroy(q);
            return -1;
        }
    }
    // Grant the worker its own reference before starting the thread.
    InterlockedIncrement(&q->refcount);
    q->thread = CreateThread(NULL, 0, feed, q, 0, NULL);
    if (!q->thread) {
        InterlockedDecrement(&q->refcount);
        queue_destroy(q);
        return -1;
    }
    g_q = q;
    return 0;
}

static int enqueue(AVFrame *frame) {
    QueueState *q = g_q;
    if (!q || !q->thread) return -1;
    double begin = clock_ms();
    HANDLE wait[2] = { q->thread, q->empty };
    DWORD w = WaitForMultipleObjects(2, wait, FALSE, ENC_QUEUE_WAIT_MS);
    if (w != WAIT_OBJECT_0 + 1 || InterlockedCompareExchange(&q->failed, 0, 0)) {
        InterlockedExchange(&q->failed, 1);
        return -1;
    }
    q->wait_ms += clock_ms() - begin;
    if (frame) {
        av_frame_move_ref(q->queue[q->pos++ % Depth], frame);
    } else {
        // Ensure sentinel slot has no buffer attached.
        av_frame_unref(q->queue[q->pos % Depth]);
    }
    if (!ReleaseSemaphore(q->filled, 1, NULL)) {
        InterlockedExchange(&q->failed, 1);
        return -1;
    }
    return 0;
}

// Returns 0 on clean join, -1 on worker/enqueue error, -2 on join timeout (abandoned).
static int end_queue(void) {
    QueueState *q = g_q;
    if (!q) return 0;

    int rc = 0;
    if (enqueue(NULL) != 0) {
        rc = -1;
    }
    g_q = NULL;
    // Wait bounded time; never ExitProcess and never free live worker state on timeout.
    DWORD w = WaitForSingleObject(q->thread, ENC_JOIN_WAIT_MS);
    if (w != WAIT_OBJECT_0) {
        InterlockedExchange(&q->failed, 1);
        InterlockedExchange(&q->abandoned, 1);
        // A sleeping consumer must see abandonment even if enqueue failed.
        ReleaseSemaphore(q->filled, 1, NULL);
        queue_release(q);
        return -2;
    }
    DWORD code = 1;
    if (!GetExitCodeThread(q->thread, &code) || code != 0 ||
        InterlockedCompareExchange(&q->failed, 0, 0)) {
        rc = -1;
    }
    if (q->pos) {
        fprintf(stderr, "filter=%.3f wait=%.3f codec=%.3f ms\n",
                q->filter_ms / q->pos, q->wait_ms / q->pos, q->codec_ms / q->pos);
    }
    queue_release(q);
    return rc;
}
