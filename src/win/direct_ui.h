// Included by direct.h. Plain UI batches that wgpu can write itself, byte for
// byte as the D3D12 UI would.
//
// The UI often runs on another vendor's GPU, whose rounding this one need not
// share, so nothing here asks wgpu to round. Every pixel is a byte known in
// advance. Quads: one colour, at least 5/8 of a code from any other byte.
// D3D12 maps a float to an integer within 0.6 of it
// (D3D12_FLOAT32_TO_INTEGER_TOLERANCE_IN_ULP), so only one byte is possible.
// Images: the first use draws the upload through the UI once, into clear, and
// keeps those bytes. Later uses copy them. That holds for whole pixels at
// natural size and full strength; all else keeps the stock path, as do inks
// that would blend with each other. No picture of a frame is ever kept.
//
// shaders.hlsl is the reference for what a plain quad or image is.
#pragma once

enum { HeldMax = 256, TileMax = 32, InkMax = 256 };
#define TILE_BYTES_MAX (128ull << 20)

// What each host has uploaded. Shells may open and close on other threads;
// a serial is never reused, so a tile can tell when its upload is gone.
typedef struct {
  uint64_t host, serial;
  uint32_t slot, w, h;
} Held;
static SRWLOCK held_lock = SRWLOCK_INIT;
static Held held[HeldMax];
static uint64_t held_serial;

// Call after every upload into `slot` of a 1x or 2x headless window.
void bloodshot_canvas_ui_image(uint64_t host, uint32_t slot, uint32_t w, uint32_t h) {
  AcquireSRWLockExclusive(&held_lock);
  Held *at = NULL;
  for (unsigned i = 0; i < HeldMax; ++i) {
    if (held[i].serial && held[i].host == host && held[i].slot == slot) {
      at = &held[i];
      break;
    }
    if (!at && !held[i].serial) at = &held[i];
  }
  if (at) *at = (Held){host, ++held_serial, slot, w, h};
  ReleaseSRWLockExclusive(&held_lock);
}
static bool held_find(uint64_t host, uint32_t slot, Held *out) {
  bool found = false;
  AcquireSRWLockShared(&held_lock);
  for (unsigned i = 0; i < HeldMax && !found; ++i) {
    found = held[i].serial && held[i].host == host && held[i].slot == slot;
    if (found) *out = held[i];
  }
  ReleaseSRWLockShared(&held_lock);
  return found;
}
static bool held_live(uint64_t serial) {
  bool found = false;
  AcquireSRWLockShared(&held_lock);
  for (unsigned i = 0; i < HeldMax && !found; ++i) found = held[i].serial == serial;
  ReleaseSRWLockShared(&held_lock);
  return found;
}

// An upload as the UI draws it. No texture: this one must stay with the UI.
typedef struct {
  uint64_t serial, bytes;
  WGPUTexture texture;
} Tile;
static _Thread_local Tile tiles[TileMax];
static void tiles_sweep(void) {
  for (unsigned i = 0; i < TileMax; ++i) {
    if (!tiles[i].serial || held_live(tiles[i].serial)) continue;
    if (tiles[i].texture) wgpuTextureRelease(tiles[i].texture);
    tiles[i] = (Tile){0};
  }
}
// Call before a window closes: its handle and its uploads end here.
void bloodshot_canvas_ui_release(uint64_t host) {
  AcquireSRWLockExclusive(&held_lock);
  for (unsigned i = 0; i < HeldMax; ++i)
    if (held[i].host == host) held[i] = (Held){0};
  ReleaseSRWLockExclusive(&held_lock);
  tiles_sweep();
}
static const uint16_t half_ones[4] = {0x3c00, 0x3c00, 0x3c00, 0x3c00};
// Draw one upload at whole pixels over clear with the UI and take its bytes.
static bool tile_draw(const Held *h, uint32_t x, uint32_t y, uint8_t *out) {
  const uint64_t n = 4ull * frame.w * frame.h;
  const float full[4] = {0, 0, (float)frame.w, (float)frame.h};
  const float at[4] = {(float)x, (float)y, (float)h->w, (float)h->h}, uv[4] = {0, 0, 1, 1};
  QuadInst clear = {.kind = 1};
  memcpy(&clear.rect, full, sizeof full);
  ImageInst image = {.image = h->slot};
  memcpy(&image.rect, at, sizeof at);
  memcpy(&image.uv, uv, sizeof uv);
  memcpy(&image.tint, half_ones, sizeof half_ones);
  if (!blood_ui_present_frame(frame.host, &clear, 1, NULL, 0, NULL, 0, NULL, 0, NULL, 0,
                              NULL, 0, &image, 1, NULL, 0, UI_PRESENT_OFFSCREEN, 0) ||
      blood_ui_read_pixels(frame.host, win.ui, n) != n)
    return false;
  for (uint32_t row = 0; row < h->h; ++row)
    memcpy(out + 4ull * row * h->w, win.ui + 4ull * ((uint64_t)(y + row) * frame.w + x), 4ull * h->w);
  return true;
}
static WGPUTexture tile_make(const Held *h) {
  const uint64_t n = 4ull * h->w * h->h;
  const uint32_t x = frame.w - h->w, y = frame.h - h->h;
  uint8_t *px = malloc((size_t)(2 * n));
  WGPUTexture texture = NULL;
  // Two far corners must agree, or this GPU's sampling depends on the place.
  if (px && win_ui_reserve() && tile_draw(h, 0, 0, px) &&
      (!(x | y) || (tile_draw(h, x, y, px + n) && !memcmp(px, px + n, (size_t)n)))) {
    WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
    desc.size = (WGPUExtent3D){h->w, h->h, 1};
    desc.format = WGPUTextureFormat_BGRA8UnormSrgb;
    desc.usage = WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc;
    texture = wgpuDeviceCreateTexture(win.device, &desc);
    if (texture) {
      WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
      dst.texture = texture;
      WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
      layout.bytesPerRow = 4 * h->w;
      layout.rowsPerImage = h->h;
      wgpuQueueWriteTexture(win.queue, &dst, px, (size_t)n, &layout, &desc.size);
    }
  }
  free(px);
  return texture;
}
static WGPUTexture tile_for(const Held *h) {
  Tile *room = NULL;
  uint64_t bytes = 4ull * h->w * h->h;
  for (unsigned i = 0; i < TileMax; ++i)
    if (tiles[i].serial == h->serial) return tiles[i].texture;
  tiles_sweep();
  for (unsigned i = 0; i < TileMax; ++i) {
    if (!tiles[i].serial && !room) room = &tiles[i];
    bytes += tiles[i].bytes;
  }
  // Full: never evict a live tile, or a busy scene would redraw them for ever.
  if (!room || bytes > TILE_BYTES_MAX || !h->w || !h->h || h->w > frame.w || h->h > frame.h)
    return NULL;
  WGPUTexture texture = tile_make(h);
  *room = (Tile){h->serial, texture ? 4ull * h->w * h->h : 0, texture};
  return texture;
}

typedef struct {
  int32_t x0, y0, x1, y1; // pixels; x1 and y1 are the first ones outside
} PixelBox;
typedef struct {
  float ndc[4], light[4];
} Ink; // `Ink` in ink_shader
typedef struct {
  PixelBox at;
  uint32_t x, y;
  WGPUTexture texture;
} Stamp;
static _Thread_local struct {
  Ink inks[InkMax];
  Stamp stamps[InkMax];
  PixelBox taken[InkMax];
  uint32_t ink_count, stamp_count, count;
  WGPURenderPipeline pipeline;
  WGPUBuffer buffer;
  WGPUBindGroup group;
} batch;

// Pixels whose centre is within [at, at+size]. False when an edge is so near a
// centre that interpolation error could decide it.
static bool box_span(float at, float size, uint32_t limit, int32_t *from, int32_t *to) {
  const double lo = at, hi = lo + size;
  if (!(size >= 0) || !(fabs(lo) <= 16384) || !(fabs(hi) <= 16384)) return false;
  if (fabs(lo - floor(lo) - .5) < 1. / 64 || fabs(hi - floor(hi) - .5) < 1. / 64) return false;
  const double a = fmax(ceil(lo - .5), 0), b = fmin(floor(hi - .5) + 1, limit);
  *from = (int32_t)fmin(a, limit);
  *to = (int32_t)fmax(b, *from);
  return true;
}
static bool box_of(const float r[4], PixelBox *b) {
  return box_span(r[0], r[2], frame.w, &b->x0, &b->x1) &&
         box_span(r[1], r[3], frame.h, &b->y0, &b->y1);
}
// clipped() in shaders.hlsl: all zero is no clip, no area hides the ink.
static bool box_clip(const float c[4], PixelBox *b) {
  if (c[0] == 0 && c[1] == 0 && c[2] == 0 && c[3] == 0) return true;
  if (!(c[2] > 0) || !(c[3] > 0)) {
    b->x1 = b->x0;
    return true;
  }
  PixelBox k;
  if (!box_of(c, &k)) return false;
  b->x0 = b->x0 > k.x0 ? b->x0 : k.x0;
  b->y0 = b->y0 > k.y0 ? b->y0 : k.y0;
  b->x1 = b->x1 < k.x1 ? b->x1 : k.x1;
  b->y1 = b->y1 < k.y1 ? b->y1 : k.y1;
  return true;
}
static bool box_empty(PixelBox b) { return b.x1 <= b.x0 || b.y1 <= b.y0; }
// Reserve `b`. Without `covers` it must not meet earlier ink: that would blend.
static bool box_take(PixelBox b, bool covers) {
  if (batch.count == InkMax) return false;
  for (uint32_t i = 0; !covers && i < batch.count; ++i) {
    const PixelBox o = batch.taken[i];
    if (b.x0 < o.x1 && o.x0 < b.x1 && b.y0 < o.y1 && o.y0 < b.y1) return false;
  }
  batch.taken[batch.count++] = b;
  return true;
}
// The one byte `v` can be stored as, handed back as the light it stands for:
// wgpu then stores a value that already is a byte.
static bool ink_byte(float v, bool srgb, float *out) {
  if (!(v >= 0 && v <= 1)) return false;
  double x = v;
  if (srgb) x = x <= .0031308 ? 12.92 * x : 1.055 * pow(x, 1 / 2.4) - .055;
  x *= 255;
  const double n = floor(x + .5);
  if (fabs(x - n) > .375) return false;
  x = n / 255;
  *out = (float)(!srgb ? x : x <= .04045 ? x / 12.92 : pow((x + .055) / 1.055, 2.4));
  return true;
}
static void ink_unpack(const void *half4, float out[4]) {
  uint16_t bits[4];
  memcpy(bits, half4, sizeof bits);
  for (int i = 0; i < 4; ++i) out[i] = bs_float_from_half(bits[i]);
}
static bool ink_quad(const QuadInst *q) {
  float rect[4], clip[4], radii[4], border[4], fill[4], edge[4], shadow[4];
  memcpy(rect, &q->rect, sizeof rect);
  memcpy(clip, &q->clip, sizeof clip);
  ink_unpack(&q->radii, radii);
  ink_unpack(&q->border, border);
  ink_unpack(&q->fill, fill);
  ink_unpack(&q->second_ink, edge);
  ink_unpack(&q->shadow, shadow);
  if (q->kind || q->flags) return false;
  for (int i = 0; i < 4; ++i)
    if (radii[i] != 0) return false;
  if (!(border[0] <= .01f || edge[3] <= .001f) || !(shadow[0] <= .01f || shadow[3] <= .001f))
    return false;
  PixelBox at;
  Ink ink;
  if (!box_of(rect, &at) || !box_clip(clip, &at)) return false;
  for (int i = 0; i < 4; ++i)
    if (!ink_byte(fill[i], i < 3, &ink.light[i])) return false;
  // The shader discards ink this faint.
  if (box_empty(at) || fill[3] <= .0005f) return true;
  if (!box_take(at, fill[3] == 1)) return false;
  ink.ndc[0] = 2.f * at.x0 / frame.w - 1;
  ink.ndc[1] = 1 - 2.f * at.y0 / frame.h;
  ink.ndc[2] = 2.f * at.x1 / frame.w - 1;
  ink.ndc[3] = 1 - 2.f * at.y1 / frame.h;
  batch.inks[batch.ink_count++] = ink;
  return true;
}
static bool ink_image(const ImageInst *m) {
  float rect[4], clip[4], uv[4];
  memcpy(rect, &m->rect, sizeof rect);
  memcpy(clip, &m->clip, sizeof clip);
  memcpy(uv, &m->uv, sizeof uv);
  Held h;
  if (m->flags || (m->image & UI_IMAGE_EXTERNAL) || uv[0] != 0 || uv[1] != 0 || uv[2] != 1 ||
      uv[3] != 1 || memcmp(&m->tint, half_ones, sizeof half_ones) ||
      !held_find(frame.host, m->image, &h))
    return false;
  if (rect[0] != floorf(rect[0]) || rect[1] != floorf(rect[1]) || rect[2] != (float)h.w ||
      rect[3] != (float)h.h)
    return false;
  PixelBox at;
  if (!box_of(rect, &at) || !box_clip(clip, &at)) return false;
  if (box_empty(at)) return true;
  if (!box_take(at, false)) return false;
  WGPUTexture texture = tile_for(&h);
  if (!texture) return false;
  batch.stamps[batch.stamp_count++] = (Stamp){
      at, (uint32_t)(at.x0 - (int32_t)rect[0]), (uint32_t)(at.y0 - (int32_t)rect[1]), texture};
  return true;
}
static const char ink_shader[] =
    "struct Ink { at:vec4f, light:vec4f }\n"
    "@group(0) @binding(0) var<uniform> inks:array<Ink,256>;\n"
    "struct Spot { @builtin(position) at:vec4f, @location(0) @interpolate(flat) light:vec4f }\n"
    "@vertex fn place(@builtin(vertex_index) v:u32,@builtin(instance_index) i:u32)->Spot {\n"
    "  let k=inks[i];\n"
    "  return Spot(vec4f(select(k.at.x,k.at.z,(v&1u)!=0u),select(k.at.y,k.at.w,(v&2u)!=0u),0,1),k.light);\n"
    "}\n"
    "@fragment fn lay(s:Spot)->@location(0) vec4f { return s.light; }\n";
static bool ink_prepare(void) {
  if (batch.group) return true;
  WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
  src.code = strview(ink_shader);
  WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  md.nextInChain = &src.chain;
  WGPUShaderModule module = wgpuDeviceCreateShaderModule(win.device, &md);
  if (!module) return false;
  WGPUColorTargetState output = WGPU_COLOR_TARGET_STATE_INIT;
  output.format = WGPUTextureFormat_BGRA8UnormSrgb;
  WGPUFragmentState fs = WGPU_FRAGMENT_STATE_INIT;
  fs.module = module;
  fs.entryPoint = strview("lay");
  fs.targetCount = 1;
  fs.targets = &output;
  WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  pd.vertex.module = module;
  pd.vertex.entryPoint = strview("place");
  pd.fragment = &fs;
  pd.primitive.topology = WGPUPrimitiveTopology_TriangleStrip;
  if (!batch.pipeline) batch.pipeline = wgpuDeviceCreateRenderPipeline(win.device, &pd);
  wgpuShaderModuleRelease(module);
  if (!batch.buffer)
    batch.buffer = buffer(win.device, sizeof batch.inks, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
  if (!batch.pipeline || !batch.buffer) return false;
  WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
  e.buffer = batch.buffer;
  WGPUBindGroupDescriptor bg = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  bg.layout = wgpuRenderPipelineGetBindGroupLayout(batch.pipeline, 0);
  bg.entries = &e;
  bg.entryCount = 1;
  batch.group = wgpuDeviceCreateBindGroup(win.device, &bg);
  wgpuBindGroupLayoutRelease(bg.layout);
  return batch.group != NULL;
}
static void ink_draw(WGPURenderPassEncoder pass) {
  wgpuRenderPassEncoderSetPipeline(pass, batch.pipeline);
  wgpuRenderPassEncoderSetBindGroup(pass, 0, batch.group, 0, NULL);
  wgpuRenderPassEncoderDraw(pass, 4, batch.ink_count, 0, 0);
}
static bool win_lay(WGPUCommandEncoder encoder) {
  if (batch.ink_count) {
    if (win_batch_on()) {
      if (!win_stage_copy(encoder, batch.buffer, batch.inks,
                          batch.ink_count * sizeof(Ink))) {
        if (!frame.error[0])
          bs_err_set(frame.error, sizeof frame.error,
                     "cannot stage Windows UI ink batch");
        return false;
      }
    } else {
      wgpuQueueWriteBuffer(win.queue, batch.buffer, 0, batch.inks,
                           batch.ink_count * sizeof(Ink));
    }
  }
  if (!win_paint(encoder, batch.ink_count ? ink_draw : NULL)) {
    if (!frame.error[0])
      bs_err_set(frame.error, sizeof frame.error,
                 "cannot paint Windows UI batch");
    return false;
  }
  for (uint32_t i = 0; i < batch.stamp_count; ++i) {
    const Stamp *s = &batch.stamps[i];
    WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT,
                             dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    src.texture = s->texture;
    src.origin = (WGPUOrigin3D){s->x, s->y, 0};
    dst.texture = win.texture;
    dst.origin = (WGPUOrigin3D){(uint32_t)s->at.x0, (uint32_t)s->at.y0, 0};
    const WGPUExtent3D size = {(uint32_t)(s->at.x1 - s->at.x0), (uint32_t)(s->at.y1 - s->at.y0), 1};
    wgpuCommandEncoderCopyTextureToTexture(encoder, &src, &dst, &size);
  }
  return true;
}
// Read the whole batch before touching the pass: any doubt leaves it to the UI.
static bool batch_read(const QuadInst *quads, uint64_t nq, const ImageInst *images, uint64_t nm) {
  if (frame.scale != 1 || nq > InkMax || nm > InkMax || (nq && !quads) || (nm && !images)) return false;
  batch.ink_count = batch.stamp_count = batch.count = 0;
  for (uint64_t i = 0; i < nq; ++i) {
    QuadInst q;
    memcpy(&q, quads + i, sizeof q);
    if (!ink_quad(&q)) return false;
  }
  for (uint64_t i = 0; i < nm; ++i) {
    ImageInst m;
    memcpy(&m, images + i, sizeof m);
    if (!ink_image(&m)) return false;
  }
  return !batch.ink_count || ink_prepare();
}
