#!/usr/bin/env bash
# Build the pinned ps5-payload-sdk into a local directory.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Usage: scripts/fetch-sdk.sh [DESTDIR]     (default: ./.sdk)
#
# Why a commit and not a release: the newest release at the time of writing,
# v0.50 (2026-11-19), has no kernel offsets for firmware 14.40. crt/kernel.c
# returns -ENOSYS there, so a payload linked with it stops before main().
# "Added 14.40 Support" is commit d981b98 (2026-12-23), first in no release.
# The pin below is later and also has the kernel_proc_copyin/copyout fixes.
#
# Needs git, make and LLVM 15 to 23 with lld. Set LLVM_CONFIG if llvm-config is
# not on PATH, e.g. LLVM_CONFIG=/opt/homebrew/opt/llvm@18/bin/llvm-config
set -euo pipefail

SDK_REPO="https://github.com/ps5-payload-dev/sdk.git"
SDK_COMMIT="ca939c8d983adfce23df9d58d803695452424e3b"

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
dest="${1:-$root/.sdk}"
mkdir -p "$dest"
dest="$(cd "$dest" && pwd)"

if [ "$(cat "$dest/cec2pad-sdk-commit" 2>/dev/null || true)" = "$SDK_COMMIT" ]; then
    echo "SDK $SDK_COMMIT is already in $dest"
    exit 0
fi

work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
git init -q "$work"
git -C "$work" fetch -q --depth 1 "$SDK_REPO" "$SDK_COMMIT"
git -C "$work" checkout -q FETCH_HEAD
test "$(git -C "$work" rev-parse HEAD)" = "$SDK_COMMIT"

make -C "$work" DESTDIR="$dest" install
echo "$SDK_COMMIT" > "$dest/cec2pad-sdk-commit"
echo "SDK ready: export PS5_PAYLOAD_SDK=$dest"
