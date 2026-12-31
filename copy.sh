#!/bin/sh
# copy.sh DIRECTORY: the files sidecast needs at run time (for install.sh and the Arch package)
set -eu
cd "$(dirname "$0")"
install -Dm755 sidecast "$1/sidecast"
install -Dm755 build/sidecast "$1/build/sidecast"
install -Dm755 build/sidecast-grab "$1/build/sidecast-grab"
[ ! -x build/sidecast-screen ] || install -Dm755 build/sidecast-screen "$1/build/sidecast-screen"
install -Dm644 web/index.html "$1/web/index.html"
install -Dm644 mac/Sidecast.swift "$1/mac/Sidecast.swift"
install -Dm644 mac/install.sh "$1/mac/install.sh"
