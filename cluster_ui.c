/* cluster_ui.c - split-screen host app for the QNX Hypervisor 8.0 demo (Pi 4).
 *
 *   LEFT half  : instrument cluster  (SAFETY SIDE)  - speed dial, tach, lamp, NO DATA state
 *   RIGHT half : infotainment panel  (INFOTAINMENT / QM) - FREEZES + red FAILED when the
 *                heartbeat from guest 2 stops for more than 2.5 s. Left half keeps running.
 *
 * INPUTS (UDP, bound on all addresses, sender ignored):
 *   5000  text "163.4 5896\n"  = speed km/h, RPM   (from vehicle_sim, ~20/s)
 *   5001  "H\n"                = heartbeat from guest 2 (1/s)
 *   5002  optional "title|state" (state = PLAYING / PAUSED / AUTO) - overrides the playlist
 *
 * HONEST NOTE: the infotainment CONTENT (song, play state, progress, equalizer) is SIMULATED
 * here on the host from a script. A production system would show a guest-rendered image
 * (shared-memory display / hypervisor virtual display) instead. What is REAL: the two isolated
 * guests and the heartbeat-based failure detection that triggers the freeze.
 *
 * Rendering is pure software into a memory buffer (no GPU). Everything scales with screen height.
 *
 * Build: QNX  -> see build_cluster_ui.bat (links -lscreen -lsocket -lm)
 *        PC   -> cluster_ui_pctest.c includes this file with -DUI_PC -DUI_NO_MAIN
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <math.h>
#include <stdint.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#ifndef UI_PC
#include <screen/screen.h>
#endif
#include "font5x7.h"

#define PORT_DATA 5000
#define PORT_HB   5001
#define PORT_OVR  5002
#define HB_TIMEOUT   2.5   /* s without heartbeat -> infotainment FAILED  */
#define DATA_TIMEOUT 1.0   /* s without data packet -> NO DATA            */
#define FRAME_DT     0.05  /* 20 fps                                       */
#define PI_ 3.14159265358979

/* ---------- colours (0x00RRGGBB internally) ---------- */
#define C_BGL   0x0B0F14u
#define C_HDR   0x14222Eu
#define C_TXT   0xE6EDF3u
#define C_DIM   0x8A97A5u
#define C_TRACK 0x252C36u
#define C_GREEN 0x22C55Eu
#define C_AMBER 0xF59E0Bu
#define C_RED   0xEF4444u
#define C_ORNG  0xFB923Cu
#define C_BGR   0x171229u
#define C_CARD  0x241C3Eu
#define C_PURP  0xA78BFAu

typedef struct { uint32_t *p; int w, h; } Cv;

typedef struct { const char *title, *artist; int dur; uint32_t c1, c2; } Track;
static const Track tracks[] = {
    {"NIGHT DRIVE",        "DEMO ARTIST A", 215, 0x6D28D9u, 0x0EA5E9u},
    {"HIGHWAY LIGHTS",     "DEMO ARTIST B", 187, 0xDB2777u, 0xF59E0Bu},
    {"CITY RAIN",          "DEMO ARTIST C", 242, 0x0F766Eu, 0x1D4ED8u},
    {"SUNRISE BOULEVARD",  "DEMO ARTIST D", 203, 0xEA580Cu, 0xFACC15u},
};
#define NTRACKS ((int)(sizeof tracks / sizeof tracks[0]))

static struct {
    int W, H, hw, rw;
    double u;                    /* scale factor: H / 1080 */
    uint32_t *fb, *rb;           /* full frame, right-panel cache */
    double t_start, last_data, last_hb;
    double speed, rpm;
    int hb_ok, data_ok, hb_prev, data_prev;
    /* simulated media script (advances only while the panel is live) */
    double live_prev, media_t, since_track, since_toggle;
    int track, playing;
    char ovr_title[32]; int ovr_state;       /* -1 = no override */
    unsigned long n_data, n_hb, n_ovr, n_bad, n_frames;
    int swap_rb;
} ui;

/* ---------- logging (stderr; run with > /tmp/cluster_ui.log 2>&1) ---------- */
static double mono_now(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }
static void ui_log(const char *fmt, ...) {
    va_list ap; fprintf(stderr, "[%8.2f] ", mono_now() - ui.t_start);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); fflush(stderr);
}

/* ---------- drawing primitives (all clipped) ---------- */
static int SC(double base) { int v = (int)(base * ui.u + 0.5); return v < 1 ? 1 : v; }
static void rect(Cv *c, int x, int y, int w, int h, uint32_t col) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    for (int j = y0; j < y1; j++) { uint32_t *r = c->p + (size_t)j * c->w; for (int i = x0; i < x1; i++) r[i] = col; }
}
static void disc(Cv *c, int cx, int cy, int r, uint32_t col) {
    if (r < 1) { rect(c, cx, cy, 1, 1, col); return; }
    for (int dy = -r; dy <= r; dy++) { int half = (int)sqrt((double)(r * r - dy * dy)); rect(c, cx - half, cy + dy, 2 * half + 1, 1, col); }
}
static void thick_line(Cv *c, double x0, double y0, double x1, double y1, double th, uint32_t col) {
    double len = hypot(x1 - x0, y1 - y0), step = th * 0.35 < 1.0 ? 1.0 : th * 0.35;
    int n = (int)(len / step) + 1; if (n > 5000) n = 5000;
    for (int i = 0; i <= n; i++) { double t = (double)i / n; disc(c, (int)(x0 + (x1 - x0) * t), (int)(y0 + (y1 - y0) * t), (int)(th / 2 + 0.5), col); }
}
static void arc(Cv *c, int cx, int cy, double R, double a0, double a1, double th, uint32_t col) {
    double len = fabs(a1 - a0) * PI_ / 180.0 * R, step = th * 0.3 < 1.0 ? 1.0 : th * 0.3;
    int n = (int)(len / step) + 1; if (n > 5000) n = 5000;
    for (int i = 0; i <= n; i++) { double a = (a0 + (a1 - a0) * i / n) * PI_ / 180.0; disc(c, (int)(cx + R * cos(a)), (int)(cy + R * sin(a)), (int)(th / 2 + 0.5), col); }
}
static uint32_t lerp(uint32_t a, uint32_t b, double t) {
    uint32_t r = 0; for (int s = 0; s <= 16; s += 8) { double ca = (a >> s) & 255, cb = (b >> s) & 255; r |= (uint32_t)(ca + (cb - ca) * t) << s; } return r;
}
/* text: 5x7 font scaled by integer sc; lowercase shown as uppercase; unknown -> '?' */
static void draw_char(Cv *c, int x, int y, int ch, int sc, uint32_t col) {
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch < 32 || ch > 95) ch = '?';
    for (int cx = 0; cx < 5; cx++) { unsigned char bits = font5x7[ch - 32][cx];
        for (int ry = 0; ry < 7; ry++) if (bits & (1 << ry)) rect(c, x + cx * sc, y + ry * sc, sc, sc, col); }
}
static int text_w(const char *s, int sc) { int n = (int)strlen(s); return n ? n * 6 * sc - sc : 0; }
static void text(Cv *c, int x, int y, const char *s, int sc, uint32_t col) { for (; *s; s++, x += 6 * sc) draw_char(c, x, y, (unsigned char)*s, sc, col); }
static void text_c(Cv *c, int cx, int y, const char *s, int sc, uint32_t col) { text(c, cx - text_w(s, sc) / 2, y, s, sc, col); }
static void text_r(Cv *c, int rx, int y, const char *s, int sc, uint32_t col) { text(c, rx - text_w(s, sc), y, s, sc, col); }

/* ---------- state + packet handling (all take the current time -> testable) ---------- */
static int ui_init(int W, int H, double now) {
    memset(&ui, 0, sizeof ui);
    ui.W = W; ui.H = H; ui.hw = W / 2; ui.rw = W - ui.hw; ui.u = H / 1080.0;
    ui.fb = calloc((size_t)W * H, 4); ui.rb = calloc((size_t)ui.rw * H, 4);
    if (!ui.fb || !ui.rb) return -1;
    ui.t_start = now; ui.last_hb = now; ui.last_data = -1e9;      /* 2.5 s grace for guest 2 at start */
    ui.hb_ok = ui.hb_prev = 1; ui.playing = 1; ui.ovr_state = -1; ui.live_prev = now;
    return 0;
}
static void bad_packet(const char *what, const char *b, int n) {
    ui.n_bad++;
    if (ui.n_bad <= 10 || ui.n_bad % 100 == 0) {
        char s[40]; int k = 0; for (int i = 0; i < n && k < 30; i++) s[k++] = (b[i] >= 32 && b[i] < 127) ? b[i] : '.'; s[k] = 0;
        ui_log("malformed %s packet (#%lu, %d bytes): \"%s\"", what, ui.n_bad, n, s);
    }
}
static void on_data(const char *b, int n, double now) {
    char tmp[128]; char *e1, *e2;
    if (n <= 0 || n >= (int)sizeof tmp) { bad_packet("data", b, n < 0 ? 0 : n); return; }
    memcpy(tmp, b, n); tmp[n] = 0;
    double s = strtod(tmp, &e1);       if (e1 == tmp) { bad_packet("data", b, n); return; }
    double r = strtod(e1, &e2);        if (e2 == e1)  { bad_packet("data", b, n); return; }
    if (!isfinite(s) || !isfinite(r) || fabs(s) > 1e6 || fabs(r) > 1e6) { bad_packet("data", b, n); return; }
    ui.speed = s < 0 ? 0 : (s > 999 ? 999 : s); ui.rpm = r < 0 ? 0 : (r > 99999 ? 99999 : r);
    ui.last_data = now; ui.n_data++;
}
static void on_hb(const char *b, int n, double now) {
    if (n >= 1 && b[0] == 'H') { ui.last_hb = now; ui.n_hb++; } else bad_packet("heartbeat", b, n);
}
static void on_ovr(const char *b, int n, double now) {      /* optional "title|state" */
    char t[64]; (void)now; if (n < 0) n = 0; if (n > 63) n = 63; memcpy(t, b, n); t[n] = 0;
    for (int i = 0; i < n; i++) if (t[i] == '\n' || t[i] == '\r') t[i] = 0;
    char *bar = strchr(t, '|'); char *st = "";
    if (bar) { *bar = 0; st = bar + 1; }
    int k = 0; for (char *p = t; *p && k < 22; p++) if (*p >= 32 && *p < 127) ui.ovr_title[k++] = *p; ui.ovr_title[k] = 0;
    if (!strncasecmp(st, "PLAYING", 7)) ui.ovr_state = 1; else if (!strncasecmp(st, "PAUSED", 6)) ui.ovr_state = 0; else ui.ovr_state = -1;
    if (++ui.n_ovr <= 20) ui_log("override: title=\"%s\" state=%d", ui.ovr_title, ui.ovr_state);
}
static void ui_update(double now) {
    ui.hb_ok = (now - ui.last_hb) <= HB_TIMEOUT;
    ui.data_ok = (now - ui.last_data) <= DATA_TIMEOUT;
    if (ui.hb_ok != ui.hb_prev) { ui_log("heartbeat %s (infotainment panel %s)", ui.hb_ok ? "RESTORED" : "LOST", ui.hb_ok ? "LIVE" : "FROZEN"); ui.hb_prev = ui.hb_ok; }
    if (ui.data_ok != ui.data_prev) { ui_log("vehicle data %s", ui.data_ok ? "OK" : "NO DATA"); ui.data_prev = ui.data_ok; }
}

/* ---------- LEFT half: instrument cluster ---------- */
/* Gauge sweeps 270 deg clockwise from 135 deg (bottom-left) to 405 deg (bottom-right). */
static void gauge(Cv *c, int cx, int cy, int R, int th, double val, double vmax, double tick, int lblEvery,
                  double lblDiv, double redFrom, int lblSc, int active) {
    const double A0 = 135, SW = 270;
    double frac = val / vmax; if (frac < 0) frac = 0; if (frac > 1) frac = 1;
    arc(c, cx, cy, R, A0, A0 + SW, th, C_TRACK);
    if (active && frac > 0) arc(c, cx, cy, R, A0, A0 + SW * frac, th, val >= redFrom ? C_RED : (val >= redFrom * 0.8 ? C_AMBER : C_GREEN));
    arc(c, cx, cy, R + th * 0.5 + th * 0.35, A0 + SW * redFrom / vmax, A0 + SW, th * 0.25, C_RED);   /* red zone mark */
    int n = (int)(vmax / tick + 0.5);
    for (int i = 0; i <= n; i++) {
        double v = i * tick, a = (A0 + SW * v / vmax) * PI_ / 180.0; int major = (i % lblEvery) == 0;
        double r1 = R - th * 0.5 - 4, r2 = r1 - (major ? th * 0.7 : th * 0.35);
        thick_line(c, cx + r1 * cos(a), cy + r1 * sin(a), cx + r2 * cos(a), cy + r2 * sin(a), major ? (th / 7 < 2 ? 2 : th / 7) : (th / 12 < 1 ? 1 : th / 12), C_DIM);
        if (major) { char s[12]; snprintf(s, sizeof s, "%d", (int)(v / lblDiv + 0.5));
            double rl = R + th + 8 + lblSc * 10; text_c(c, (int)(cx + rl * cos(a)), (int)(cy + rl * sin(a)) - lblSc * 7 / 2, s, lblSc, C_TXT); }
    }
    double a = (A0 + SW * (active ? frac : 0)) * PI_ / 180.0, rn = R - th * 0.5 - th * 0.8;
    uint32_t nc = active ? C_ORNG : C_DIM;
    thick_line(c, cx - 0.12 * rn * cos(a), cy - 0.12 * rn * sin(a), cx + rn * cos(a), cy + rn * sin(a), th / 3 < 3 ? 3 : th / 3, nc);
    disc(c, cx, cy, (int)(th * 0.7), C_BGL); disc(c, cx, cy, (int)(th * 0.45), nc);
}

static void render_left(Cv *c, double now) {
    int H = ui.H, hw = ui.hw, SM = SC(4), LG = SC(7), XL = SC(12), blink = ((int)(now * 2)) & 1;
    rect(c, 0, 0, hw, H, C_BGL);
    int hh = (int)(0.09 * H); rect(c, 0, 0, hw, hh, C_HDR);
    text(c, (int)(0.03 * hw), (hh - 7 * LG) / 2, "SAFETY SIDE", LG, C_TXT);
    text_r(c, hw - (int)(0.03 * hw), (hh - 7 * SC(3)) / 2, "INSTRUMENT CLUSTER", SC(3), C_DIM);
    int cx = hw / 2, active = ui.data_ok; char s[32];
    /* speed dial */
    int R1 = (int)(0.225 * H), th1 = (int)(0.02 * H) < 4 ? 4 : (int)(0.02 * H), cy1 = (int)(0.42 * H);
    gauge(c, cx, cy1, R1, th1, ui.speed, 240, 20, 2, 1, 200, SM, active);
    if (active) { snprintf(s, sizeof s, "%d", (int)(ui.speed + 0.5)); int w = text_w(s, XL), ty = cy1 + (int)(0.3 * R1);
        rect(c, cx - w / 2 - 10, ty - 6, w + 20, 7 * XL + 12, C_BGL); text_c(c, cx, ty, s, XL, C_TXT);
        text_c(c, cx, ty + 7 * XL + 10, "KM/H", SM, C_DIM); }
    else { int ty = cy1 + (int)(0.3 * R1); rect(c, cx - 8 * LG * 3 / 2 - 10, ty - 6, 8 * LG * 3 + 20, 7 * LG + 12, C_BGL);
        text_c(c, cx, ty, "NO DATA", LG, C_AMBER); }
    /* tach */
    int R2 = (int)(0.11 * H), th2 = (int)(0.0165 * H) < 3 ? 3 : (int)(0.0165 * H), cy2 = (int)(0.80 * H);
    gauge(c, cx, cy2, R2, th2, ui.rpm, 8000, 500, 2, 1000, 6500, SC(3), active);
    int ty2 = cy2 + (int)(0.3 * R2);
    rect(c, cx - 3 * 6 * SM, ty2 - 4, 6 * 6 * SM, 7 * SM * 2 + 18, C_BGL);
    if (active) { snprintf(s, sizeof s, "%d", (int)(ui.rpm + 0.5)); text_c(c, cx, ty2, s, SM, C_TXT); text_c(c, cx, ty2 + 7 * SM + 6, "RPM", SM, C_DIM); }
    else text_c(c, cx, ty2, "--", SM, C_AMBER);
    /* infotainment lamp (driven by the REAL heartbeat from guest 2) */
    int ly = (int)(0.94 * H); rect(c, 0, ly, hw, H - ly, C_HDR);
    uint32_t lc = ui.hb_ok ? C_GREEN : (blink ? C_RED : 0x7F1D1Du);
    disc(c, (int)(0.06 * hw), ly + (H - ly) / 2, (int)(0.018 * H) < 4 ? 4 : (int)(0.018 * H), lc);
    text(c, (int)(0.10 * hw), ly + (H - ly - 7 * SM) / 2, "INFOTAINMENT:", SM, C_TXT);
    text(c, (int)(0.10 * hw) + 14 * 6 * SM, ly + (H - ly - 7 * SM) / 2, ui.hb_ok ? "OK" : "FAILED", SM, ui.hb_ok ? C_GREEN : C_RED);
}

/* ---------- RIGHT half: SIMULATED infotainment (rendered into the cache ui.rb) ---------- */
static void render_right(double now) {
    Cv c = { ui.rb, ui.rw, ui.H }; int rw = ui.rw, H = ui.H, SM = SC(4), LG = SC(7);
    double dt = now - ui.live_prev; if (dt < 0) dt = 0; if (dt > 0.25) dt = 0.25; ui.live_prev = now;
    int playing = ui.ovr_state >= 0 ? ui.ovr_state : ui.playing;
    /* scripted playlist: toggle play/pause (7 s / 3 s), next track every 17 s of live time */
    ui.since_track += dt; ui.since_toggle += dt; if (ui.playing) ui.media_t += dt;
    if (ui.since_toggle >= (ui.playing ? 7.0 : 3.0)) { ui.playing = !ui.playing; ui.since_toggle = 0; }
    if (ui.since_track >= 17.0) { ui.track = (ui.track + 1) % NTRACKS; ui.since_track = 0; ui.media_t = 0; }
    const Track *tk = &tracks[ui.track]; const char *title = ui.ovr_title[0] ? ui.ovr_title : tk->title;
    double frac = ui.media_t / 12.0; if (frac > 1) frac = 1;       /* sped-up position so the bar is meaningful */
    rect(&c, 0, 0, rw, H, C_BGR);
    int hh = (int)(0.09 * H); rect(&c, 0, 0, rw, hh, 0x241A44u);
    text(&c, (int)(0.03 * rw), (hh - 7 * LG) / 2, "INFOTAINMENT / QM", LG, C_TXT);
    text_c(&c, rw / 2, hh + (int)(0.012 * H), "SIMULATED CONTENT - RENDERED ON HOST", SC(2), C_DIM);
    int cx = rw / 2, art = (int)(0.26 * H), ay = (int)(0.13 * H), ax = cx - art / 2;
    for (int y = 0; y < art; y++) rect(&c, ax, ay + y, art, 1, lerp(tk->c1, tk->c2, (double)y / art));
    disc(&c, ax + art * 40 / 100, ay + art * 66 / 100, art / 9, 0xFFFFFFu);              /* music note */
    rect(&c, ax + art * 40 / 100 + art / 9 - art / 40, ay + art * 24 / 100, art / 20, art * 42 / 100 + 1, 0xFFFFFFu);
    thick_line(&c, ax + art * 40 / 100 + art / 9, ay + art * 24 / 100, ax + art * 66 / 100, ay + art * 38 / 100, art / 20.0, 0xFFFFFFu);
    int ty = (int)(0.40 * H);
    text_c(&c, cx, ty, title, LG, C_TXT); text_c(&c, cx, (int)(0.47 * H), tk->artist, SM, C_DIM);
    int py = (int)(0.53 * H), ph = 7 * LG; const char *ps = playing ? "PLAYING" : "PAUSED"; uint32_t pc = playing ? C_GREEN : C_AMBER;
    int tw = text_w(ps, LG), x0 = cx - (tw + ph + 20) / 2;
    if (playing) for (int i = 0; i < ph; i++) rect(&c, x0, py + i, (int)((1.0 - fabs(2.0 * i / ph - 1.0)) * ph) + 1, 1, pc);   /* play triangle */
    else { rect(&c, x0, py, ph / 3, ph, pc); rect(&c, x0 + ph * 2 / 3, py, ph / 3, ph, pc); }                                    /* pause bars */
    text(&c, x0 + ph + 20, py, ps, LG, pc);
    int bx = (int)(0.08 * rw), bw = rw - 2 * bx, by = (int)(0.62 * H), bh = (int)(0.012 * H) < 4 ? 4 : (int)(0.012 * H);
    rect(&c, bx, by, bw, bh, C_CARD); rect(&c, bx, by, (int)(bw * frac), bh, C_PURP);
    char s[48]; int pos = (int)(frac * tk->dur);
    snprintf(s, sizeof s, "%02d:%02d / %02d:%02d", pos / 60, pos % 60, tk->dur / 60, tk->dur % 60); text_c(&c, cx, by + bh + (int)(0.015 * H), s, SM, C_DIM);
    int nb = 14, ew = (int)(0.8 * rw), bwid = ew / (nb * 3 / 2), ey = (int)(0.80 * H), emax = (int)(0.08 * H);   /* equalizer */
    for (int i = 0; i < nb; i++) { double h = playing ? 0.25 + 0.75 * fabs(sin(ui.media_t * (3.0 + i * 0.7) + i)) : 0.12;
        int hh2 = (int)(emax * h); rect(&c, cx - ew / 2 + i * bwid * 3 / 2, ey - hh2, bwid, hh2, lerp(C_PURP, 0x38BDF8u, (double)i / nb)); }
}

/* ---------- compose a full frame ---------- */
static void ui_render(double now) {
    ui_update(now);
    Cv f = { ui.fb, ui.W, ui.H };
    if (ui.hb_ok) render_right(now);              /* FROZEN when !hb_ok: ui.rb is simply not redrawn */
    render_left(&f, now);
    for (int y = 0; y < ui.H; y++) memcpy(ui.fb + (size_t)y * ui.W + ui.hw, ui.rb + (size_t)y * ui.rw, (size_t)ui.rw * 4);
    if (!ui.hb_ok) {                              /* dim + red tint the frozen frame, then the FAILED banner */
        for (int y = 0; y < ui.H; y++) { uint32_t *r = ui.fb + (size_t)y * ui.W + ui.hw; for (int x = 0; x < ui.rw; x++) r[x] = ((r[x] >> 1) & 0x7F7F7Fu) + 0x400000u; }
        int cx = ui.hw + ui.rw / 2, y0 = (int)(0.36 * ui.H), hh = (int)(0.28 * ui.H), blink = ((int)(now * 2)) & 1;
        uint32_t bc = blink ? 0xC01818u : 0x8A1010u, SM = SC(4), XL = SC(14);
        rect(&f, ui.hw + (int)(0.03 * ui.rw), y0, (int)(0.94 * ui.rw), hh, bc);
        rect(&f, ui.hw + (int)(0.03 * ui.rw), y0, (int)(0.94 * ui.rw), SC(5), 0xFFFFFFu); rect(&f, ui.hw + (int)(0.03 * ui.rw), y0 + hh - SC(5), (int)(0.94 * ui.rw), SC(5), 0xFFFFFFu);
        text_c(&f, cx, y0 + (int)(0.03 * ui.H), "FAILED", XL, 0xFFFFFFu);
        char s[64]; snprintf(s, sizeof s, "NO HEARTBEAT FROM GUEST 2 FOR %d S", (int)(now - ui.last_hb));
        text_c(&f, cx, y0 + (int)(0.03 * ui.H) + 7 * XL + SC(16), s, SM, 0xFFFFFFu);
        text_c(&f, cx, y0 + (int)(0.03 * ui.H) + 7 * XL + SC(16) + 7 * SM + SC(12), "PANEL FROZEN - CLUSTER UNAFFECTED", SM, 0xFFE4E4u);
    }
    rect(&f, ui.hw - 2, 0, 4, ui.H, 0xFFFFFFu);   /* divider */
    ui.n_frames++;
}

#ifndef UI_NO_MAIN
/* ---------- QNX Screen output + UDP main loop ---------- */
static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }
static int udp_bind(int port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0); if (fd < 0) return -1;
    int one = 1; setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons((unsigned short)port);
    if (bind(fd, (struct sockaddr *)&a, sizeof a) < 0) { close(fd); return -1; }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); return fd;
}
static void drain(int fd, int kind, double now) {
    char b[512];
    for (int i = 0; i < 200; i++) { ssize_t n = recvfrom(fd, b, sizeof b, 0, NULL, NULL); if (n < 0) break;
        if (kind == 0) on_data(b, (int)n, now); else if (kind == 1) on_hb(b, (int)n, now); else on_ovr(b, (int)n, now); }
}
int main(int argc, char **argv) {
    int rq_w = 0, rq_h = 0, nbuf = 2, swap = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-s")) swap = 1;
        else if (!strcmp(argv[i], "-w") && i + 1 < argc) rq_w = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-h") && i + 1 < argc) rq_h = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc) nbuf = atoi(argv[++i]);
        else { fprintf(stderr, "usage: cluster_ui [-s] [-w W -h H] [-b 1|2]\n"); return 2; }
    }
    double t0 = mono_now(); ui.t_start = t0;
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGPIPE, SIG_IGN);
    int fd[3] = { udp_bind(PORT_DATA), udp_bind(PORT_HB), udp_bind(PORT_OVR) };
    if (fd[0] < 0 || fd[1] < 0) { ui_log("cannot bind UDP %d/%d (is gauge_host still running? slay gauge_host)", PORT_DATA, PORT_HB); return 1; }
    if (fd[2] < 0) ui_log("port %d not available (override disabled)", PORT_OVR);
    if (nbuf < 1 || nbuf > 2) nbuf = 2;

    /* ---- Screen section: every call below is also used, in the same way, by the PROVEN
     *      cluster_ui_test.c (C1). Only change it together with that file. ---- */
    screen_context_t ctx = NULL; screen_window_t win = NULL; screen_display_t disps[8]; screen_buffer_t bufs[2];
    void *ptr[2] = { NULL, NULL }; int stride[2] = { 0, 0 }, bs[2] = { 0, 0 };
    int w = rq_w, h = rq_h, i, rc;
    /* 1. context = our connection to the 'screen' graphics server (flag 0 as in C1) */
    if (screen_create_context(&ctx, 0)) { ui_log("screen_create_context failed errno=%d (is 'screen' running?)", errno); return 1; }
    /* 2. size: from -w/-h if both given, else from the DISPLAY (first display with a size) */
    if (w <= 0 || h <= 0) {
        w = h = 0; memset(disps, 0, sizeof disps);
        if (screen_get_context_property_pv(ctx, SCREEN_PROPERTY_DISPLAYS, (void **)disps)) ui_log("get DISPLAYS failed errno=%d", errno);
        for (i = 0; i < 8; i++) {
            int dsz[2] = { 0, 0 };
            if (!disps[i]) continue;
            if (screen_get_display_property_iv(disps[i], SCREEN_PROPERTY_SIZE, dsz)) continue;
            ui_log("display[%d] size %dx%d", i, dsz[0], dsz[1]);
            if (w == 0 && dsz[0] > 0 && dsz[1] > 0) { w = dsz[0]; h = dsz[1]; }
        }
        if (w <= 0 || h <= 0) { w = 1280; h = 720; ui_log("no display size found, using %dx%d", w, h); }
    }
    ui_log("requested window %dx%d swap=%d", w, h, swap);
    /* 3. window: RGBA8888, usage WRITE (retry WRITE|NATIVE), buffer size = size = display, at 0,0 */
    if (screen_create_window(&win, ctx)) { ui_log("screen_create_window failed errno=%d", errno); return 1; }
    {
        int fmt = SCREEN_FORMAT_RGBA8888, usage = SCREEN_USAGE_WRITE, sz[2] = { w, h }, pos[2] = { 0, 0 };
        if (screen_set_window_property_iv(win, SCREEN_PROPERTY_FORMAT, &fmt)) ui_log("set FORMAT failed errno=%d", errno);
        if (screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage)) ui_log("set USAGE failed errno=%d", errno);
        if (screen_set_window_property_iv(win, SCREEN_PROPERTY_BUFFER_SIZE, sz)) ui_log("set BUFFER_SIZE failed errno=%d", errno);
        if (screen_set_window_property_iv(win, SCREEN_PROPERTY_SIZE, sz)) ui_log("set SIZE failed errno=%d", errno);
        if (screen_set_window_property_iv(win, SCREEN_PROPERTY_POSITION, pos)) ui_log("set POSITION failed errno=%d", errno);
        rc = screen_create_window_buffers(win, nbuf);
        if (rc) {
            ui_log("create_window_buffers(WRITE) failed errno=%d - retrying with WRITE|NATIVE", errno);
            usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
            screen_set_window_property_iv(win, SCREEN_PROPERTY_USAGE, &usage);
            rc = screen_create_window_buffers(win, nbuf);
        }
        if (rc) { ui_log("screen_create_window_buffers failed errno=%d", errno); return 1; }
    }
    /* 4. buffers: pixel pointer + stride (bytes -> pixels = /4) + real size */
    if (screen_get_window_property_pv(win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)bufs)) { ui_log("get RENDER_BUFFERS failed errno=%d", errno); return 1; }
    for (i = 0; i < nbuf; i++) {
        if (screen_get_buffer_property_pv(bufs[i], SCREEN_PROPERTY_POINTER, &ptr[i]) ||
            screen_get_buffer_property_iv(bufs[i], SCREEN_PROPERTY_STRIDE, &stride[i]) || !ptr[i] || stride[i] < 4) {
            ui_log("get buffer POINTER/STRIDE failed errno=%d", errno); return 1; }
    }
    bs[0] = w; bs[1] = h;
    if (screen_get_buffer_property_iv(bufs[0], SCREEN_PROPERTY_BUFFER_SIZE, bs)) ui_log("get BUFFER_SIZE failed, using %dx%d", w, h);
    if (bs[0] <= 0 || bs[1] <= 0) { ui_log("bad buffer size"); return 1; }
    if (ui_init(bs[0], bs[1], mono_now())) { ui_log("out of memory"); return 1; }
    ui.swap_rb = swap; ui.t_start = t0;
    ui_log("cluster_ui start: %dx%d stride=%d bytes buffers=%d swap=%d", ui.W, ui.H, stride[0], nbuf, swap);
    double next = mono_now(), stat = next + 10; unsigned long f0 = 0, n_post_err = 0; int cur = 0;
    while (!g_stop) {
        double now = mono_now(), wait = next - now; if (wait < 0) wait = 0;
        fd_set rf; FD_ZERO(&rf); int mx = 0; for (i = 0; i < 3; i++) if (fd[i] >= 0) { FD_SET(fd[i], &rf); if (fd[i] > mx) mx = fd[i]; }
        struct timeval tv; tv.tv_sec = 0; tv.tv_usec = (suseconds_t)(wait * 1e6);
        int r = select(mx + 1, &rf, NULL, NULL, &tv); now = mono_now();
        if (r > 0) for (i = 0; i < 3; i++) if (fd[i] >= 0 && FD_ISSET(fd[i], &rf)) drain(fd[i], i, now);
        if (now >= next) {
            ui_render(now);
            int idx = cur % nbuf; cur++;
            int spx = stride[idx] / 4;                       /* stride in PIXELS, as in C1 */
            for (int y = 0; y < ui.H; y++) {
                uint32_t *d = (uint32_t *)ptr[idx] + (size_t)y * spx, *sp = ui.fb + (size_t)y * ui.W;
                if (!swap) for (int x = 0; x < ui.W; x++) d[x] = 0xFF000000u | (sp[x] & 0x00FFFFFFu);      /* alpha MUST be 0xFF */
                else for (int x = 0; x < ui.W; x++) { uint32_t p = sp[x]; d[x] = 0xFF000000u | ((p & 255) << 16) | (p & 0xFF00) | ((p >> 16) & 255); }
            }
            int prect[4] = { 0, 0, ui.W, ui.H };
            if (screen_post_window(win, bufs[idx], 1, prect, 0)) { if (++n_post_err <= 5) ui_log("screen_post_window failed errno=%d", errno); }
            next = now + FRAME_DT; if (next < mono_now()) next = mono_now();
        }
        if (now >= stat) { ui_log("stats: fps=%.1f data=%lu hb=%lu ovr=%lu bad=%lu posterr=%lu hb_ok=%d data_ok=%d", (ui.n_frames - f0) / 10.0, ui.n_data, ui.n_hb, ui.n_ovr, ui.n_bad, n_post_err, ui.hb_ok, ui.data_ok); f0 = ui.n_frames; stat = now + 10; }
    }
    ui_log("stopping");
    screen_destroy_window(win); screen_destroy_context(ctx);
    return 0;
}
#endif
