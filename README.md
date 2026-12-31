# sidecast

A virtual monitor of this Hyprland laptop shown in a browser on the Mac, and the Mac's camera as
a webcam here. This laptop's sound plays on the Mac. The Mac needs only Chrome (or a current Safari).

    sidecast start | stop | status | url | log

    virtual monitor -> build/sidecast-grab -> ffmpeg (VA-API H.264) -> build/sidecast -> browser
    "Mac" speaker (null sink) -> ffmpeg (raw samples) -> build/sidecast -> browser
    Mac camera -> browser (WebCodecs H.264) -> build/sidecast -> ffmpeg -> /dev/videoN

`src/sidecast.clvr` is the server, in CleverLang 0.5.0 (`.toolchain/`). `capture/grab.c` is C because
Wayland passes screen buffers as file descriptors. `web/index.html` is the page. `./build.sh` builds
everything and proves the server's two laws (frame bounds, masking).

## One-time setup

1. Share it with the tailnet over HTTPS (browsers allow the camera only there):
   `sudo tailscale serve --bg 8470`. Undo: `sudo tailscale serve --https=443 off`.
2. A second virtual camera, in `/etc/modprobe.d/v4l2loopback.conf`:
   `options v4l2loopback video_nr=10,11 card_label="Enhanced Webcam,Mac Camera" exclusive_caps=1,1`
   then `sudo modprobe -r v4l2loopback && sudo modprobe v4l2loopback` with no app using a virtual camera.

## Settings

`~/.config/sidecast/config`, shell syntax; the defaults are at the top of `sidecast`:
`SIZE=1920x1200 FPS=60 BITRATE=20M AUDIO=default POSITION=auto-right SCALE=1 PORT=8470`.
`AUDIO`: `default` sends all sound to the Mac while sidecast runs, `on` only what you send to the
speaker "Mac", `off` none.

## Latency

`export SIDECAST_STAMP=1` in the config stamps frames with their capture time; with
`window.measure = true` in the page, `stats.late` lists their age in ms when drawn (the clocks of
both machines must agree). On this laptop alone, 1920x1200 at 54 fps: median 31, 95% under 43.

Hyprland's `render:direct_scanout` is off while sidecast runs: with it, a capture that starts
while a window is full screen never gets a frame.

## Security

The server listens on loopback, in a kernel sandbox, and sees only `$XDG_RUNTIME_DIR/sidecast`.
Screen and camera need the token in the link; it is in `~/.config/sidecast/token`. Delete that file
and restart to make old links useless. One viewer at a time: the newest wins. The Mac's
mouse and keyboard do not control the laptop.

## Building from a fresh clone

Needs Arch's `wayland`, `wayland-protocols`, `ffmpeg`, `gcc` and `libpulse`, and an Intel or AMD GPU with
VA-API H.264. The compiler is not in the repository; download it into `.toolchain/`:

    mkdir .toolchain
    curl -fLO https://github.com/cleverlang/cleverlang/releases/download/v0.5.0/clever-0.5.0-linux-x86_64.tar.gz
    echo "19fba207bed45fab9a80e4d573b0955dfcc1f8954158eecbf71b9d82d3e7084c  clever-0.5.0-linux-x86_64.tar.gz" | sha256sum -c
    tar -xzf clever-0.5.0-linux-x86_64.tar.gz -C .toolchain --strip-components=1
    ./build.sh
