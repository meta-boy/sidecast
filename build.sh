#!/bin/sh
# builds build/sidecast-grab (C) and build/sidecast (CleverLang 0.5.0), and proves the server's laws
set -eu
cd "$(dirname "$0")"
[ -n "${CLEVER:-}" ] || { ./fetch-compiler.sh; CLEVER=$PWD/.toolchain/bin/clever; }
mkdir -p build
capture/build.sh
"$CLEVER" exe src/sidecast.clvr -o build/sidecast --sandbox
"$CLEVER" prove src/sidecast.clvr -o build/proofs.json
