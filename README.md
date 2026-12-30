# Bloodshot

This experimental [Bloodshot](https://github.com/anomalyco/bloodshot) fork
speeds up Windows rendering. It reuses GPU buffers, batches draws and skips
empty UI passes.

## Export time

![Wide and tall export times in seconds. Original Bloodshot 404.07 and 397.59. JavaScript 85.14 and 78.36. Optimized Bloodshot 27.37 and 26.92.](docs/benchmark.svg)

These times compare the original engine, a JavaScript renderer and an earlier
build of this fork. The optimized runs used P4. The default P5 preset can
produce different pixels.

## Build

Follow [setup](docs/setup.md). In Git Bash, set `SCENE` to a name from
`./scripts/bloodshot list`.

```sh
./scripts/bloodshot build "$SCENE"
./scripts/bloodshot verify "$SCENE"
./scripts/bloodshot render "$SCENE"
```

Set `BLOODSHOT_WIN_OPT=none` to disable the canvas changes for comparison.

## Parallel export

Optional. Requires Clang, NVENC and a shared FFmpeg SDK with avfilter,
avformat, avcodec, avutil and swscale. Set `FFMPEG_SDK` to its root.

```sh
source target/win/env.sh
export PATH="$(cygpath -u "$FFMPEG_SDK")/bin:$PATH"
bash tools/win-export/build.sh
./target/win-export.exe "./target/$SCENE.exe" 1920 1080 0 60 1 0 target/clip.mp4
```

Pass the scene executable, width, height, first frame, exclusive end,
worker count (1–8), secondary adapter worker count and a new MP4 path.
Match the scene size. Keep the second count at zero unless a second
discrete adapter has a different model. Workers skip verification.
Verify the scene first.

Output is opaque, silent H.264 at 60 fps and 12 Mb/s. Use `check` instead
of a path for raw frame hashes. Use `NVENC_PRESET=p4` for P4.

[Guides](docs/) · [Architecture](ARCHITECTURE.md) · [License](LICENSE) · [Notices](THIRD-PARTY-NOTICES.md)
