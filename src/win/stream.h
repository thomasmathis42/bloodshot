#pragma once
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <limits.h>

enum { BS_SLOTS=32, BS_VERSION=1, BS_BGRA8=0x41524742, BS_MAGIC=0x31534642 };
typedef struct {
  uint32_t magic, version, width, height, stride, format, fps, slots;
  uint32_t first, end;
  uint64_t frame_bytes, map_bytes;
} StreamSpec;
typedef struct {
  StreamSpec spec;
  LONG next, consumed, abort;
  LONG ready[BS_SLOTS];
  _Alignas(64) unsigned char pixels[];
} FilmStream;

static bool stream_spec(StreamSpec *s, uint32_t w, uint32_t h, uint32_t fps,
                        uint64_t first, uint64_t end) {
  if (!w || !h || w > 16384 || h > 16384 || !fps || fps > 1000 ||
      first >= end || end > INT32_MAX) return false;
  uint64_t bytes = 4ull * w * h;
  uint64_t slots = (512ull << 20) / bytes;
  if (slots > BS_SLOTS) slots = BS_SLOTS;
  if (slots < 3) return false;
  *s = (StreamSpec){BS_MAGIC, BS_VERSION, w, h, w*4, BS_BGRA8, fps, (uint32_t)slots,
                    (uint32_t)first, (uint32_t)end, bytes, sizeof(FilmStream)+slots*bytes};
  return true;
}
static unsigned char *stream_pixels(FilmStream *s, const StreamSpec *spec, uint32_t n) {
  return s->pixels + (n % spec->slots) * spec->frame_bytes;
}

#ifndef STREAM_WRITER
static _Thread_local struct {
  FilmStream *map;
  StreamSpec spec;
  uint32_t frames[BS_SLOTS], sent, assigned, depth;
} channel;

void bloodshot_stream_close(void) {
  if (channel.map) UnmapViewOfFile(channel.map);
  memset(&channel, 0, sizeof channel);
}
uint64_t bloodshot_stream_open(uint32_t w, uint32_t h, uint32_t fps,
                               uint64_t first, uint64_t end, uint64_t depth) {
  const char *name = getenv("BLOODSHOT_STREAM");
  if (!name) return 0;
  StreamSpec spec;
  if (channel.map || !depth || depth > BS_SLOTS ||
      !stream_spec(&spec,w,h,fps,first,end) || depth > spec.slots) return 2;
  HANDLE file = OpenFileMappingA(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, name);
  if (!file) return 2;
  FilmStream *s = MapViewOfFile(file, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, spec.map_bytes);
  CloseHandle(file);
  if (!s) return 2;
  if (memcmp(&s->spec, &spec, sizeof spec)) { UnmapViewOfFile(s); return 2; }
  channel.map = s;
  channel.spec = spec;
  channel.depth = (uint32_t)depth;
  return 1;
}
uint64_t bloodshot_stream_take(void) {
  FilmStream *s = channel.map;
  if (!s) return UINT64_MAX;
  if (channel.assigned - channel.sent >= channel.depth) return UINT64_MAX-1;
  for (;;) {
    if (InterlockedCompareExchange(&s->abort,0,0)) return UINT64_MAX;
    LONG n = InterlockedCompareExchange(&s->next,0,0);
    LONG done = InterlockedCompareExchange(&s->consumed,0,0);
    if (n < (LONG)channel.spec.first || n >= (LONG)channel.spec.end) return UINT64_MAX;
    if (done > n) continue;
    if (n - done >= (LONG)channel.spec.slots) {
      if (channel.assigned > channel.sent) return UINT64_MAX-1;
      Sleep(1);
      continue;
    }
    if (InterlockedCompareExchange(&s->next,n+1,n)==n) {
      channel.frames[channel.assigned++ % channel.depth] = (uint32_t)n;
      return (uint64_t)n;
    }
  }
}
static bool stream_matches(uint64_t n, uint32_t w, uint32_t h) {
  return channel.map && channel.sent < channel.assigned &&
         n == channel.frames[channel.sent % channel.depth] &&
         w == channel.spec.width && h == channel.spec.height;
}
static void stream_publish(uint32_t n) {
  InterlockedExchange(&channel.map->ready[n % channel.spec.slots],(LONG)(n+1));
  channel.sent++;
}
#endif
