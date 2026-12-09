#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# -gt 1 || (${1:-} != "" && ${1:-} != --quest) ]]; then
    echo "Usage: $0 [--quest]" >&2
    exit 2
fi
mkdir -p .deps
exec 9>.deps/prepare.lock
flock 9

fetch() {
    local name=$1 url=$2 digest=$3 archive=".deps/$1.download"
    if ! echo "$digest  $archive" | sha256sum --check --status 2>/dev/null; then
        curl --fail --location --retry 3 "$url" -o "$archive.tmp"
        echo "$digest  $archive.tmp" | sha256sum --check
        mv "$archive.tmp" "$archive"
    fi
    mkdir -p ".deps/$name"
    if [[ $name == loader ]]; then
        unzip -oq "$archive" -d ".deps/$name"
    else
        tar -xf "$archive" --strip-components=1 -C ".deps/$name"
    fi
}

fetch reactphysics3d https://codeload.github.com/DanielChappuis/reactphysics3d/tar.gz/refs/tags/v0.10.2 95b4f3ed87cbb6515d751b4df90b5860cf62b7e03306f05340639f81e60bfb32
fetch PsyCross https://codeload.github.com/OpenDriver2/PsyCross/tar.gz/e56e4cde1c2b8a15e0d4e38b26cdd9202e0d17e6 8e88759f848b32dc29ef345150ca5dbe9f4c56de3eef8cff29b3b58d68ff6dd1
patch --batch --fuzz=0 -p1 -d .deps/PsyCross < cmake/psycross.patch

fetch replay_core https://codeload.github.com/libretro/pcsx_rearmed/tar.gz/739260736b4d6ab22921ffd2391762476199c434 6eaf45f227d4f43a93992e557682042ff1292ac2ca888297a55dfa5ca0c18875

if [[ ${1:-} != --quest ]]; then exit 0; fi
fetch ffmpeg https://ffmpeg.org/releases/ffmpeg-7.1.3.tar.xz f0bf043299db9e3caacb435a712fc541fbb07df613c4b893e8b77e67baf3adbe
fetch SDL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-2.30.12 560da2e54dd8af933e35bd08fb1b6cf80d4f6938c67710fecf13b7e9bdd6c47e
fetch openal https://codeload.github.com/kcat/openal-soft/tar.gz/refs/tags/1.23.1 dfddf3a1f61059853c625b7bb03de8433b455f2f79f89548cbcbd5edca3d4a4a
fetch jpeg https://www.ijg.org/files/jpegsrc.v9f.tar.gz 04705c110cb2469caa79fb71fba3d7bf834914706e9641a4589485c1f832565b
fetch loader https://repo.maven.apache.org/maven2/org/khronos/openxr/openxr_loader_for_android/1.1.43/openxr_loader_for_android-1.1.43.aar 7e1b36141f9a4f1fa4a7e061936344fd9fcd36bce6c47eae2ad09812736167b6
mkdir -p .deps/notices
cp .deps/ffmpeg/COPYING.LGPLv2.1 .deps/notices/FFmpeg.txt
cp .deps/replay_core/COPYING .deps/notices/PCSX-ReARMed.txt
cp LICENSE .deps/notices/REDRIVER2.txt
cp .deps/PsyCross/LICENSE .deps/notices/PsyCross.txt
cp .deps/SDL/LICENSE.txt .deps/notices/SDL.txt
cp .deps/openal/COPYING .deps/notices/OpenAL-Soft.txt
cp .deps/jpeg/README .deps/notices/IJG.txt
cp .deps/reactphysics3d/LICENSE .deps/notices/ReactPhysics3D.txt
cp .deps/loader/META-INF/LICENSE .deps/notices/OpenXR.txt
