#pragma once
static bool win_batch_on(void) {
  static _Thread_local signed char on = -1;
  if (on < 0) on = getenv("BLOODSHOT_STREAM") && win_opt("batch");
  return on;
}
static bool win_flush(void) {
  if (!win.batch_enc) return frame.error[0] == 0;
  WGPUCommandEncoder enc = win.batch_enc;
  win.batch_enc = NULL;
  WGPUCommandBuffer commands = wgpuCommandEncoderFinish(enc, NULL);
  wgpuCommandEncoderRelease(enc);
  if (commands) {
    wgpuQueueSubmit(win.queue, 1, &commands);
    win_pool_submitted();
    win.stage_off = 0;
    wgpuCommandBufferRelease(commands);
    wgpuDevicePoll(win.device, false, NULL);
    if (win.instance) wgpuInstanceProcessEvents(win.instance);
  } else if (!frame.error[0]) {
    bs_err_set(frame.error, sizeof frame.error,
               "cannot finish the Windows canvas commands");
  }
  return frame.error[0] == 0;
}
static WGPUCommandEncoder win_encoder(void) {
  if (!win.batch_enc) {
    win.batch_enc = wgpuDeviceCreateCommandEncoder(win.device, NULL);
    if (!win.batch_enc)
      bs_err_set(frame.error, sizeof frame.error,
                 "cannot create the Windows canvas encoder");
  }
  return win.batch_enc;
}
static bool win_stage_copy(WGPUCommandEncoder enc, WGPUBuffer dst,
                           const void *data, uint64_t size) {
  if (!size) return true;
  uint64_t aligned = (size + 3u) & ~3ull;
  if (!win.stage) {
    enum { WinStageBytes = 256u << 10 };
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = WinStageBytes;
    bd.usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
    win.stage = wgpuDeviceCreateBuffer(win.device, &bd);
    win.stage_cap = win.stage ? WinStageBytes : 0;
    win.stage_off = 0;
  }
  if (win.stage && win.stage_off + aligned <= win.stage_cap) {
    wgpuQueueWriteBuffer(win.queue, win.stage, win.stage_off, data, (size_t)size);
    wgpuCommandEncoderCopyBufferToBuffer(enc, win.stage, win.stage_off, dst, 0, aligned);
    win.stage_off += aligned;
    return true;
  }
  WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
  bd.size = aligned;
  bd.usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
  WGPUBuffer tmp = wgpuDeviceCreateBuffer(win.device, &bd);
  if (!tmp) {
    if (!frame.error[0])
      bs_err_set(frame.error, sizeof frame.error,
                 "cannot allocate a Windows staging buffer");
    return false;
  }
  wgpuQueueWriteBuffer(win.queue, tmp, 0, data, (size_t)size);
  wgpuCommandEncoderCopyBufferToBuffer(enc, tmp, 0, dst, 0, aligned);
  wgpuBufferRelease(tmp);
  return true;
}
