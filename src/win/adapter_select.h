// Included by gpu.h after the platform adapter and instance helpers.
#pragma once

typedef struct {
  WGPUAdapterType type;
  uint32_t vendor_id;
  uint32_t device_id;
  WGPUBackendType backend;
} WinAdapterId;

static size_t win_select_secondary_index(const WinAdapterId *list, size_t count,
                                         WinAdapterId primary) {
  // Model IDs cannot disambiguate identical GPUs across independent processes.
  for (size_t i = 0; i < count; ++i) {
    if (list[i].type != WGPUAdapterType_DiscreteGPU ||
        list[i].backend != primary.backend || !list[i].vendor_id || !list[i].device_id ||
        !primary.vendor_id || !primary.device_id) continue;
    if (list[i].vendor_id != primary.vendor_id || list[i].device_id != primary.device_id)
      return i;
  }
  return SIZE_MAX;
}

static bool win_secondary_fallback_allowed(void) {
  const char *v = getenv("BLOODSHOT_SECONDARY_FALLBACK");
  return v && strcmp(v, "1") == 0;
}

static bool win_probe_backend(WinCandidate *out, WGPUInstanceBackend mask,
                              WGPUBackendType backend, WGPUDx12Compiler compiler,
                              const char *dxc_path, char *err, size_t err_cap) {
  *out = (WinCandidate){0};
  WGPUInstance instance = win_create_instance(mask, compiler, dxc_path);
  if (!instance) {
    bs_err_set(err, err_cap, "cannot create a wgpu-native instance");
    return false;
  }
  WGPUAdapter adapter = win_request_adapter(instance, backend, err, err_cap);
  if (adapter && getenv("BLOODSHOT_SECONDARY")) {
    WGPUAdapterInfo primary = WGPU_ADAPTER_INFO_INIT;
    if (wgpuAdapterGetInfo(adapter, &primary) != WGPUStatus_Success) {
      bs_err_set(err, err_cap, "cannot inspect primary wgpu adapter");
      wgpuAdapterRelease(adapter); wgpuInstanceRelease(instance);
      return false;
    }
    WinAdapterId primary_id = {
        .type = primary.adapterType,
        .vendor_id = primary.vendorID,
        .device_id = primary.deviceID,
        .backend = primary.backendType,
    };
    size_t count = wgpuInstanceEnumerateAdapters(instance, NULL, NULL);
    WGPUAdapter *list = count ? calloc(count, sizeof *list) : NULL;
    WinAdapterId *ids = count ? calloc(count, sizeof *ids) : NULL;
    size_t chosen = SIZE_MAX;
    if (list && ids && count) {
      count = wgpuInstanceEnumerateAdapters(instance, NULL, list);
      for (size_t i = 0; i < count; ++i) {
        WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
        if (wgpuAdapterGetInfo(list[i], &info) == WGPUStatus_Success) {
          ids[i] = (WinAdapterId){
              .type = info.adapterType,
              .vendor_id = info.vendorID,
              .device_id = info.deviceID,
              .backend = info.backendType,
          };
          wgpuAdapterInfoFreeMembers(info);
        }
      }
      chosen = win_select_secondary_index(ids, count, primary_id);
      if (chosen < count && list[chosen]) {
        wgpuAdapterRelease(adapter);
        adapter = list[chosen];
      }
      for (size_t i = 0; i < count; ++i) {
        if (list[i] && i != chosen) wgpuAdapterRelease(list[i]);
      }
    }
    if (chosen != SIZE_MAX)
      fprintf(stderr, "confirmed secondary adapter with distinct hardware IDs\n");
    else if (win_secondary_fallback_allowed())
      fprintf(stderr, "secondary adapter unconfirmed, using single-GPU fallback\n");
    free(ids);
    free(list);
    wgpuAdapterInfoFreeMembers(primary);
    if (chosen == SIZE_MAX && !win_secondary_fallback_allowed()) {
      bs_err_set(err, err_cap,
                 "no distinct secondary discrete GPU adapter "
                 "(set BLOODSHOT_SECONDARY_FALLBACK=1 to allow primary fallback)");
      wgpuAdapterRelease(adapter);
      wgpuInstanceRelease(instance);
      return false;
    }
  }
  if (!adapter) { wgpuInstanceRelease(instance); return false; }
  out->instance = instance;
  out->adapter = adapter;
  out->backend = backend;
  out->dxc = compiler == WGPUDx12Compiler_Dxc && dxc_path && dxc_path[0];
  win_describe_adapter(out, backend);
  return true;
}

static bool win_probe_d3d12(WinCandidate *out, char *err, size_t err_cap) {
  char dxc_path[BS_MEDIA_PATH_MAX];
  if (win_find_dxc(dxc_path, sizeof dxc_path) &&
      win_probe_backend(out, WGPUInstanceBackend_DX12, WGPUBackendType_D3D12,
                        WGPUDx12Compiler_Dxc, dxc_path, err, err_cap))
    return true;
  return win_probe_backend(out, WGPUInstanceBackend_DX12, WGPUBackendType_D3D12,
                           WGPUDx12Compiler_Fxc, NULL, err, err_cap);
}
