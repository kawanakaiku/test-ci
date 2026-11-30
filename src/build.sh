#!/bin/sh
# swbench.exe を x64 と ARM64 向けに組む (llvm-mingw)。出力は作業の木の build/dev/swraster-bin/<arch>/。
# Vulkan のヘッダーは PC の /usr/include/vulkan を写して使う (版は VK_HEADER_VERSION)。
set -e
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../../../.." && pwd)
out=${OUT:-$top/build/dev/swraster-bin}
inc=$out/include
mkdir -p "$inc"
[ -d "$inc/vulkan" ] || cp -r /usr/include/vulkan /usr/include/vk_video "$inc/"
for arch in x86_64 aarch64; do
    d=$out/$([ $arch = x86_64 ] && echo x64 || echo arm64)
    mkdir -p "$d"
    $arch-w64-mingw32-clang -std=c11 -O2 -Wall -Wno-missing-braces -Wno-unused-function -I"$inc" -I"$here" \
        "$here"/main.c "$here"/vk.c "$here"/d3d11.c "$here"/d3d12.c "$here"/d3d9.c "$here"/gl.c \
        -o "$d/swbench.exe" -ld3d11 -ld3d12 -ldxgi -luuid -lversion -lwinmm -lgdi32 -luser32 -static
    echo "$d/swbench.exe $(sha256sum "$d/swbench.exe" | cut -c1-16)"
done
