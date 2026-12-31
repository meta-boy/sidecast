// sidecast-screen OUTPUT FPS BITRATE_KBIT GPU SOCKET: captures one Wayland output into GPU buffers,
// encodes them there (VA-API H.264) and writes FLV to the Unix socket. No pixel passes the CPU.
// Like sidecast-grab it sends on change, repeats the picture 15 times a second otherwise, and obeys
// `p` and `r` on the socket named by SIDECAST_CONTROL. Exit codes: 3 the output changed, 4 this
// path does not work here (the caller falls back to sidecast-grab and ffmpeg), 5 try again.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <drm_fourcc.h>
#include <gbm.h>
#include <libavcodec/avcodec.h>
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_drm.h>
#include <libavutil/opt.h>
#include <wayland-client.h>
#include "copy.h"
#include "dmabuf.h"
#include "source.h"

#define N 3
#define IDLE_FPS 15
static struct zwp_linux_dmabuf_v1 *dmabuf;
static struct ext_image_copy_capture_manager_v1 *mgr;
static struct ext_output_image_capture_source_manager_v1 *srcmgr;
static struct { struct wl_output *o; char name[64]; } outs[16];
static int nouts;
static uint32_t W, H, nw, nh;
static uint64_t mods[64];
static int nmods, ready, stopped, changed, frame_done, frame_failed;

static void die(const char *m) { fprintf(stderr, "screen: %s\n", m); exit(4); }
static void av(int r, const char *m) { if (r < 0) { fprintf(stderr, "screen: %s: %s\n", m, av_err2str(r)); exit(4); } }
static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }

static void o_geo(void *d, struct wl_output *o, int a, int b, int c, int e, int f, const char *g, const char *h, int i) {}
static void o_mode(void *d, struct wl_output *o, uint32_t f, int w, int h, int r) {}
static void o_done(void *d, struct wl_output *o) {}
static void o_scale(void *d, struct wl_output *o, int s) {}
static void o_name(void *d, struct wl_output *o, const char *n) { snprintf(d, 64, "%s", n); }
static void o_desc(void *d, struct wl_output *o, const char *n) {}
static const struct wl_output_listener ol = {o_geo, o_mode, o_done, o_scale, o_name, o_desc};
static void r_add(void *d, struct wl_registry *r, uint32_t n, const char *i, uint32_t v) {
    if (!strcmp(i, zwp_linux_dmabuf_v1_interface.name) && v >= 3) dmabuf = wl_registry_bind(r, n, &zwp_linux_dmabuf_v1_interface, 3);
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

// compressed layouts need a second plane that not every encoder reads: only the plain Intel ones
static int plain(uint64_t m) {
    if (m == DRM_FORMAT_MOD_INVALID) return 0;
    return m >> 56 != DRM_FORMAT_MOD_VENDOR_INTEL || m == I915_FORMAT_MOD_X_TILED || m == I915_FORMAT_MOD_Y_TILED || m == I915_FORMAT_MOD_4_TILED;
}
static void s_size(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t w, uint32_t h) { nw = w; nh = h; }
static void s_fmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f) {}
static void s_dev(void *d, struct ext_image_copy_capture_session_v1 *s, struct wl_array *a) {}
static void s_dfmt(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f, struct wl_array *a) {
    if (f != DRM_FORMAT_XRGB8888 || ready) return;
    uint64_t *m;
    wl_array_for_each(m, a) if (plain(*m) && nmods < 64) mods[nmods++] = *m;
}
static void s_done(void *d, struct ext_image_copy_capture_session_v1 *s) {
    if (ready && (nw != W || nh != H)) changed = 1;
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

static struct ext_image_copy_capture_frame_v1 *request(struct ext_image_copy_capture_session_v1 *ses, struct wl_buffer *b) {
    frame_done = frame_failed = 0;
    struct ext_image_copy_capture_frame_v1 *f = ext_image_copy_capture_session_v1_create_frame(ses);
    ext_image_copy_capture_frame_v1_add_listener(f, &fl, NULL);
    ext_image_copy_capture_frame_v1_attach_buffer(f, b);
    ext_image_copy_capture_frame_v1_damage_buffer(f, 0, 0, W, H);
    ext_image_copy_capture_frame_v1_capture(f);
    return f;
}

static AVDRMFrameDescriptor desc[N];
static struct wl_buffer *bufs[N];
static AVBufferRef *drm, *frames;
static AVFilterContext *in, *out;
static AVCodecContext *enc;
static AVFormatContext *mux;
static AVStream *st;
static void keep(void *o, uint8_t *d) {}   // the descriptors live as long as the program

static void open_encoder(const char *gpu, int fps, int kbit, const char *sock) {
    char s[256];
    av(av_hwdevice_ctx_create(&drm, AV_HWDEVICE_TYPE_DRM, gpu, NULL, 0), "GPU");
    frames = av_hwframe_ctx_alloc(drm);
    AVHWFramesContext *fc = (AVHWFramesContext *)frames->data;
    fc->format = AV_PIX_FMT_DRM_PRIME; fc->sw_format = AV_PIX_FMT_BGR0; fc->width = W; fc->height = H;
    av(av_hwframe_ctx_init(frames), "GPU frames");

    AVFilterGraph *g = avfilter_graph_alloc();
    in = avfilter_graph_alloc_filter(g, avfilter_get_by_name("buffer"), "in");
    AVBufferSrcParameters *bp = av_buffersrc_parameters_alloc();
    bp->format = AV_PIX_FMT_DRM_PRIME; bp->width = W; bp->height = H; bp->time_base = (AVRational){1, 1000}; bp->hw_frames_ctx = frames;
    bp->color_space = AVCOL_SPC_RGB; bp->color_range = AVCOL_RANGE_JPEG;
    av(av_buffersrc_parameters_set(in, bp), "filter input");
    av_free(bp);
    av(avfilter_init_str(in, NULL), "filter input");
    av(avfilter_graph_create_filter(&out, avfilter_get_by_name("buffersink"), "out", NULL, NULL, g), "filter output");
    AVFilterInOut *a = avfilter_inout_alloc(), *b = avfilter_inout_alloc();
    a->name = av_strdup("in"); a->filter_ctx = in; b->name = av_strdup("out"); b->filter_ctx = out;
    av(avfilter_graph_parse_ptr(g, "hwmap=derive_device=vaapi,scale_vaapi=format=nv12:out_color_matrix=bt709:out_range=tv", &b, &a, NULL), "filters");
    av(avfilter_graph_config(g, NULL), "filters");

    const AVCodec *c = avcodec_find_encoder_by_name("h264_vaapi");
    if (!c) die("FFmpeg has no h264_vaapi");
    enc = avcodec_alloc_context3(c);
    enc->width = W; enc->height = H; enc->pix_fmt = AV_PIX_FMT_VAAPI;
    enc->time_base = (AVRational){1, 1000}; enc->framerate = (AVRational){fps, 1};
    enc->gop_size = 600; enc->max_b_frames = 0;
    enc->bit_rate = enc->rc_max_rate = kbit * 1000LL; enc->rc_buffer_size = kbit * 200;
    enc->colorspace = AVCOL_SPC_BT709; enc->color_primaries = AVCOL_PRI_BT709; enc->color_trc = AVCOL_TRC_BT709; enc->color_range = AVCOL_RANGE_MPEG;
    enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    enc->hw_frames_ctx = av_buffer_ref(av_buffersink_get_hw_frames_ctx(out));
    av_opt_set_int(enc->priv_data, "async_depth", 1, 0);
    // the chip's separate low-power encoder: faster, but often only at a fixed quality (no bit rate cap)
    const char *qp = getenv("SIDECAST_QP");
    if (qp && atoi(qp) > 0) {
        enc->bit_rate = enc->rc_max_rate = enc->rc_buffer_size = 0;
        av_opt_set_int(enc->priv_data, "low_power", 1, 0);
        av_opt_set(enc->priv_data, "rc_mode", "CQP", 0);
        av_opt_set_int(enc->priv_data, "qp", atoi(qp), 0);
    }
    av(avcodec_open2(enc, c, NULL), "encoder");

    snprintf(s, sizeof s, "unix:%s", sock);
    av(avformat_alloc_output_context2(&mux, NULL, "flv", s), "FLV");
    st = avformat_new_stream(mux, NULL);
    av(avcodec_parameters_from_context(st->codecpar, enc), "FLV");
    st->time_base = enc->time_base;
    if (avio_open(&mux->pb, s, AVIO_FLAG_WRITE) < 0) exit(5);
    AVDictionary *o = NULL;
    av_dict_set(&o, "flvflags", "no_duration_filesize", 0);
    av(avformat_write_header(mux, &o), "FLV");
}

static void encode(int i) {
    static int64_t start, last = -1;
    static AVPacket *pkt;
    if (!start) { start = now_ns(); pkt = av_packet_alloc(); }
    AVFrame *f = av_frame_alloc(), *v = av_frame_alloc();
    f->format = AV_PIX_FMT_DRM_PRIME; f->width = W; f->height = H;
    f->data[0] = (uint8_t *)&desc[i];
    f->buf[0] = av_buffer_create((uint8_t *)&desc[i], sizeof desc[i], keep, NULL, 0);
    f->hw_frames_ctx = av_buffer_ref(frames);
    f->colorspace = AVCOL_SPC_RGB; f->color_range = AVCOL_RANGE_JPEG;
    f->pts = (now_ns() - start) / 1000000;
    if (f->pts <= last) f->pts = last + 1;
    last = f->pts;
    av(av_buffersrc_add_frame(in, f), "GPU import");
    av(av_buffersink_get_frame(out, v), "GPU convert");
    v->pict_type = AV_PICTURE_TYPE_NONE;
    av(avcodec_send_frame(enc, v), "encode");
    int r;
    while ((r = avcodec_receive_packet(enc, pkt)) >= 0) {
        av_packet_rescale_ts(pkt, enc->time_base, st->time_base);
        pkt->stream_index = 0;
        if (av_write_frame(mux, pkt) < 0) exit(0);   // the server wants a new stream
        avio_flush(mux->pb);
        if (mux->pb->error) exit(0);
        av_packet_unref(pkt);
    }
    if (r != AVERROR(EAGAIN)) av(r, "encode");
    av_frame_free(&f); av_frame_free(&v);
}

int main(int c, char **v) {
    if (c != 6) die("usage: screen OUTPUT FPS KBIT GPU SOCKET");
    int fps = atoi(v[2]), kbit = atoi(v[3]);
    if (fps < 1 || fps > 120 || kbit < 100) die("bad FPS or bit rate");
    av_log_set_level(AV_LOG_ERROR);
    struct wl_display *dpy = wl_display_connect(NULL);
    if (!dpy) die("no Wayland display");
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &rl, NULL);
    wl_display_roundtrip(dpy);
    wl_display_roundtrip(dpy);
    if (!dmabuf || !mgr || !srcmgr) die("the compositor lacks capture into GPU buffers");
    struct wl_output *o = NULL;
    for (int i = 0; i < nouts; i++) if (!strcmp(outs[i].name, v[1])) o = outs[i].o;
    if (!o) exit(5);
    struct ext_image_copy_capture_session_v1 *ses = ext_image_copy_capture_manager_v1_create_session(mgr,
        ext_output_image_capture_source_manager_v1_create_source(srcmgr, o), EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS);
    ext_image_copy_capture_session_v1_add_listener(ses, &sl, NULL);
    while (!ready && !stopped) if (wl_display_dispatch(dpy) < 0) die("connection lost");
    if (stopped || !nmods) die("no usable GPU format");

    int gfd = open(v[4], O_RDWR | O_CLOEXEC);
    struct gbm_device *gbm = gfd < 0 ? NULL : gbm_create_device(gfd);
    if (!gbm) die("cannot open the GPU");
    for (int i = 0; i < N; i++) {
        struct gbm_bo *bo = gbm_bo_create_with_modifiers2(gbm, W, H, GBM_FORMAT_XRGB8888, mods, nmods, GBM_BO_USE_RENDERING);
        if (!bo || gbm_bo_get_plane_count(bo) != 1) die("cannot allocate GPU buffers");
        int fd = gbm_bo_get_fd(bo);
        uint64_t m = gbm_bo_get_modifier(bo);
        uint32_t stride = gbm_bo_get_stride(bo), off = gbm_bo_get_offset(bo, 0);
        off_t len = lseek(fd, 0, SEEK_END);
        struct zwp_linux_buffer_params_v1 *p = zwp_linux_dmabuf_v1_create_params(dmabuf);
        zwp_linux_buffer_params_v1_add(p, fd, 0, off, stride, m >> 32, m & 0xffffffff);
        bufs[i] = zwp_linux_buffer_params_v1_create_immed(p, W, H, DRM_FORMAT_XRGB8888, 0);
        zwp_linux_buffer_params_v1_destroy(p);
        desc[i] = (AVDRMFrameDescriptor){.nb_objects = 1, .objects[0] = {fd, len > 0 ? len : (size_t)stride * H, m}, .nb_layers = 1,
            .layers[0] = {.format = DRM_FORMAT_XRGB8888, .nb_planes = 1, .planes[0] = {0, off, stride}}};
        if (!i) fprintf(stderr, "size %u %u on the GPU, layout %#llx\n", W, H, (unsigned long long)m);
    }
    open_encoder(v[4], fps, kbit, v[5]);

    int ctl = -1, held = 0, fresh = 0, filling = 0, newest = -1;
    const char *path = getenv("SIDECAST_CONTROL");
    if (path) {
        struct sockaddr_un a = {.sun_family = AF_UNIX};
        snprintf(a.sun_path, sizeof a.sun_path, "%s", path);
        ctl = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (connect(ctl, (struct sockaddr *)&a, sizeof a)) exit(5);
    }
    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    int64_t gap = 750000000LL / fps, idle = 1000000000LL / (fps > IDLE_FPS ? IDLE_FPS : fps), sent = 0;
    int64_t stat_at = now_ns(), spent = 0, worst = 0;
    int count = 0, stats = getenv("SIDECAST_STATS") != NULL;
    struct ext_image_copy_capture_frame_v1 *fr = request(ses, bufs[0]);
    for (;;) {
        while (wl_display_prepare_read(dpy) != 0) wl_display_dispatch_pending(dpy);
        wl_display_flush(dpy);
        struct pollfd p[3] = {{wl_display_get_fd(dpy), POLLIN, 0}, {tfd, POLLIN, 0}, {ctl, POLLIN, 0}};
        if (poll(p, 3, -1) < 0 && errno != EINTR) die("poll");
        if (p[0].revents) { if (wl_display_read_events(dpy) < 0) die("connection lost"); }
        else wl_display_cancel_read(dpy);
        if (wl_display_dispatch_pending(dpy) < 0) die("connection lost");
        if (stopped || changed) { fprintf(stderr, "screen: the output changed or went away\n"); return 3; }
        if (frame_done || frame_failed) {
            if (frame_done) { newest = filling; fresh = 1; filling = (filling + 1) % N; }
            ext_image_copy_capture_frame_v1_destroy(fr);
            fr = request(ses, bufs[filling]);   // at once, or the next frame is missed
            wl_display_flush(dpy);
        }
        if (p[2].revents) {
            char b[64];
            ssize_t k = read(ctl, b, sizeof b);
            if (k <= 0) return 0;
            held = b[k - 1] == 'p';
        }
        uint64_t n;
        if (read(tfd, &n, 8) < 0 && errno != EAGAIN) die("timer");
        if (newest < 0 || held) continue;
        int64_t t = now_ns();
        if (t >= sent + (fresh ? gap : idle)) {
            encode(newest);
            sent = t;
            fresh = 0;
            int64_t d = now_ns() - t;
            spent += d; count++;
            if (d > worst) worst = d;
            if (stats && t - stat_at > 5000000000LL) {
                fprintf(stderr, "screen: %.1f fps, encoding %.1f ms, worst %.1f\n", count * 1e9 / (t - stat_at), spent / 1e6 / count, worst / 1e6);
                stat_at = t; spent = worst = count = 0;
            }
        }
        int64_t due = sent + (fresh ? gap : idle);
        struct itimerspec it = {{0, 0}, {due / 1000000000LL, due % 1000000000LL}};
        timerfd_settime(tfd, TFD_TIMER_ABSTIME, &it, NULL);
    }
}
