# sidecast

A virtual monitor of this Hyprland laptop shown on a Mac, and the Mac's camera as
a webcam here. This laptop's sound plays on the Mac. On the Mac it is an app, or a page in Chrome.

    sidecast start | stop | status | url | log | doctor
    sidecast place left | right | above | below | XxY

`place` is remembered. `XxY` is the top left corner in Hyprland's layout, for example `-1920x200`.

    virtual monitor -> build/sidecast-screen (all on the GPU, VA-API H.264) -> build/sidecast -> browser
    "Mac" speaker (null sink) -> ffmpeg (raw samples) -> build/sidecast -> browser
    Mac camera -> browser (WebCodecs H.264) -> build/sidecast -> ffmpeg -> /dev/videoN

`src/sidecast.clvr` is the server, in CleverLang 0.5.0 (`.toolchain/`). The capture is C because
Wayland passes screen buffers as file descriptors: `capture/screen.c` captures and encodes without a pixel
passing the CPU; where that does not work, `capture/grab.c` and ffmpeg take over, slower. `web/index.html` is the page. `./build.sh` builds
everything and proves the server's two laws (frame bounds, masking).

## Install

You need Hyprland (tested with 0.57), an x86-64 machine with an Intel or AMD GPU that encodes H.264,
and a Mac with Apple silicon. For anyone, without root:

    git clone https://github.com/meta-boy/sidecast.git && cd sidecast
    ./install.sh

or as an Arch package: `cd sidecast/packaging/arch && makepkg -si`. `sidecast doctor` says what is missing.
`./install.sh --uninstall` removes it.

Then, with a USB-C data cable between the two and Remote Login on (System Settings, General, Sharing):

    sidecast usb <your user name on the Mac>

This sets up the link and builds the Mac app (it needs `xcode-select --install`). From then on:
`sidecast start`, and open Sidecast on the Mac.

## Without a cable, and the camera

1. Share it with the tailnet over HTTPS (browsers allow video decoding and the camera only there or on localhost):
   `sudo tailscale serve --bg 8470`. Undo: `sudo tailscale serve --https=443 off`.
2. The camera needs v4l2loopback with a device named "Mac Camera". In `/etc/modprobe.d/v4l2loopback.conf`:
   `options v4l2loopback video_nr=11 card_label="Mac Camera" exclusive_caps=1`
   and `v4l2loopback` in `/etc/modules-load.d/v4l2loopback.conf`. If you have a virtual camera already, list both:
   `video_nr=10,11 card_label="Other Camera,Mac Camera" exclusive_caps=1,1`. Then, with no app using one,
   `sudo modprobe -r v4l2loopback; sudo modprobe v4l2loopback`, restart sidecast, and click Share camera on the Mac.

## The whole MacBook panel

macOS keeps browser full screen below the notch. `mac/Sidecast.swift` shows the page over the whole
panel; the notch covers a little of the top middle. It needs the Xcode command line tools; `sidecast usb`
builds and installs it; by hand, see its first lines.

## Over a USB cable

With a USB-C data cable the Mac offers a network over USB (measured: 10 Gbit/s with a USB 3 cable, 480 Mbit/s without; 1.5 ms), free of Wi-Fi delays.
Once: turn on Remote Login on the Mac (System Settings, General, Sharing) and run `sidecast usb <Mac user>`.
From then on sidecast opens the page at `http://localhost:8470` on the Mac whenever the cable is in, through
SSH with a key that can do nothing else. The NetworkManager profile `sidecast-usb` keeps the link up.

## Settings

`~/.config/sidecast/config`, shell syntax; the defaults are at the top of `sidecast`:
`SIZE=auto FPS=60 BITRATE=12M (whole M) AUDIO=default POSITION=auto-right SCALE=1 PORT=8470`.
`SIZE`: `auto` gives the monitor the shape of the browser page (1920 wide); `1920x1200` and the like fix it.
`AUDIO`: `default` sends all sound to the Mac while sidecast runs, `on` only what you send to the
speaker "Mac", `off` none.

For a 14-inch MacBook's own resolution over USB: `SIZE=3024x1962 SCALE=1.5` and `export SIDECAST_QP=24`.
`SIDECAST_QP` (lower is sharper, about 18 to 30) uses Intel's separate low-power encoder at a fixed quality:
faster, but without a bit rate cap, so not for a slow network. An i5-11500H reaches 58 fps this way with an app
that is light on the GPU, about 34 with one that is not. If `sidecast log` says "using the slower path", remove it.

## Latency

Over USB on the author's machines, full motion at 1920x1246: 59 fps, round trip 2 ms.

The page confirms each frame and at most 4 are on their way; `sidecast log` shows the round trip.

With the slower path through memory, `export SIDECAST_STAMP=1` in the config stamps frames with their capture time; with
`window.measure = true` in the page, `stats.late` lists their age in ms when drawn (the clocks of
both machines must agree). On this laptop alone, 1920x1200 at 54 fps: median 31, 95% under 43.

Hyprland's `render:direct_scanout` is off while sidecast runs: with it, a capture that starts
while a window is full screen never gets a frame.

## Security

The server listens on loopback, in a kernel sandbox, and sees only `$XDG_RUNTIME_DIR/sidecast`.
Screen and camera need the token in the link; it is in `~/.config/sidecast/token`. Delete that file
and restart to make old links useless. One viewer at a time: the newest wins. The Mac's
mouse and keyboard do not control the laptop.

## License

MIT, see `LICENSE`.
