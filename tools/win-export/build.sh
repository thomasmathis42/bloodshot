#!/usr/bin/env bash
# Run in Git Bash with the Windows build environment configured.
set -euo pipefail
cd "$(dirname "$0")/../.."
ff=$(cygpath -m "${FFMPEG_SDK:?Set FFMPEG_SDK to the shared FFmpeg development package}")
cc="${CC:-clang}"
flags=(-std=c23 -O3 -march=x86-64 -fms-runtime-lib=dll
  "-ffile-prefix-map=$(cygpath -m "$PWD")=." "-ffile-prefix-map=$ff=ffmpeg")
mkdir -p target
"$cc" "${flags[@]}" tools/win-export/stream_test.c -o target/stream_test.exe
./target/stream_test.exe
"$cc" "${flags[@]}" -I"$ff/include" tools/win-export/{export,encoder}.c \
  "$ff"/lib/{avfilter,avformat,avcodec,avutil,swscale}.lib -lwinmm -lbcrypt -o target/win-export.exe
