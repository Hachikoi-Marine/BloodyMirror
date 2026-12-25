// Pictures of the screen, and mouse and keyboard. On Wayland a program has to go through the
// desktop's portal: the person at the PC picks the screens once, and the pictures arrive over
// PipeWire. On X11 it asks the X server. What `bm_grab` makes is the same as in app/screen.c.
#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <pipewire/pipewire.h>
#include <pthread.h>
#include <spa/param/video/format-utils.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <turbojpeg.h>
#include <unistd.h>

typedef uint8_t u8;
typedef uint32_t u32;
#define BLOCK 64
#define MAX_SCREENS 16
// Portal screens have no common coordinates that can be relied on, so each gets its own range.
#define APART 20000

int bm_config_dir(char *out, u32 cap);
void bm_sleep(u32 ms);

// ---- what the window reads; the numbers match app/win32.blood and linux/app/system.blood ----
#define SHARED ((_Atomic u32 *)0x00004D4400000000ull)
enum { W_SEQ = 3, W_WATCHED = 17, W_SCREEN = 20 };
enum { ASKING = 1, READY = 2, REFUSED = 3, NO_PORTAL = 4, ONLY_LOOK = 5 };
static void state(u32 s) { atomic_store(&SHARED[W_SCREEN], s); atomic_fetch_add(&SHARED[W_SEQ], 1); }

static int wayland;
static Display *x11;

// ---- portal ----
#define PORTAL "org.freedesktop.portal.Desktop"
#define PORTAL_AT "/org/freedesktop/portal/desktop"
#define CAST "org.freedesktop.portal.ScreenCast"
#define REMOTE "org.freedesktop.portal.RemoteDesktop"

typedef struct {
    u32 node; int w, h, logical_w, logical_h, format;
    struct pw_stream *stream; struct spa_hook hook; struct pw_buffer *last;
} Cast;
static Cast casts[MAX_SCREENS];
static atomic_int cast_count, may_control;
static struct pw_thread_loop *pw;
static struct pw_core *core;
static GDBusConnection *bus;
static char *session;

static GDBusConnection *session_bus(void) {
    static GDBusConnection *b;
    if (!b) { b = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL); if (b) g_dbus_connection_set_exit_on_close(b, FALSE); }
    return b;
}

static u32 portal_number(const char *iface, const char *name) {
    GVariant *r = g_dbus_connection_call_sync(bus, PORTAL, PORTAL_AT, "org.freedesktop.DBus.Properties", "Get", g_variant_new("(ss)", iface, name), G_VARIANT_TYPE("(v)"), 0, 10000, NULL, NULL);
    if (!r) return 0;
    GVariant *v; g_variant_get(r, "(v)", &v);
    u32 n = g_variant_is_of_type(v, G_VARIANT_TYPE_UINT32) ? g_variant_get_uint32(v) : 0;
    g_variant_unref(v); g_variant_unref(r);
    return n;
}

typedef struct { GMainLoop *loop; GVariant *result; u32 code; } Answer;
static void answered(GDBusConnection *b, const char *from, const char *path, const char *iface, const char *signal, GVariant *v, void *p) {
    (void)b; (void)from; (void)path; (void)iface; (void)signal;
    Answer *a = p;
    g_variant_get(v, "(u@a{sv})", &a->code, &a->result);
    g_main_loop_quit(a->loop);
}
// Asks the portal for something and waits for the answer, which may take as long as somebody needs
// to click. `args` is everything before the options. NULL when refused.
static GVariant *ask(const char *iface, const char *method, GVariant **args, int n, GVariantBuilder *options) {
    static int count;
    char token[32], path[256], me[128];
    snprintf(token, sizeof token, "bm%d_%d", (int)getpid(), ++count);
    snprintf(me, sizeof me, "%s", g_dbus_connection_get_unique_name(bus) + 1);
    for (char *c = me; *c; c++) if (*c == '.') *c = '_';
    snprintf(path, sizeof path, PORTAL_AT "/request/%s/%s", me, token);
    g_variant_builder_add(options, "{sv}", "handle_token", g_variant_new_string(token));
    Answer a = { g_main_loop_new(g_main_context_get_thread_default(), FALSE), NULL, 1 };
    guint sub = g_dbus_connection_signal_subscribe(bus, PORTAL, "org.freedesktop.portal.Request", "Response", path, NULL, 0, answered, &a, NULL);
    GVariant *all[4];
    for (int i = 0; i < n; i++) all[i] = args[i];
    all[n] = g_variant_builder_end(options);
    GError *e = NULL;
    GVariant *r = g_dbus_connection_call_sync(bus, PORTAL, PORTAL_AT, iface, method, g_variant_new_tuple(all, (gsize)n + 1), NULL, 0, 30000, NULL, &e);
    if (r) { g_variant_unref(r); g_main_loop_run(a.loop); }
    else { fprintf(stderr, "bloodymirror: %s: %s\n", method, e->message); g_error_free(e); }
    g_dbus_connection_signal_unsubscribe(bus, sub);
    g_main_loop_unref(a.loop);
    if (r && a.code) fprintf(stderr, "bloodymirror: %s was refused (%u)\n", method, a.code);
    if (a.code && a.result) { g_variant_unref(a.result); a.result = NULL; }
    return a.result;
}

// ---- PipeWire: keeps the newest picture of each screen, without copying it until it is needed ----
static void on_format(void *p, uint32_t id, const struct spa_pod *param) {
    Cast *c = p; struct spa_video_info_raw info = { 0 }; u8 room[1024];
    if (!param || id != SPA_PARAM_Format || spa_format_video_raw_parse(param, &info) < 0) return;
    if (c->last) { pw_stream_queue_buffer(c->stream, c->last); c->last = NULL; }
    c->w = (int)info.size.width; c->h = (int)info.size.height;
    c->format = info.format == SPA_VIDEO_FORMAT_RGBx || info.format == SPA_VIDEO_FORMAT_RGBA ? TJPF_RGBX : TJPF_BGRX;
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(room, sizeof room);
    const struct spa_pod *want[1] = { spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
        SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 3, 8),
        SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr))) };
    pw_stream_update_params(c->stream, want, 1);
}
static void on_picture(void *p) {
    Cast *c = p; struct pw_buffer *b;
    while ((b = pw_stream_dequeue_buffer(c->stream))) {
        struct spa_data *d = &b->buffer->datas[0];
        // A buffer without pixels only says that something else changed.
        if (!d->data || !d->chunk->size || (d->chunk->flags & SPA_CHUNK_FLAG_CORRUPTED)) { pw_stream_queue_buffer(c->stream, b); continue; }
        if (c->last) pw_stream_queue_buffer(c->stream, c->last);
        c->last = b;
    }
}
static void on_gone(void *p, struct pw_buffer *b) { Cast *c = p; if (c->last == b) c->last = NULL; }
static void on_state(void *p, enum pw_stream_state old, enum pw_stream_state now, const char *error) {
    (void)p; (void)old;
    if (now == PW_STREAM_STATE_ERROR) fprintf(stderr, "bloodymirror: PipeWire: %s\n", error ? error : "?");
}
static const struct pw_stream_events stream_events = { PW_VERSION_STREAM_EVENTS, .state_changed = on_state, .param_changed = on_format, .remove_buffer = on_gone, .process = on_picture };

static int watch_casts(int fd, int n) {
    pw_init(NULL, NULL);
    pw = pw_thread_loop_new("bloodymirror", NULL);
    struct pw_context *context = pw ? pw_context_new(pw_thread_loop_get_loop(pw), NULL, 0) : NULL;
    if (!context || pw_thread_loop_start(pw) < 0) { close(fd); return 0; }
    pw_thread_loop_lock(pw);
    core = pw_context_connect_fd(context, fd, NULL, 0);
    int ok = core != NULL;
    for (int i = 0; ok && i < n; i++) {
        Cast *c = &casts[i]; u8 room[1024];
        struct spa_pod_builder b = SPA_POD_BUILDER_INIT(room, sizeof room);
        c->stream = pw_stream_new(core, "BloodyMirror", pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Screen", NULL));
        if (!c->stream) { ok = 0; break; }
        pw_stream_add_listener(c->stream, &c->hook, &stream_events, c);
        const struct spa_pod *format[1] = { spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
            SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
            SPA_FORMAT_VIDEO_format, SPA_POD_CHOICE_ENUM_Id(5, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_RGBx, SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_RGBA),
            SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&SPA_RECTANGLE(1920, 1080), &SPA_RECTANGLE(1, 1), &SPA_RECTANGLE(16384, 16384)),
            SPA_FORMAT_VIDEO_framerate, SPA_POD_CHOICE_RANGE_Fraction(&SPA_FRACTION(30, 1), &SPA_FRACTION(0, 1), &SPA_FRACTION(240, 1))) };
        ok = pw_stream_connect(c->stream, PW_DIRECTION_INPUT, c->node, PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS, format, 1) >= 0;
    }
    pw_thread_loop_unlock(pw);
    return ok;
}

static void token_path(char *out, u32 cap) { int n = bm_config_dir(out, cap); snprintf(out + n, cap - (u32)n, "screen-token"); }

static void on_closed(GDBusConnection *b, const char *from, const char *path, const char *iface, const char *signal, GVariant *v, void *p) {
    (void)b; (void)from; (void)path; (void)iface; (void)signal; (void)v; (void)p;
    // Somebody stopped it from the desktop's own indicator. That is a no until they say otherwise.
    atomic_store(&may_control, 0);
    atomic_store(&cast_count, 0);
    state(REFUSED);
}

// Runs on its own, because the person at the PC may take a while to answer.
static void *portal(void *unused) {
    (void)unused;
    GMainContext *context = g_main_context_new();
    g_main_context_push_thread_default(context);
    if (!(bus = session_bus()) || !portal_number(CAST, "version")) { state(NO_PORTAL); return NULL; }
    u32 remote = portal_number(REMOTE, "version"), kinds = remote ? portal_number(REMOTE, "AvailableDeviceTypes") & 3 : 0;
    int control = kinds != 0;
    const char *iface = control ? REMOTE : CAST;
    int remembers = control ? remote >= 2 : portal_number(CAST, "version") >= 4;
    char path[4200], old[256] = "";
    token_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (f) { if (!fgets(old, sizeof old, f)) old[0] = 0; fclose(f); }
    state(ASKING);

    GVariantBuilder o; GVariant *r, *a[2];
    g_variant_builder_init(&o, G_VARIANT_TYPE_VARDICT);
    char token[32]; snprintf(token, sizeof token, "bms%d", (int)getpid());
    g_variant_builder_add(&o, "{sv}", "session_handle_token", g_variant_new_string(token));
    if (!(r = ask(iface, "CreateSession", NULL, 0, &o)) || !g_variant_lookup(r, "session_handle", "s", &session)) { state(NO_PORTAL); return NULL; }
    g_dbus_connection_signal_subscribe(bus, PORTAL, "org.freedesktop.portal.Session", "Closed", session, NULL, 0, on_closed, NULL, NULL);

    if (control) {
        g_variant_builder_init(&o, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&o, "{sv}", "types", g_variant_new_uint32(kinds));
        if (remembers) { g_variant_builder_add(&o, "{sv}", "persist_mode", g_variant_new_uint32(2)); if (*old) g_variant_builder_add(&o, "{sv}", "restore_token", g_variant_new_string(old)); }
        a[0] = g_variant_new_object_path(session);
        if (!ask(REMOTE, "SelectDevices", a, 1, &o)) { state(REFUSED); return NULL; }
    }
    g_variant_builder_init(&o, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&o, "{sv}", "types", g_variant_new_uint32(1));
    g_variant_builder_add(&o, "{sv}", "multiple", g_variant_new_boolean(TRUE));
    if (portal_number(CAST, "AvailableCursorModes") & 2) g_variant_builder_add(&o, "{sv}", "cursor_mode", g_variant_new_uint32(2));
    if (!control && remembers) { g_variant_builder_add(&o, "{sv}", "persist_mode", g_variant_new_uint32(2)); if (*old) g_variant_builder_add(&o, "{sv}", "restore_token", g_variant_new_string(old)); }
    a[0] = g_variant_new_object_path(session);
    if (!ask(CAST, "SelectSources", a, 1, &o)) { state(REFUSED); return NULL; }

    g_variant_builder_init(&o, G_VARIANT_TYPE_VARDICT);
    a[0] = g_variant_new_object_path(session); a[1] = g_variant_new_string("");
    if (!(r = ask(iface, "Start", a, 2, &o))) { state(REFUSED); return NULL; }
    char *fresh = NULL;
    if (g_variant_lookup(r, "restore_token", "s", &fresh) && (f = fopen(path, "w"))) { fputs(fresh, f); fclose(f); }
    u32 devices = 0;
    g_variant_lookup(r, "devices", "u", &devices);

    GVariantIter *list = NULL; u32 node; GVariant *about; int n = 0;
    if (g_variant_lookup(r, "streams", "a(ua{sv})", &list)) while (n < MAX_SCREENS && g_variant_iter_next(list, "(u@a{sv})", &node, &about)) {
        Cast *c = &casts[n++];
        c->node = node;
        g_variant_lookup(about, "size", "(ii)", &c->logical_w, &c->logical_h);
        g_variant_unref(about);
    }
    GUnixFDList *fds = NULL; int fd = -1, at = -1;
    g_variant_builder_init(&o, G_VARIANT_TYPE_VARDICT);
    GVariant *opened = n ? g_dbus_connection_call_with_unix_fd_list_sync(bus, PORTAL, PORTAL_AT, CAST, "OpenPipeWireRemote", g_variant_new("(oa{sv})", session, &o), G_VARIANT_TYPE("(h)"), 0, 30000, NULL, &fds, NULL, NULL) : NULL;
    if (opened && fds) { g_variant_get(opened, "(h)", &at); fd = g_unix_fd_list_get(fds, at, NULL); }
    if (fd < 0 || !watch_casts(fd, n)) { state(NO_PORTAL); return NULL; }
    // Sizes come with the first picture.
    for (int i = 0; i < 100; i++) {
        int known = 0;
        pw_thread_loop_lock(pw); for (int j = 0; j < n; j++) known += casts[j].last != NULL; pw_thread_loop_unlock(pw);
        if (known == n) break;
        bm_sleep(50);
    }
    atomic_store(&may_control, control && devices);
    atomic_store(&cast_count, n);
    state(control && devices ? READY : ONLY_LOOK);
    g_main_loop_run(g_main_loop_new(context, FALSE)); // for on_closed
    return NULL;
}

static int ignore_error(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }

// Gets ready to take pictures. On Wayland this may ask the person at the PC.
void bm_desktop(void) {
    const char *kind = getenv("XDG_SESSION_TYPE"), *w = getenv("WAYLAND_DISPLAY");
    wayland = (w && *w) || (kind && !strcmp(kind, "wayland"));
    if (wayland) {
        pthread_t t;
        if (pthread_create(&t, NULL, portal, NULL)) state(NO_PORTAL); else pthread_detach(t);
        return;
    }
    int a, b, c, d;
    x11 = XOpenDisplay(NULL);
    if (x11 && (!XShmQueryExtension(x11) || !XTestQueryExtension(x11, &a, &b, &c, &d))) { XCloseDisplay(x11); x11 = NULL; }
    if (x11) XSetErrorHandler(ignore_error);
    state(x11 ? READY : NO_PORTAL);
}

// Fills x, y, width, height for each screen, main one first. Returns how many.
int bm_screens(int *out, int cap) {
    int n = 0;
    if (wayland) {
        n = atomic_load(&cast_count);
        if (!n) return 0;
        pw_thread_loop_lock(pw);
        for (int i = 0; i < n && i < cap; i++) { int *o = out + i * 4; o[0] = i * APART; o[1] = 0; o[2] = casts[i].w ? casts[i].w : casts[i].logical_w; o[3] = casts[i].h ? casts[i].h : casts[i].logical_h; }
        pw_thread_loop_unlock(pw);
        return n;
    }
    if (!x11) return 0;
    int count = 0;
    XRRMonitorInfo *m = XRRGetMonitors(x11, DefaultRootWindow(x11), True, &count);
    for (int i = 0; m && i < count && n < cap; i++) {
        int at = n++;
        if (m[i].primary) { memmove(out + 4, out, (size_t)at * 16); at = 0; }
        int *o = out + at * 4; o[0] = m[i].x; o[1] = m[i].y; o[2] = m[i].width; o[3] = m[i].height;
    }
    if (m) XRRFreeMonitors(m);
    if (!n && cap) { XWindowAttributes r; XGetWindowAttributes(x11, DefaultRootWindow(x11), &r); out[0] = out[1] = 0; out[2] = r.width; out[3] = r.height; n = 1; }
    return n;
}

// ---- taking pictures ----
static struct { u32 *now, *old; int w, h, x, y, format, fresh; } g;

static int grab_ready(int w, int h) {
    if (g.now && g.w == w && g.h == h) return 1;
    free(g.now); free(g.old);
    memset(&g, 0, sizeof g);
    g.now = malloc((size_t)w * h * 4); g.old = malloc((size_t)w * h * 4);
    if (!g.now || !g.old) { free(g.now); free(g.old); g.now = g.old = NULL; return 0; }
    g.w = w; g.h = h; g.fresh = 1;
    return 1;
}

static int cast_picture(int i, int w, int h) {
    int ok = 0;
    if (i < 0 || i >= atomic_load(&cast_count)) return 0;
    pw_thread_loop_lock(pw);
    Cast *c = &casts[i];
    if (c->last && c->w == w && c->h == h) {
        struct spa_data *d = &c->last->buffer->datas[0];
        int stride = d->chunk->stride ? d->chunk->stride : w * 4;
        size_t from = d->chunk->offset;
        if (stride >= w * 4 && from + (size_t)stride * (h - 1) + (size_t)w * 4 <= d->maxsize) {
            for (int y = 0; y < h; y++) memcpy(g.now + (size_t)y * w, (u8 *)d->data + from + (size_t)y * stride, (size_t)w * 4);
            if (g.format != c->format) { g.format = c->format; g.fresh = 1; }
            ok = 1;
        }
    }
    pw_thread_loop_unlock(pw);
    return ok;
}

static void add_cursor(int x, int y, int w, int h) {
    XFixesCursorImage *c = XFixesGetCursorImage(x11);
    if (!c) return;
    int left = c->x - c->xhot - x, top = c->y - c->yhot - y;
    for (int j = 0; j < c->height; j++) for (int i = 0; i < c->width; i++) {
        int px = left + i, py = top + j;
        if (px < 0 || py < 0 || px >= w || py >= h) continue;
        u32 s = (u32)c->pixels[j * c->width + i], a = 255 - (s >> 24), *d = &g.now[(size_t)py * w + px];
        u32 r = ((*d >> 16 & 255) * a / 255) + (s >> 16 & 255), n = ((*d >> 8 & 255) * a / 255) + (s >> 8 & 255), b = ((*d & 255) * a / 255) + (s & 255);
        *d = (r > 255 ? 255 : r) << 16 | (n > 255 ? 255 : n) << 8 | (b > 255 ? 255 : b);
    }
    XFree(c);
}
static int x11_picture(int x, int y, int w, int h) {
    static XImage *im; static XShmSegmentInfo seg;
    if (!x11) return 0;
    if (im && (im->width != w || im->height != h)) { XShmDetach(x11, &seg); XDestroyImage(im); shmdt(seg.shmaddr); im = NULL; }
    if (!im) {
        int s = DefaultScreen(x11);
        im = XShmCreateImage(x11, DefaultVisual(x11, s), (unsigned)DefaultDepth(x11, s), ZPixmap, NULL, &seg, (unsigned)w, (unsigned)h);
        if (!im) return 0;
        int id = im->bits_per_pixel == 32 ? shmget(IPC_PRIVATE, (size_t)im->bytes_per_line * h, IPC_CREAT | 0600) : -1;
        seg.shmid = id; seg.shmaddr = im->data = id < 0 ? (char *)-1 : shmat(id, NULL, 0); seg.readOnly = False;
        if (id >= 0) { XShmAttach(x11, &seg); XSync(x11, False); shmctl(id, IPC_RMID, NULL); }
        if (seg.shmaddr == (char *)-1) { im->data = NULL; XDestroyImage(im); im = NULL; return 0; }
    }
    if (!XShmGetImage(x11, DefaultRootWindow(x11), im, x, y, AllPlanes)) return 0;
    for (int j = 0; j < h; j++) {
        const u32 *s = (u32 *)(im->data + (size_t)j * im->bytes_per_line); u32 *d = g.now + (size_t)j * w;
        for (int i = 0; i < w; i++) d[i] = s[i] & 0xffffff;
    }
    g.format = TJPF_BGRX;
    add_cursor(x, y, w, h);
    return 1;
}

static u8 *p16(u8 *p, int v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); return p + 2; }
static u8 *p32(u8 *p, u32 v) { p = p16(p, v & 0xffff); return p16(p, v >> 16); }

// The changed parts of one screen, as in app/screen.c: width, height, count, then for each part
// x, y, width, height, length and a JPEG. The size, 0 when nothing changed, or below 0 when there
// is no picture.
int bm_grab(int x, int y, int w, int h, int quality, int whole, u8 *out, int cap) {
    static tjhandle tj; static unsigned char *jpg; static unsigned long jpg_cap;
    if (!tj) tj = tjInitCompress();
    if (!tj || w < 1 || h < 1 || w > 16384 || h > 16384 || !grab_ready(w, h)) return -1;
    if (!(wayland ? cast_picture(x / APART, w, h) : x11_picture(x, y, w, h))) { g.fresh = 1; return -1; }
    if (g.x != x || g.y != y) { g.x = x; g.y = y; g.fresh = 1; }
    if (whole) g.fresh = 1;
    static u8 dirty[256][256];
    int bw = (w + BLOCK - 1) / BLOCK, bh = (h + BLOCK - 1) / BLOCK, count = 0;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        int x0 = bx * BLOCK, n = MIN(BLOCK, w - x0) * 4, y1 = MIN(h, (by + 1) * BLOCK), d = g.fresh;
        for (int j = by * BLOCK; j < y1 && !d; j++) d = memcmp(g.now + (size_t)j * w + x0, g.old + (size_t)j * w + x0, (size_t)n) != 0;
        dirty[by][bx] = (u8)d;
    }
    u8 *p = p16(p16(out, w), h), *count_at = p;
    p += 2;
    for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
        if (!dirty[by][bx]) continue;
        int ex = bx, ey = by + 1;
        while (ex < bw && dirty[by][ex]) ex++;
        for (; ey < bh; ey++) { int all = 1; for (int i = bx; i < ex; i++) all &= dirty[ey][i]; if (!all) break; }
        for (int j = by; j < ey; j++) memset(&dirty[j][bx], 0, (size_t)(ex - bx));
        int rx = bx * BLOCK, ry = by * BLOCK, rw = MIN(w, ex * BLOCK) - rx, rh = MIN(h, ey * BLOCK) - ry;
        unsigned long size = jpg_cap;
        long long room = (long long)cap - (p - out) - 12;
        if (tjCompress2(tj, (unsigned char *)(g.now + (size_t)ry * w + rx), rw, w * 4, rh, g.format, &jpg, &size, TJSAMP_420, quality, TJFLAG_FASTDCT) || (long long)size > room) { g.fresh = 1; return -2; }
        if (size > jpg_cap) jpg_cap = size;
        p = p32(p16(p16(p16(p16(p, rx), ry), rw), rh), (u32)size);
        memcpy(p, jpg, size); p += size;
        count++;
    }
    if (!count) return 0;
    p16(count_at, count);
    memcpy(g.old, g.now, (size_t)w * h * 4);
    g.fresh = 0;
    return (int)(p - out);
}

// ---- mouse and keyboard ----
static u8 held[1024], buttons;
static int wheel_y, wheel_x;

static void tell(const char *method, GVariant *args) {
    if (atomic_load(&may_control)) g_dbus_connection_call(bus, PORTAL, PORTAL_AT, REMOTE, method, args, NULL, 0, -1, NULL, NULL, NULL);
    else g_variant_unref(g_variant_ref_sink(args));
}
static GVariant *nothing(void) { return g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0); }

// Windows' scan codes, 0x100 marking the extended keys, to Linux' key numbers. The plain ones are the same.
static int key_number(int scan) {
    static const u8 far[256] = { [0x1c] = 96, [0x1d] = 97, [0x35] = 98, [0x37] = 99, [0x38] = 100, [0x45] = 69, [0x47] = 102, [0x48] = 103, [0x49] = 104, [0x4b] = 105,
        [0x4d] = 106, [0x4f] = 107, [0x50] = 108, [0x51] = 109, [0x52] = 110, [0x53] = 111, [0x5b] = 125, [0x5c] = 126, [0x5d] = 127 };
    if (scan & 0x100) return far[scan & 0xff];
    if (scan == 0x45) return 119;
    if (scan <= 0x58) return scan;
    if (scan >= 0x64 && scan <= 0x6e) return 183 + scan - 0x64;
    return scan == 0x76 ? 194 : 0;
}
static void send_key(int scan, int down) {
    int k = key_number(scan);
    if (!k) return;
    if (wayland) tell("NotifyKeyboardKeycode", g_variant_new("(o@a{sv}iu)", session ? session : "/", nothing(), k, (u32)(down != 0)));
    else if (x11) { XTestFakeKeyEvent(x11, (unsigned)k + 8, down, 0); XFlush(x11); }
}
void bm_key(int scan, int down) {
    if (scan <= 0 || scan > 0x1ff) return;
    held[scan] = (u8)down;
    send_key(scan, down);
}

static void type_symbol(u32 c) {
    u32 sym = c == '\n' || c == '\r' ? 0xff0d : c == '\t' ? 0xff09 : (c >= 0x20 && c < 0x7f) || (c >= 0xa0 && c < 0x100) ? c : 0x01000000 | c;
    if (c < 0x20 && sym > 0xffff) return;
    if (wayland) {
        for (u32 down = 2; down--;) tell("NotifyKeyboardKeysym", g_variant_new("(o@a{sv}iu)", session ? session : "/", nothing(), (int)sym, down));
        return;
    }
    if (!x11) return;
    // X11 can only press keys, so borrow ones that mean nothing. Taking turns gives programs time to notice.
    static int spare[8], n = -1, turn; static u32 has[8];
    if (n < 0) {
        int lo, hi, per; XDisplayKeycodes(x11, &lo, &hi);
        KeySym *all = XGetKeyboardMapping(x11, (KeyCode)lo, hi - lo + 1, &per);
        n = 0;
        for (int k = hi; all && k >= lo && n < 8; k--) { int empty = 1; for (int i = 0; i < per; i++) empty &= all[(k - lo) * per + i] == NoSymbol; if (empty) spare[n++] = k; }
        if (all) XFree(all);
    }
    int at = 0;
    while (at < n && has[at] != sym) at++;
    if (at == n) {
        if (!n) return;
        at = turn++ % n;
        KeySym two[2] = { sym, sym };
        XChangeKeyboardMapping(x11, spare[at], 2, two, 1); XSync(x11, False);
        has[at] = sym;
        bm_sleep(12);
    }
    XTestFakeKeyEvent(x11, (unsigned)spare[at], True, 0); XTestFakeKeyEvent(x11, (unsigned)spare[at], False, 0); XSync(x11, False);
}
void bm_type(const uint16_t *text, int units) {
    for (int i = 0; i < units; i++) {
        u32 c = text[i];
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < units && text[i + 1] >= 0xdc00 && text[i + 1] < 0xe000) c = 0x10000 + ((c - 0xd800) << 10) + (text[++i] - 0xdc00u);
        type_symbol(c);
    }
}
// Where the pointer goes, in the coordinates that bm_screens gave.
void bm_move(int x, int y) {
    if (!wayland) { if (x11) { XTestFakeMotionEvent(x11, DefaultScreen(x11), x, y, 0); XFlush(x11); } return; }
    int i = x / APART;
    if (i < 0 || i >= atomic_load(&cast_count)) return;
    Cast *c = &casts[i];
    double px = x - i * APART, py = y;
    if (c->logical_w && c->logical_h && c->w && c->h) { px = px * c->logical_w / c->w; py = py * c->logical_h / c->h; }
    tell("NotifyPointerMotionAbsolute", g_variant_new("(o@a{sv}udd)", session, nothing(), c->node, px, py));
}
// 0 left, 1 middle, 2 right, 3 back, 4 forward: the numbers browsers use.
void bm_button(int b, int down) {
    static const int number[] = { 0x110, 0x112, 0x111, 0x113, 0x114 }, x_number[] = { 1, 2, 3, 8, 9 };
    if (b < 0 || b > 4) return;
    if (down) buttons |= (u8)(1 << b); else buttons &= (u8)~(1 << b);
    if (wayland) tell("NotifyPointerButton", g_variant_new("(o@a{sv}iu)", session ? session : "/", nothing(), number[b], (u32)(down != 0)));
    else if (x11) { XTestFakeButtonEvent(x11, (unsigned)x_number[b], down, 0); XFlush(x11); }
}
// Up and right, 120 for one notch. Smaller amounts add up.
static void notches(int *sum, int more, int axis) {
    *sum += more;
    int n = *sum / 120;
    if (!n) return;
    *sum -= n * 120;
    if (n > 20) n = 20;
    if (n < -20) n = -20;
    if (wayland) { tell("NotifyPointerAxisDiscrete", g_variant_new("(o@a{sv}ui)", session ? session : "/", nothing(), (u32)axis, axis ? n : -n)); return; }
    if (!x11) return;
    unsigned b = axis ? (n > 0 ? 7 : 6) : (n > 0 ? 4 : 5);
    for (int i = abs(n); i--;) { XTestFakeButtonEvent(x11, b, True, 0); XTestFakeButtonEvent(x11, b, False, 0); }
    XFlush(x11);
}
void bm_wheel(int dy, int dx) { notches(&wheel_y, dy, 0); notches(&wheel_x, dx, 1); }
// Lets go of everything, so a lost connection never leaves a key stuck.
void bm_let_go(void) {
    for (int i = 1; i < 512; i++) if (held[i]) { held[i] = 0; send_key(i, 0); }
    for (int b = 0; b < 5; b++) if (buttons >> b & 1) bm_button(b, 0);
    wheel_y = wheel_x = 0;
}

// ---- telling the person at this PC ----
// Stands in for Windows' messages between copies. The only one that matters here says that somebody
// started or stopped watching; the name is in the shared block.
int bm_tell(u32 to, u32 what, uint64_t w, uint64_t l) {
    (void)to; (void)w; (void)l;
    if (what != 0x800A || !atomic_load(&SHARED[W_WATCHED])) return 1;
    GDBusConnection *b = session_bus();
    if (!b) return 0;
    char who[300] = "", body[600]; u32 n = atomic_load((_Atomic u32 *)((u8 *)SHARED + 5120));
    memcpy(who, (u8 *)SHARED + 5124, MIN(n, sizeof who - 1));
    if (!g_utf8_validate(who, -1, NULL)) strcpy(who, "someone");
    char *safe = g_markup_escape_text(who, -1);
    snprintf(body, sizeof body, "By %.400s. To stop it, open BloodyMirror and click Disconnect.", safe);
    g_free(safe);
    g_dbus_connection_call(b, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
        g_variant_new("(susssasa{sv}i)", "BloodyMirror", 0u, "bloodymirror", "Your screen is being watched", body, NULL, NULL, -1), NULL, 0, -1, NULL, NULL, NULL);
    return 1;
}
