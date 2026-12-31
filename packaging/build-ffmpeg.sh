#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 ]]; then
    echo "Usage: bash packaging/build-ffmpeg.sh OUTPUT_DIRECTORY [FFMPEG_SOURCE_ARCHIVE]" >&2
    exit 2
fi

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
read -r version expected_hash < "$script_dir/ffmpeg-release.txt"
expected_hash="${expected_hash%$'\r'}"
archive="ffmpeg-$version.tar.xz"
source_url="https://ffmpeg.org/releases/$archive"
output_dir="$(mkdir -p -- "$1" && cd -- "$1" && pwd)"
work_dir="$(mktemp -d "${TMPDIR:-/tmp}/session-daw-ffmpeg.XXXXXX")"
trap 'rm -rf -- "$work_dir"' EXIT

if [[ $# -eq 2 ]]; then
    cp -- "$2" "$work_dir/$archive"
else
    curl --fail --silent --show-error --location --proto '=https' --tlsv1.2 --retry 3 \
        --output "$work_dir/$archive" "$source_url"
fi
if command -v sha256sum >/dev/null; then
    checksum="$(sha256sum --binary < "$work_dir/$archive")"
else
    checksum="$(shasum --binary -a 256 < "$work_dir/$archive")"
fi
actual_hash="${checksum%% *}"
if [[ "$actual_hash" != "$expected_hash" ]]; then
    echo "FFmpeg source archive failed SHA-256 verification. Expected $expected_hash, received $actual_hash." >&2
    exit 1
fi
tar -xf "$work_dir/$archive" -C "$work_dir"
cd -- "$work_dir/ffmpeg-$version"

case "$(uname -s)" in
    Darwin)
        if [[ "$(uname -m)" != arm64 ]]; then
            echo "The macOS installer currently targets Apple silicon." >&2
            exit 2
        fi
        platform=(--arch=aarch64 --cc=clang --extra-cflags=-mmacosx-version-min=15.0
                  --extra-ldflags=-mmacosx-version-min=15.0)
        binary=ffmpeg
        default_jobs="$(sysctl -n hw.logicalcpu)"
        ;;
    MINGW64* | MSYS* | UCRT64*)
        if [[ "${MSYSTEM:-}" != UCRT64 ]]; then
            echo "Build the Windows FFmpeg executable in the MSYS2 UCRT64 shell." >&2
            exit 2
        fi
        platform=(--arch=x86_64 --target-os=mingw32 --cc=gcc --extra-ldflags=-static)
        binary=ffmpeg.exe
        default_jobs="$(nproc)"
        ;;
    *)
        echo "Build FFmpeg on macOS arm64 or in the Windows MSYS2 UCRT64 shell." >&2
        exit 2
        ;;
esac

./configure "${platform[@]}" \
    --extra-version=session-daw --disable-autodetect --disable-everything \
    --disable-gpl --disable-version3 --disable-nonfree --disable-debug --disable-doc \
    --disable-network --disable-shared --enable-static --disable-avdevice --disable-postproc \
    --disable-ffplay --disable-ffprobe --enable-ffmpeg \
    --enable-protocol=file,pipe --enable-demuxer=mov \
    --enable-decoder=h264 --enable-parser=h264 --enable-encoder=rawvideo \
    --enable-muxer=framecrc,ffmetadata,rawvideo \
    --enable-filter=format,hflip,null,pad,rotate,scale,select,setsar,transpose,trim,vflip
make -j"${SESSION_DAW_FFMPEG_JOBS:-$default_jobs}" "$binary"

install -m 755 "$binary" "$output_dir/$binary"
cp -- "$work_dir/$archive" COPYING.LGPLv2.1 LICENSE.md "$output_dir/"
{
    echo "Source: $source_url"
    echo "SHA-256: $expected_hash"
    echo "Source modifications: none"
    echo
    "./$binary" -version
} > "$output_dir/FFmpeg-build.txt"
cp -- "$script_dir/build-ffmpeg.sh" "$script_dir/ffmpeg-release.txt" "$output_dir/"
