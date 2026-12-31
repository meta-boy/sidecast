#!/bin/sh
# puts the CleverLang compiler into .toolchain/ (60 MB download, checked against a fixed SHA-256)
set -eu
cd "$(dirname "$0")"
V=0.5.0
SUM=19fba207bed45fab9a80e4d573b0955dfcc1f8954158eecbf71b9d82d3e7084c
[ -x .toolchain/bin/clever ] && exit 0
[ "$(uname -m)" = x86_64 ] || { echo "sidecast is built for x86-64 only so far" >&2; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
echo "Downloading the CleverLang $V compiler..."
curl -fL --progress-bar -o "$T/c.tar.gz" "https://github.com/cleverlang/cleverlang/releases/download/v$V/clever-$V-linux-x86_64.tar.gz"
echo "$SUM  $T/c.tar.gz" | sha256sum -c --quiet
mkdir -p .toolchain
tar -xzf "$T/c.tar.gz" -C .toolchain --strip-components=1
