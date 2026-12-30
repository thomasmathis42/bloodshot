# Setup

## Install from source

Upstream binaries omit this fork’s changes. Install the dependencies
for your platform. Run the commands below from the repository root.
On Windows, use the [PowerShell steps](#windows-x64-headless) instead.

```sh
./scripts/bloodshot setup
./scripts/bloodshot list
```

On macOS 15+ with Apple Silicon, install Xcode Command Line Tools with C23
`#embed` support. Use `setup --no-oidn` to skip Open Image Denoise.

## What setup installs

Setup verifies and installs Blood 0.0.23 under `.toolchain/` and copies
[pinned packages](../scripts/BLOOD_SHA) into `pkg/`. Keep them read-only.
Use `--no-pkg` to skip the copy. Set `BLOOD_BIN` and `BLOOD_STD_STORE`
together to use a matching local toolchain.

## Linux (headless)

The x86-64 compiler needs x86-64-v3 and glibc 2.27+.

- Install Vulkan, Clang with C23 `#embed`, `glslc`, util-linux and FFmpeg 8+
  with headers and zscale. Use 8.1+ for ProRes alpha metadata.
- Install Wayland/XCB, xkbcommon, Fontconfig, HarfBuzz, FreeType, FriBidi,
  ICU, GLU, Cairo, libpng, libexif and zlib development packages.
- Install Noto Sans, DejaVu Sans and Liberation Sans.
- Set `WGPU_HOME` to the extracted [wgpu-native v29.0.1.1](https://github.com/gfx-rs/wgpu-native/releases/tag/v29.0.1.1)
  directory containing `include/webgpu/webgpu.h` and `lib/`.

Use `--backend vaapi` or `--backend nvenc` for supported hardware encoders.

## Windows x64 (headless)

Experimental. Install Git for Windows, LLVM 19+, Visual Studio C++ Build Tools
(x64) and the Windows SDK. LLVM needs `lld-link`, `llvm-ar`, `llvm-dlltool`
and `compiler-rt`. Set `BLOOD_CC` if setup cannot find Clang.
Custom stamps need `glslc`.

Run in PowerShell.

```powershell
.\scripts\windows-setup.ps1
.\scripts\bloodshot.cmd list
```

For Git Bash, run `source target/win/env.sh`. Keep `BLOOD_CACHE_DIR`
outside the checkout.

| Option | Purpose |
|---|---|
| `-FfmpegLicense gpl` | Default. Includes software H.264 and HEVC. |
| `-FfmpegLicense lgpl` | Use for CLI packaging. Choose NVENC or Media Foundation. |
| `-BloodSource`, `-StdStore`, `-Packages`, `-FfmpegRoot`, `-ZlibRoot` | Use local dependencies. |
| `-NoPkg` | Leave `pkg/` unchanged. |
| `-Force` | Restage dependencies and packages. |

Set `BLOODSHOT_WGPU_BACKEND` to `auto`, `vulkan` or `d3d12`.
Set `BLOODSHOT_WIN_OPT=none` to compare the original canvas path.
Unsupported UI passes still use CPU readback.
Use `review` for frame inspection. See [parallel export](../README.md#parallel-export)
for the optional encoder.

## 3D path tracing on Linux and Windows

`BLOODSHOT_TRACE` selects the tracer independently of the encoder.
The default `auto` tries direct Vulkan, hardware wgpu, then CPU.
Choose `vulkan`, `wgpu` or `cpu` to require a specific path.
Direct tracing requires Vulkan 1.2 with ray queries and acceleration structures.
Set `BLOODSHOT_GPU_INFO=1` to see fallback reasons and cache use.

## Standalone CLI (macOS arm64 and Linux x86_64)

Build with [package-cli.sh](../scripts/package-cli.sh). Use `macos-arm64`
or `linux-x64` as the target.

```sh
bash scripts/package-cli.sh --target linux-x64 --version 0.0.0-local --channel dev --out target/bloodshot
./target/bloodshot --version
```

On Windows, use `--target windows-x64` and a ZIP output path.
