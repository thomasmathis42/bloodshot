// Included by canvas.c. Passes that need no trip through the D3D12 UI.
//
// The UI flush reaches the wgpu side in two ways only: the pixels win_upload
// writes into win.texture, and win.ui, which pixels() lends to the prefilter.
// A pass whose picture is known beforehand can supply both itself. Everything
// after that (geometry, prefilter, composite) is the ordinary pass.
//
// canvas_try_batch asks before the flush; 0 leaves the pass to the UI.
#pragma once
#include "opt.h"

// The stock pass fails when the UI surface is not the size of the canvas.
// Leave that case, and its message, to the stock pass.
static bool win_surface_fits(void) {
  return blood_ui_read_pixels(frame.host, NULL, 0) ==
         ((uint64_t)frame.w << 32 | frame.h);
}
// Start from what every flush starts from, transparent black, then `ink`.
static bool win_paint(WGPUCommandEncoder encoder, void (*ink)(WGPURenderPassEncoder)) {
  WGPURenderPassColorAttachment a = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  a.view = win.texture_view;
  a.loadOp = WGPULoadOp_Clear;
  a.storeOp = WGPUStoreOp_Store;
  a.clearValue = (WGPUColor){0};
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1;
  rp.colorAttachments = &a;
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &rp);
  if (pass) {
    if (ink) ink(pass);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
  }
  return pass || fail("cannot clear the Windows canvas");
}
static bool win_clear(WGPUCommandEncoder encoder) { return win_paint(encoder, NULL); }
#include "direct_ui.h"
// The same test as draw(): this pass will read its ink back through pixels().
static bool win_reads_ink(void) {
  return frame.stamps || frame.count || frame.params.layer[BS_LAYER_BLUR];
}
// An empty batch: the base pass of a layered film, an oversized triangle
// layer, an adjustment. The host clears its target to transparent first
// (prepend_transparent_clear in capture_post.blood), so the flush is all zero.
static bool win_pump_empty(void) {
  if (!win_begin()) return false;
  if (win_reads_ink()) {
    if (!win_ui_reserve()) return false;
    memset(win.ui, 0, (size_t)(4ull * frame.w * frame.h));
  }
  if (win_batch_on() && geometry.count && geometry.jobs[0].kind != 2 &&
      !geometry.jobs[0].source) {
    win.clear_on_draw = true;
    return win_submit(NULL);
  }
  return win_submit(win_clear);
}
static bool win_direct(const void *quads, uint64_t nq, const void *images, uint64_t nm,
                       uint64_t other) {
  if (!frame.armed || frame.aborted || frame.high || other || !win_surface_fits()) return false;
  if (!nq && !nm) {
    if (!win_opt("mesh")) return false;
    finish_pass(win_pump_empty());
    return true;
  }
  if (!win_opt("ui") || win_reads_ink() || !batch_read(quads, nq, images, nm)) return false;
  finish_pass(win_begin() && win_submit(win_lay));
  return true;
}
