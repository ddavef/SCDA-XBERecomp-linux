#!/usr/bin/env bash
# The Linux release, as release.bat makes the Windows one. It is built in Valve's Steam Runtime 4 SDK, so it runs in
# Steam Linux Runtime 4.0 and on any distribution with glibc 2.38 or newer. A release carries no game code:
# the first start builds it with LLVM's clang and ld.lld from the compiler folder, as the Windows release does with
# clang.exe and lld-link.exe, and the Vulkan renderer compiles its shaders with Microsoft's libdxcompiler.so beside the
# executables (CMake fetches it, as it fetches dxcompiler.dll for Windows). Needs Podman and the game's extracted files
# in assets, as build.bat does.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

SDK=registry.gitlab.steamos.cloud/steamrt/steamrt4/sdk:latest
LLVM_VERSION=23.1.7
LLVM_FILE=LLVM-$LLVM_VERSION-Linux-X64.tar.xz
LLVM_URL=https://github.com/llvm/llvm-project/releases/download/llvmorg-$LLVM_VERSION/$LLVM_FILE
LLVM_SHA256=18d3b71c62d87d2593e10fb8043b2c7484f3467fd2628c0055ff4629bfe48d78
BUILD=out/build/linux-steamrt4
DOWNLOADS=out/downloads
ARCHIVE=SCDA-XBERecomp-linux.tar.xz

if [ "${SCDA_IN_SDK:-}" != 1 ]; then
    command -v podman > /dev/null || { echo "release.sh needs Podman: it builds in the Steam Runtime 4 SDK"; exit 1; }
    # as this user, so what it writes is the user's
    exec podman run --rm --userns=keep-id -e SCDA_IN_SDK=1 -v "$PWD:/src" -w /src "$SDK" bash release.sh "$@"
fi

# a download kept in out/downloads, checked against its pinned hash
fetch() {
    local url=$1 sha=$2 file=$DOWNLOADS/$(basename "$1")
    mkdir -p "$DOWNLOADS"
    if ! echo "$sha  $file" | sha256sum -c --status 2> /dev/null; then
        echo "Downloading $(basename "$file")"
        curl -fL --retry 3 -o "$file.part" "$url"
        mv "$file.part" "$file"
        echo "$sha  $file" | sha256sum -c --quiet
    fi
}

fetch "$LLVM_URL" "$LLVM_SHA256"

# the executables, the recompiler and the compiler folder's files; the game code is the player's to build
cmake --preset linux-steamrt4
cmake --build --preset linux-steamrt4 --target SCDA SCDA_Versus xbe_recomp compiler_files

STAGE=$BUILD/release/SCDA-XBERecomp
rm -rf "$BUILD/release"
mkdir -p "$STAGE/assets" "$STAGE/compiler"
cp "$BUILD/SCDA" "$BUILD/SCDA_Versus" "$BUILD/libdxcompiler.so" README.md LICENSE THIRD_PARTY.txt "$STAGE/"
# FSR's HLSL, compiled on the player's GPU the first time it upscales
cp -r "$BUILD/FSR" "$STAGE/"
cp -r "$BUILD/compiler/config" "$BUILD/compiler/include" "$BUILD/compiler/xbe_recomp" "$BUILD/compiler/"*.overrides \
    tools/LLVM-LICENSE.txt "$STAGE/compiler/"

# LLVM's clang and lld alone, each a binary of its own (clang and clang++ are links to clang-NN, ld.lld to lld)
LLVM_DIR=${LLVM_FILE%.tar.xz}
LLVM_MAJOR=${LLVM_VERSION%%.*}
if [ ! -x "$DOWNLOADS/$LLVM_DIR/bin/lld" ]; then
    echo "Unpacking clang and lld from $LLVM_FILE"
    tar -xJf "$DOWNLOADS/$LLVM_FILE" -C "$DOWNLOADS" "$LLVM_DIR/bin/clang-$LLVM_MAJOR" "$LLVM_DIR/bin/lld"
fi
cp "$DOWNLOADS/$LLVM_DIR/bin/clang-$LLVM_MAJOR" "$STAGE/compiler/clang"
cp "$DOWNLOADS/$LLVM_DIR/bin/lld" "$STAGE/compiler/ld.lld"
# LLVM's release builds keep their symbol tables: a third of lld, a tenth of clang
strip "$STAGE/compiler/clang" "$STAGE/compiler/ld.lld"

# all of it found in the runtime: a library no executable here can load fails the release
missing=$(for f in "$STAGE/SCDA" "$STAGE/SCDA_Versus" "$STAGE/libdxcompiler.so" "$STAGE/compiler/xbe_recomp" \
    "$STAGE/compiler/clang" "$STAGE/compiler/ld.lld"; do
    ldd "$f" | { grep "not found" || true; } | sed "s|^|$(basename "$f"): |"
done)
if [ -n "$missing" ]; then
    echo "release.sh: libraries the runtime lacks:"
    echo "$missing"
    exit 1
fi

rm -f "$ARCHIVE"
tar -C "$BUILD/release" -cJf "$ARCHIVE" SCDA-XBERecomp
echo "$ARCHIVE: $(du -h "$ARCHIVE" | cut -f1)"
