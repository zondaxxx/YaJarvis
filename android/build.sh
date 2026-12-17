#!/bin/sh
set -eu

DIR="$(cd "$(dirname "$0")" && pwd)"
NDK_CLANG="${NDK_CLANG:-/Users/zondaxxx/Library/Android/sdk/ndk/28.2.13676358/toolchains/llvm/prebuilt/darwin-x86_64/bin/aarch64-linux-android28-clang}"

if [ ! -x "$NDK_CLANG" ]; then
    echo "NDK clang not found at $NDK_CLANG" >&2
    exit 1
fi

"$NDK_CLANG" -O2 -Wall -Wextra -Wl,-z,max-page-size=4096 \
    -o "$DIR/vqe-bridge-arm64" "$DIR/vqe_bridge.c"

echo "Built $DIR/vqe-bridge-arm64"
