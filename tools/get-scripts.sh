#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Fetches Visual Pinball's helper scripts (core.vbs and friends), which many tables
# need. They are not part of VXPinball and carry their authors' own terms.
set -e
dir=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git clone --depth 1 --filter=blob:none --sparse https://github.com/vpinball/vpinball "$tmp/vpinball"
git -C "$tmp/vpinball" sparse-checkout set scripts
mkdir -p "$dir/scripts"
cp "$tmp"/vpinball/scripts/*.vbs "$dir/scripts/"
echo "helper scripts copied to $dir/scripts"
