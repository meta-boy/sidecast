#!/bin/sh
# builds build/sidecast-grab
set -eu
cd "$(dirname "$0")/.."
P=/usr/share/wayland-protocols
S=$P/staging/ext-image-capture-source/ext-image-capture-source-v1.xml
C=$P/staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml
F=$P/staging/ext-foreign-toplevel-list/ext-foreign-toplevel-list-v1.xml
wayland-scanner client-header "$S" build/source.h; wayland-scanner private-code "$S" build/source.c
wayland-scanner client-header "$C" build/copy.h;   wayland-scanner private-code "$C" build/copy.c
wayland-scanner private-code "$F" build/toplevel.c
cc -O2 -Wall -Ibuild capture/grab.c build/source.c build/copy.c build/toplevel.c -lwayland-client -pthread -o build/sidecast-grab
