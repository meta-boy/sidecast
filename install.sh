#!/bin/sh
# Builds sidecast and installs it for this user, without root: ~/.local/lib/sidecast and
# ~/.local/bin/sidecast. "./install.sh --uninstall" removes it. On Arch, the package in
# packaging/arch does the same system-wide.
set -eu
cd "$(dirname "$0")"
LIB=${PREFIX:-$HOME/.local}/lib/sidecast
BIN=${PREFIX:-$HOME/.local}/bin
if [ "${1:-}" = --uninstall ]; then
  systemctl --user stop sidecast 2>/dev/null || true
  [ "$(readlink "$BIN/sidecast" 2>/dev/null)" = "$LIB/sidecast" ] && rm "$BIN/sidecast"
  rm -rf "$LIB"
  echo "Removed. Settings and keys are still in ~/.config/sidecast."
  exit 0
fi
missing=
need() { command -v "$1" >/dev/null 2>&1 || missing="$missing $2"; }
need hyprctl hyprland; need ffmpeg ffmpeg; need pactl libpulse; need python3 python; need ssh openssh
need curl curl; need cc gcc; need wayland-scanner wayland; need ping iputils; need ip iproute2; need pkg-config pkgconf
[ -d /usr/share/wayland-protocols/staging/ext-image-copy-capture ] || missing="$missing wayland-protocols"
if [ -n "$missing" ]; then
  echo "Missing:$missing" >&2
  command -v pacman >/dev/null && echo "Install with: sudo pacman -S --needed$missing" >&2
  exit 1
fi
./build.sh
./copy.sh "$LIB"
mkdir -p "$BIN"
ln -sfn "$LIB/sidecast" "$BIN/sidecast"
echo
echo "Installed: $BIN/sidecast"
case ":$PATH:" in *":$BIN:"*) ;; *) echo "Add $BIN to your PATH." ;; esac
"$BIN/sidecast" doctor || true
