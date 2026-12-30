// Reusable GPU buffers for geometry.h on Windows (token "pool").
//
// wgpuQueueWriteBuffer runs before the next submit, whatever was recorded first.
// Rewriting a buffer that a recorded but unsubmitted draw reads would therefore
// change that draw. So a leased buffer stays leased until the submit that carries
// its draw: every lease is stamped with win_pool_epoch, and gpu.h advances the
// epoch right after a submit. After that a rewrite is safe even while the GPU is
// still busy, because the queue keeps writes and submits in order.
//
// Contract: call win_pool_submitted() only when no recorded geometry is still
// waiting for its submit. Forgetting to call it is harmless: nothing is reused and
// draws fall back to one-off buffers once the pool is full.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <webgpu/webgpu.h>
#include "../linux/canvas_wgpu_shared.h"
#include "opt.h"
enum { WinPoolSlots = 24, WinPoolConst = 32, WinPoolMinBytes = 4096 };
#define WIN_POOL_MAX_BYTES (4u << 20) // one 32,768 triangle packet is 2 MiB
typedef struct {
  WGPUBuffer buffer;
  WGPUBufferUsage usage;
  uint64_t size, epoch;
  uint32_t held; // packets uploaded ahead of their draw
  WGPUBindGroup mesh_bg;
  WGPUBuffer mesh_ub;
  WGPURenderPipeline mesh_pipe;
} WinPoolSlot;
typedef struct {
  WinPoolSlot slots[WinPoolSlots];
  // Small uniforms repeat from frame to frame. Their buffers are never rewritten
  // while cached, so any number of draws may share one.
  struct {
    WGPUBuffer buffer;
    unsigned char bytes[WinPoolConst];
  } consts[4];
  unsigned next_const;
} WinPool;
static _Thread_local WinPool win_pools[ChildMax + 1];
static _Thread_local uint64_t win_pool_epoch = 1;
static void win_pool_submitted(void) { ++win_pool_epoch; }
static bool win_pool_on(void) {
  static _Thread_local signed char on = -1;
  if (on < 0) on = win_opt("pool");
  return on;
}
static void win_pool_release(void) {
  WinPool *pool = &win_pools[selected];
  for (unsigned i = 0; i < WinPoolSlots; ++i) {
    if (pool->slots[i].mesh_bg) wgpuBindGroupRelease(pool->slots[i].mesh_bg);
    if (pool->slots[i].buffer) wgpuBufferRelease(pool->slots[i].buffer);
  }
  for (unsigned i = 0; i < 4; ++i)
    if (pool->consts[i].buffer) wgpuBufferRelease(pool->consts[i].buffer);
  *pool = (WinPool){0};
}
// The result carries one reference for the caller, like a fresh buffer. NULL sends
// the caller back to the one-off path.
static WGPUBuffer win_pool_uniform(WGPUDevice device, WGPUQueue queue, const void *data) {
  WinPool *pool = &win_pools[selected];
  for (unsigned i = 0; i < 4; ++i)
    if (pool->consts[i].buffer && !memcmp(pool->consts[i].bytes, data, WinPoolConst)) {
      wgpuBufferAddRef(pool->consts[i].buffer);
      return pool->consts[i].buffer;
    }
  WGPUBuffer made = buffer(device, WinPoolConst, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
  if (!made) return NULL;
  wgpuQueueWriteBuffer(queue, made, 0, data, WinPoolConst);
  unsigned at = pool->next_const++ % 4;
  if (pool->consts[at].buffer) wgpuBufferRelease(pool->consts[at].buffer);
  pool->consts[at].buffer = made;
  memcpy(pool->consts[at].bytes, data, WinPoolConst);
  wgpuBufferAddRef(made);
  return made;
}
static WGPUBuffer win_pool_lease(WGPUDevice device, WGPUQueue queue, const void *data,
                                 uint64_t n, WGPUBufferUsage usage) {
  if (!win_pool_on() || !n || n > WIN_POOL_MAX_BYTES) return NULL;
  if ((usage & WGPUBufferUsage_Uniform) && n == WinPoolConst)
    return win_pool_uniform(device, queue, data);
  WinPool *pool = &win_pools[selected];
  WinPoolSlot *best = NULL, *spare = NULL;
  for (unsigned i = 0; i < WinPoolSlots; ++i) {
    WinPoolSlot *s = &pool->slots[i];
    if (!s->buffer) { if (!spare) spare = s; continue; }
    if (s->held || s->epoch == win_pool_epoch) continue;
    if (s->usage == usage && s->size >= n) { if (!best || s->size < best->size) best = s; }
    else if (!spare || spare->buffer) spare = s;
  }
  if (!best) {
    if (!spare) return NULL;
    uint64_t size = WinPoolMinBytes;
    while (size < n) size *= 2;
    WGPUBuffer made = buffer(device, size, usage);
    if (!made) return NULL;
    if (spare->mesh_bg) wgpuBindGroupRelease(spare->mesh_bg);
    if (spare->buffer) wgpuBufferRelease(spare->buffer);
    *spare = (WinPoolSlot){.buffer = made, .usage = usage, .size = size};
    best = spare;
  }
  best->epoch = win_pool_epoch;
  wgpuQueueWriteBuffer(queue, best->buffer, 0, data, n);
  wgpuBufferAddRef(best->buffer);
  return best->buffer;
}
// A packet uploaded while its layer is armed is drawn by a later submit, perhaps
// after others. Hold it until its draw is recorded, then lease it as usual.
static void win_pool_hold(WGPUBuffer b, bool on) {
  WinPool *pool = &win_pools[selected];
  for (unsigned i = 0; b && i < WinPoolSlots; ++i)
    if (pool->slots[i].buffer == b) {
      pool->slots[i].held = on;
      pool->slots[i].epoch = win_pool_epoch;
    }
}
static WGPUBindGroup win_pool_mesh_bg(WGPUDevice device, WGPURenderPipeline pipe,
                                      WGPUBuffer ub, WGPUBuffer vb) {
  if (!win_pool_on() || !pipe || !ub || !vb) return NULL;
  WinPool *pool = &win_pools[selected];
  for (unsigned i = 0; i < WinPoolSlots; ++i) {
    WinPoolSlot *s = &pool->slots[i];
    if (s->buffer != vb) continue;
    if (s->mesh_bg && s->mesh_pipe == pipe && s->mesh_ub == ub) {
      wgpuBindGroupAddRef(s->mesh_bg);
      return s->mesh_bg;
    }
    WGPUBindGroupEntry e[2] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    e[0].binding = 0;
    e[0].buffer = ub;
    e[1].binding = 4;
    e[1].buffer = vb;
    WGPUBindGroupDescriptor bg = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    bg.entries = e;
    bg.entryCount = 2;
    bg.layout = wgpuRenderPipelineGetBindGroupLayout(pipe, 0);
    WGPUBindGroup made = wgpuDeviceCreateBindGroup(device, &bg);
    wgpuBindGroupLayoutRelease(bg.layout);
    if (!made) return NULL;
    if (s->mesh_bg) wgpuBindGroupRelease(s->mesh_bg);
    s->mesh_bg = made;
    s->mesh_pipe = pipe;
    s->mesh_ub = ub;
    wgpuBindGroupAddRef(made);
    return made;
  }
  return NULL;
}
