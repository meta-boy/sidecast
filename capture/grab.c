// sidecast-grab OUTPUT FPS: writes raw BGRx frames of one Wayland output to stdout, each as soon as
// the screen changed (at most FPS a second), and the last one again IDLE_FPS times a second while
// nothing changes. With SIDECAST_STAMP=1 every frame carries the time it was captured, as 32 black
// or white 16x16 blocks at the top left (milliseconds, lowest bit first), to measure latency.
// The first line on stderr is "size W H". Exits when the output disappears or changes size.
#define _GNU_SOURCE
#include <errno.h>
#include <time.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <fcntl.h>
#include <wayland-client.h>
#include "copy.h"
#include "source.h"

static struct wl_shm *shm;
static struct ext_image_copy_capture_manager_v1 *mgr;
static struct ext_output_image_capture_source_manager_v1 *srcmgr;
static struct { struct wl_output *o; char name[64]; } outs[16];
static int nouts;
static uint32_t W, H, fmt = UINT32_MAX;
static int ready, stopped, constrained, frame_done, frame_failed;

#define IDLE_FPS 15
static int64_t now_ns(clockid_t c) { struct timespec t; clock_gettime(c, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void stamp(uint8_t *f) {
    uint32_t ms = (uint32_t)(now_ns(CLOCK_REALTIME) / 1000000);
    for (int b = 0; b < 32; b++) for (int y = 0; y < 16; y++) memset(f + ((size_t)y * W + b * 16) * 4, ms >> b & 1 ? 255 : 0, 64);
}

static void die(const char *m) { fprintf(stderr, "grab: %s\n", m); exit(1); }

static void o_geo(void *d, struct wl_output *o, int a, int b, int c, int e, int f, const char *g, const char *h, int i) {}
static void o_mode(void *d, struct wl_output *o, uint32_t f, int w, int h, int r) {}
static void o_done(void *d, struct wl_output *o) {}
static void o_scale(void *d, struct wl_output *o, int s) {}
static void o_name(void *d, struct wl_output *o, const char *n) { snprintf(d, 64, "%s", n); }
static void o_desc(void *d, struct wl_output *o, const char *n) {}
static const struct wl_output_listener ol = {o_geo, o_mode, o_done, o_scale, o_name, o_desc};

static void r_add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    if (!strcmp(i, wl_shm_interface.name)) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    else if (!strcmp(i, ext_image_copy_capture_manager_v1_interface.name)) mgr = wl_registry_bind(r, n, &ext_image_copy_capture_manager_v1_interface, 1);
    else if (!strcmp(i, ext_output_image_capture_source_manager_v1_interface.name)) srcmgr = wl_registry_bind(r, n, &ext_output_image_capture_source_manager_v1_interface, 1);
    else if (!strcmp(i, wl_output_interface.name) && v >= 4 && nouts < 16) {
        outs[nouts].o = wl_registry_bind(r, n, &wl_output_interface, 4);
        wl_output_add_listener(outs[nouts].o, &ol, outs[nouts].name);
        nouts++;
    }
}
static void r_del(void *d, struct wl_registry *r, uint32_t n) {}
static const struct wl_registry_listener rl = {r_add, r_del};

static uint32_t nw, nh;
static void s_size(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t w, uint32_t h) { nw = w; nh = h; }
static void s_fmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f) {
    if (f == WL_SHM_FORMAT_XRGB8888 || (f == WL_SHM_FORMAT_ARGB8888 && fmt == UINT32_MAX)) fmt = f;
}
static void s_dev(void *d, struct ext_image_copy_capture_session_v1 *s, struct wl_array *a) {}
static void s_dfmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f, struct wl_array *a) {}
static void s_done(void *d, struct ext_image_copy_capture_session_v1 *s) {
    if (ready && (nw != W || nh != H)) constrained = 1;
    W = nw; H = nh; ready = 1;
}
static void s_stop(void *d, struct ext_image_copy_capture_session_v1 *s) { stopped = 1; }
static const struct ext_image_copy_capture_session_v1_listener sl = {s_size, s_fmt, s_dev, s_dfmt, s_done, s_stop};

static void f_tr(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t t) {}
static void f_dmg(void *d, struct ext_image_copy_capture_frame_v1 *f, int x, int y, int w, int h) {}
static void f_time(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t a, uint32_t b, uint32_t c) {}
static void f_ready(void *d, struct ext_image_copy_capture_frame_v1 *f) { frame_done = 1; }
static void f_fail(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t r) { frame_failed = 1; if (r == 2) stopped = 1; }
static const struct ext_image_copy_capture_frame_v1_listener fl = {f_tr, f_dmg, f_time, f_ready, f_fail};

static struct ext_image_copy_capture_frame_v1 *request(struct ext_image_copy_capture_session_v1 *ses, struct wl_buffer *buf) {
    frame_done = frame_failed = 0;
    struct ext_image_copy_capture_frame_v1 *fr = ext_image_copy_capture_session_v1_create_frame(ses);
    ext_image_copy_capture_frame_v1_add_listener(fr, &fl, NULL);
    ext_image_copy_capture_frame_v1_attach_buffer(fr, buf);
    ext_image_copy_capture_frame_v1_damage_buffer(fr, 0, 0, W, H);
    ext_image_copy_capture_frame_v1_capture(fr);
    return fr;
}

int main(int c, char **v) {
    if (c != 3) die("usage: grab OUTPUT FPS");
    int fps = atoi(v[2]);
    if (fps < 1 || fps > 120) die("FPS must be 1 to 120");
    struct wl_display *dpy = wl_display_connect(NULL);
    if (!dpy) die("no Wayland display");
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &rl, NULL);
    wl_display_roundtrip(dpy);
    wl_display_roundtrip(dpy);
    if (!shm || !mgr || !srcmgr) die("the compositor lacks ext-image-copy-capture");
    struct wl_output *out = NULL;
    for (int i = 0; i < nouts; i++) if (!strcmp(outs[i].name, v[1])) out = outs[i].o;
    if (!out) die("no such output");
    struct ext_image_capture_source_v1 *src = ext_output_image_capture_source_manager_v1_create_source(srcmgr, out);
    struct ext_image_copy_capture_session_v1 *ses = ext_image_copy_capture_manager_v1_create_session(mgr, src, EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS);
    ext_image_copy_capture_session_v1_add_listener(ses, &sl, NULL);
    while (!ready && !stopped) if (wl_display_dispatch(dpy) < 0) die("connection lost");
    if (stopped || fmt == UINT32_MAX) die("no usable capture format");
    size_t size = (size_t)W * H * 4;
    int fd = memfd_create("sidecast", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, size)) die("cannot allocate the buffer");
    uint8_t *px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    uint8_t *last = malloc(size);
    if (px == MAP_FAILED || !last) die("cannot map the buffer");
    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
    struct wl_buffer *buf = wl_shm_pool_create_buffer(pool, 0, W, H, W * 4, fmt);
    fprintf(stderr, "size %u %u\n", W, H);
    fcntl(1, F_SETPIPE_SZ, 1 << 20);

    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    int do_stamp = getenv("SIDECAST_STAMP") != NULL, fresh = 0;
    int64_t gap = 750000000LL / fps, idle = 1000000000LL / (fps > IDLE_FPS ? IDLE_FPS : fps), sent = 0;
    struct ext_image_copy_capture_frame_v1 *fr = NULL;
    int have = 0;
    for (;;) {
        if (!fr) fr = request(ses, buf);
        while (wl_display_prepare_read(dpy) != 0) wl_display_dispatch_pending(dpy);
        wl_display_flush(dpy);
        struct pollfd p[2] = {{wl_display_get_fd(dpy), POLLIN, 0}, {tfd, POLLIN, 0}};
        if (poll(p, 2, -1) < 0 && errno != EINTR) die("poll");
        if (p[0].revents) { if (wl_display_read_events(dpy) < 0) die("connection lost"); }
        else wl_display_cancel_read(dpy);
        if (wl_display_dispatch_pending(dpy) < 0) die("connection lost");
        if (stopped || constrained) { fprintf(stderr, "grab: the output changed or went away\n"); return 3; }
        if (frame_done || frame_failed) {
            if (frame_done) { memcpy(last, px, size); if (do_stamp) stamp(last); have = fresh = 1; }
            ext_image_copy_capture_frame_v1_destroy(fr);
            fr = request(ses, buf);   // before the slow write below, or the next frame is missed
            wl_display_flush(dpy);
        }
        uint64_t n;
        if (read(tfd, &n, 8) < 0 && errno != EAGAIN) die("timer");
        int64_t now = now_ns(CLOCK_MONOTONIC);
        if (have && now >= sent + (fresh ? gap : idle)) {
            for (size_t at = 0; at < size;) {
                ssize_t k = write(1, last + at, size - at);
                if (k < 0 && errno == EINTR) continue;
                if (k <= 0) return 0;
                at += k;
            }
            sent = now;
            fresh = 0;
        }
        if (have) {
            int64_t due = sent + (fresh ? gap : idle);
            struct itimerspec it = {{0, 0}, {due / 1000000000LL, due % 1000000000LL}};
            timerfd_settime(tfd, TFD_TIMER_ABSTIME, &it, NULL);
        }
    }
}
