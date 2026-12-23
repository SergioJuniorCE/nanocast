#!/bin/sh
# Installs the pinned Blood release for Linux x86-64 into the folder given, for CI.
set -eu
version=0.0.19
sha256=1ed9c1a22f26a5de04901a0cd2ac4e5dc86fc74dc1151231d30cc01f88a1b9c8
mkdir -p "$1"
archive=$(mktemp)
curl -fsSL --retry 3 -o "$archive" \
    "https://github.com/anomalyco/blood/releases/download/v$version/blood-$version-linux-x86_64.tar.gz"
echo "$sha256  $archive" | sha256sum -c -
tar -xzf "$archive" -C "$1"
rm "$archive"
"$1/blood" --version
