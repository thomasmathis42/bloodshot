// Split readback (token "async"): submit copies the finished canvas into a buffer
// of its own and returns at once; collect waits for that copy and hands over the
// pixels. The queue runs in order, so the canvas texture may be redrawn as soon as
// submit returns. Each entry keeps the size and the CPU grade of its own frame,
// because the canvas has moved on by the time it is collected.
#pragma once
#include "stream.h"
#include "../linux/rows.h"
enum { WinReadsMax = 3, WinCopyBands = 8 };
typedef struct {
  WGPUBuffer buffer;
  uint64_t size, ticket;
  WinRequest *request; // set while the copy is in flight
  uint32_t w, h, seed;
  bool grade;
  float cinema[BS_CINEMA_SLOTS];
} WinRead;
static _Thread_local struct {
  WinRead entries[WinReadsMax];
  uint64_t tickets;
} win_reads;

typedef struct {
  uint8_t *out;
  const uint8_t *map;
  size_t tight, stride;
  uint32_t h;
} WinCopy;
static void win_copy_band(void *context, unsigned band) {
  const WinCopy *c = context;
  const uint32_t from = (uint32_t)((uint64_t)c->h * band / WinCopyBands);
  const uint32_t to = (uint32_t)((uint64_t)c->h * (band + 1) / WinCopyBands);
  if (c->tight == c->stride) {
    memcpy(c->out + from * c->tight, c->map + from * c->stride, (to - from) * c->tight);
    return;
  }
  for (uint32_t y = from; y < to; ++y)
    memcpy(c->out + y * c->tight, c->map + y * c->stride, c->tight);
}
static void win_read_drop(WinRead *r) {
  if (r->request) {
    // Pending: the callback now owns the request and frees it.
    int expected = 0;
    if (!atomic_compare_exchange_strong(&r->request->state, &expected, 2))
      free(r->request);
  }
  if (r->buffer) wgpuBufferRelease(r->buffer); // also unmaps
  *r = (WinRead){0};
}
// How many frames may be in flight, or 0 when the switch is off.
uint64_t bloodshot_canvas_read_slots(void) {
  static _Thread_local signed char on = -1;
  if (on < 0) on = win_opt("async");
  return on ? WinReadsMax : 0;
}
void bloodshot_canvas_read_cancel(uint64_t ticket) {
  if (!ticket) return;
  for (unsigned i = 0; i < WinReadsMax; ++i) {
    if (win_reads.entries[i].request && win_reads.entries[i].ticket == ticket) {
      win_read_drop(&win_reads.entries[i]);
      return;
    }
  }
}
// The ticket of the copy, or 0 with canvas_last_error set.
uint64_t bloodshot_canvas_read_submit(uint32_t w, uint32_t h) {
  if (!w || !h || w > (UINT32_MAX - 255u) / 4u || !frame.finished ||
      frame.w != w || frame.h != h || !win.texture || win.owner != selected ||
      win.w != w || win.h != h || !win_ensure())
    return frame.error[0] ? 0 : fail("no finished canvas of this size to read");
  WinRead *r = NULL;
  for (unsigned i = 0; i < WinReadsMax && !r; ++i)
    if (!win_reads.entries[i].request) r = &win_reads.entries[i];
  if (!r) return fail("too many canvas reads in flight");
  uint64_t size = (uint64_t)win_stride(w) * h;
  if (r->size != size) {
    win_read_drop(r);
    r->buffer = buffer(win.device, size, WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead);
    if (!r->buffer) return fail("cannot create a Windows readback buffer");
    r->size = size;
  }
  WinRequest *request = calloc(1, sizeof *request);
  if (!request) return fail("cannot allocate a canvas read");
  WGPUCommandEncoder encoder = win_encoder();
  if (!encoder) { free(request); return fail("cannot encode a canvas read"); }
  if (frame.output_pending && gpu.output) {
    wgpuCommandEncoderCopyBufferToBuffer(encoder, gpu.output, 0, r->buffer, 0, size);
    frame.output_pending = false;
  } else {
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = win.texture;
    WGPUTexelCopyBufferInfo dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    dst.buffer = r->buffer;
    dst.layout.bytesPerRow = win_stride(w);
    dst.layout.rowsPerImage = h;
    WGPUExtent3D extent = {w, h, 1};
    wgpuCommandEncoderCopyTextureToBuffer(encoder, &src, &dst, &extent);
  }
  if (!win_flush()) { free(request); return frame.error[0] ? 0 : fail("cannot finish a canvas read"); }
  r->request = request;
  r->w = w;
  r->h = h;
  r->grade = frame.grade;
  r->seed = frame.params.seed;
  memcpy(r->cinema, frame.cinema, sizeof r->cinema);
  r->ticket = ++win_reads.tickets;
  WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
  callback.mode = WGPUCallbackMode_AllowProcessEvents;
  callback.callback = win_mapped;
  callback.userdata1 = request;
  wgpuBufferMapAsync(r->buffer, WGPUMapMode_Read, 0, size, callback);
  return r->ticket;
}
// Waits for one submitted copy. A short destination can be retried with the same ticket.
uint64_t bloodshot_canvas_read_collect(uint64_t ticket, uint8_t *out, uint64_t n) {
  WinRead *r = NULL;
  for (unsigned i = 0; ticket && i < WinReadsMax && !r; ++i)
    if (win_reads.entries[i].request && win_reads.entries[i].ticket == ticket)
      r = &win_reads.entries[i];
  if (!r) return fail("unknown canvas read");
  if (!out || (uint64_t)r->w * r->h > n / 4u) {
    return fail("GPU canvas output BGRA slice too small");
  }
  if (!win_wait(win.instance, win.device, r->request, true)) {
    r->request = NULL; // timed out: the callback owns it now
    win_read_drop(r);
    return fail("timed out waiting for a canvas read");
  }
  const bool mapped = r->request->mapped;
  free(r->request);
  r->request = NULL;
  const uint8_t *map = mapped ? wgpuBufferGetConstMappedRange(r->buffer, 0, (size_t)r->size) : NULL;
  if (!map) {
    win_read_drop(r);
    return frame.error[0] ? 0 : fail("cannot map a canvas read");
  }
  WinCopy copy = {.out = out, .map = map, .tight = 4u * (size_t)r->w,
                  .stride = win_stride(r->w), .h = r->h};
  bs_rows(WinCopyBands, win_copy_band, &copy);
  wgpuBufferUnmap(r->buffer);
  return !r->grade || bloodshot_cinema_post_slice(out, n, r->w, r->h, r->cinema,
                                                  BS_CINEMA_SLOTS, r->seed);
}

uint64_t bloodshot_stream_collect(uint64_t ticket, uint64_t frame_no) {
  for (unsigned i = 0; i < WinReadsMax; ++i) {
    WinRead *r = &win_reads.entries[i];
    if (!r->request || r->ticket != ticket) continue;
    if (!stream_matches(frame_no, r->w, r->h)) {
      win_read_drop(r);
      return fail("stream frame or shape mismatch");
    }
    unsigned char *out = stream_pixels(channel.map, &channel.spec, (uint32_t)frame_no);
    if (!bloodshot_canvas_read_collect(ticket, out, channel.spec.frame_bytes)) return 0;
    stream_publish((uint32_t)frame_no);
    return 1;
  }
  return fail("unknown stream ticket");
}
