/* aa_screen.c - AA HUD Wide View 1.2.0: the speed camera warning the navigation app draws on Android Auto's screen, read from the
 * centre display, as CarPlay HUD Wide View reads it from CarPlay's (v2/screencam.h, the same finder).
 *
 * Android Auto's video goes to nbt-aad (not to Connectivity as CarPlay's): the phone sends a keyframe only when the picture's focus
 * comes back, so it cannot be decoded a picture a second the way CarPlay's keyframes are. Instead the composed display 0 is read back
 * (QNX libscreen, screen_read_display: the picture the driver sees, iDrive and Android Auto together), once a second while an Android
 * Auto session runs, in a thread of its own at a low priority:
 *   BGRA (display 0, 1280 x 480 on the unit) -> full-range BT.601 I420 -> sc_find -> /dev/shmem/aahud-screencam
 *   ("scam1 <seq> <ms> <n> [<limit> <dist> <x> <y> <w> <err> <kind> <avg>]...", the line rgwide.cpp's fillScreenCam reads)
 * libscreen's property ids are QNX 6.5.0 SP1's (the unit's: e.g. STRIDE 44, SIZE 40), looked up at run time with dlopen.
 *
 * Pictures for working out Android Auto's warnings, lanes and next turn (the readers are CarPlay's so far), into
 * /dev/shmem/aahud-screen.yuv (24 MB, then from the start again; the installer app's log fetch takes it): each picture a 32-byte line
 * "AAS1 <w> <h> <ms> <why>" (spaces to 31, then '\n') and its I420 bytes. Kept: the 2 pictures before a warning read, those while it
 * shows and 2 after; a picture with much red that gives no warning (an unread warning), at most one in 3 s; one every 30 s. Switch
 * screen_probe (AA menu folder): besides those, a half-size picture (2x2 averaged, its own w and h in its line) every 5 s.
 * 1.1.15: it used to be every picture at full size, 0.9 MB each: the two files held 50 s of a drive and the log fetch brought the
 * last few seconds (car, 12/31). Now about 10 minutes. And while an iDrive screen is over Android Auto nothing is read or searched.
 *
 * Off: switch scam_off. Log lines "scam: ..." in the AA log (rg_log_line).
 */
#include "aa_to_rg.h" /* -> aa_nav.h: stdint, memcpy / memset; snprintf */
#include "screencam.h"

extern void *dlsym(void *, const char *);
extern void *dlopen(const char *, int);
extern int open(const char *, int, ...);
extern long write(int, const void *, unsigned long);
extern long read(int, void *, unsigned long);
extern long lseek(int, long, int);
extern int close(int);
extern int chmod(const char *, unsigned);
extern int rename(const char *, const char *);
extern int usleep(unsigned);
extern void *malloc(unsigned long);
extern int pthread_create(int *, const void *, void *(*)(void *), void *);
struct aas_ts { long sec, nsec; };
extern int clock_gettime(int, struct aas_ts *);
extern int rg_file_read(const char *path, char *buf, unsigned cap);
extern void rg_log_line(const char *s);
extern int rg_lower_priority(int max);
extern int aaw_route_active(void);  /* 1.1.13: route guidance on now? */
extern int rgw_gear(void);          /* 1.1.13: raw last gear byte (2 = R); from rgwide.cpp in the same .so */

#ifndef AAS_CFG
#define AAS_CFG "/var/opt/hmi/data/rw/aahudmenu/"
#endif
#define AAS_RESULT "/dev/shmem/aahud-screencam"
#ifndef AAS_REC
#define AAS_REC "/dev/shmem/aahud-screen.yuv"
#endif
#ifndef AAS_REC_OLD
#define AAS_REC_OLD "/dev/shmem/aahud-screen.yuv.old"  /* 1.1.14: the second of two files written in turn (1.1.12 renamed the full one here,
                                                         but rename() fails on QNX /dev/shmem: the file was emptied instead). The log fetch
                                                         joins both by their first picture's time. */
#endif
#ifndef AAS_GCTX
#define AAS_GCTX "/dev/shmem/nbt-aad-gctx"
#endif  /* 1.1.14: NBT-AAD's iDrive app writes "vc <visibleContext>" here; 50002 = its state 13 = Android Auto on screen */
#define AAS_AA_VC 50002
#define AAS_RX_MS 5000u  /* 1.1.14: no message from the phone this long = the session is over (SSL_free does not always come) */
#ifndef AAS_REC_CAP
#define AAS_REC_CAP (24u << 20)
#endif
#define AAS_RING 2
#ifndef AAS_O_NEW
#define AAS_O_NEW 0x301     /* QNX: O_WRONLY | O_CREAT | O_TRUNC */
#define AAS_O_APPEND 0x109  /* QNX: O_WRONLY | O_CREAT | O_APPEND */
#endif

/* ---- libscreen (QNX 6.5.0 SP1) ------------------------------------------------------------------------------------------------- */
enum {
  S_DISPLAY_MANAGER_CONTEXT = 1 << 3,
  S_PROP_BUFFER_PIXELS = 5, S_PROP_FORMAT = 14, S_PROP_POINTER = 34, S_PROP_RENDER_BUFFERS = 37, S_PROP_SIZE = 40,
  S_PROP_STRIDE = 44, S_PROP_USAGE = 48, S_PROP_DISPLAY_COUNT = 59, S_PROP_DISPLAYS = 60,
  S_FORMAT_RGBA8888 = 8, S_FORMAT_RGBX8888 = 9, S_USAGE_READ = 1 << 1, S_USAGE_HW_NATIVE = 1 << 3
};
static struct {
  int (*create_context)(void **, int);
  int (*ctx_iv)(void *, int, int *);
  int (*ctx_pv)(void *, int, void **);
  int (*disp_iv)(void *, int, int *);
  int (*create_pixmap)(void **, void *);
  int (*pix_set_iv)(void *, int, const int *);
  int (*create_pixmap_buffer)(void *);
  int (*pix_pv)(void *, int, void **);
  int (*read_display)(void *, void *, int, const int *, int);
  int (*buf_pv)(void *, int, void **);
  int (*buf_iv)(void *, int, int *);
} S;
static void *g_ctx, *g_disp, *g_buf;
static int g_w, g_h, g_stride;

static int scr_load(void) {
  const char *libs[2] = { "libscreen.so.1", "libscreen.so" };
  void *h = 0;
  for (int i = 0; i < 2 && !h; i++)
    h = dlopen(libs[i], 2);
  if (!h)
    return 0;
  S.create_context = (int (*)(void **, int))dlsym(h, "screen_create_context");
  S.ctx_iv = (int (*)(void *, int, int *))dlsym(h, "screen_get_context_property_iv");
  S.ctx_pv = (int (*)(void *, int, void **))dlsym(h, "screen_get_context_property_pv");
  S.disp_iv = (int (*)(void *, int, int *))dlsym(h, "screen_get_display_property_iv");
  S.create_pixmap = (int (*)(void **, void *))dlsym(h, "screen_create_pixmap");
  S.pix_set_iv = (int (*)(void *, int, const int *))dlsym(h, "screen_set_pixmap_property_iv");
  S.create_pixmap_buffer = (int (*)(void *))dlsym(h, "screen_create_pixmap_buffer");
  S.pix_pv = (int (*)(void *, int, void **))dlsym(h, "screen_get_pixmap_property_pv");
  S.read_display = (int (*)(void *, void *, int, const int *, int))dlsym(h, "screen_read_display");
  S.buf_pv = (int (*)(void *, int, void **))dlsym(h, "screen_get_buffer_property_pv");
  S.buf_iv = (int (*)(void *, int, int *))dlsym(h, "screen_get_buffer_property_iv");
  return S.create_context && S.ctx_iv && S.ctx_pv && S.disp_iv && S.create_pixmap && S.pix_set_iv && S.create_pixmap_buffer && S.pix_pv &&
         S.read_display && S.buf_pv && S.buf_iv;
}

/* the context, display 0 and one readback pixmap the display's size: 0 when any step fails (the log says which) */
static int scr_open(char *why, unsigned cap) {
  void **disps;
  int n = 0, size[2] = { 0, 0 }, fmt = S_FORMAT_RGBA8888, use = S_USAGE_READ | S_USAGE_HW_NATIVE, bsize[2] = { 0, 0 }, bfmt = 0;
  void *pix = 0;
  if (S.create_context(&g_ctx, S_DISPLAY_MANAGER_CONTEXT) != 0) { snprintf(why, cap, "context"); return 0; }
  if (S.ctx_iv(g_ctx, S_PROP_DISPLAY_COUNT, &n) != 0 || n < 1) { snprintf(why, cap, "display count %d", n); return 0; }
  disps = (void **)malloc((unsigned long)n * sizeof(void *));  /* one entry per display (a fixed array could be overrun) */
  if (!disps) { snprintf(why, cap, "no memory"); return 0; }
  disps[0] = 0;
  if (S.ctx_pv(g_ctx, S_PROP_DISPLAYS, disps) != 0 || !disps[0]) { snprintf(why, cap, "displays"); return 0; }
  g_disp = disps[0];  /* the handles stay valid with the context; the array is kept (a few bytes, once) */
  if (S.disp_iv(g_disp, S_PROP_SIZE, size) != 0 || size[0] < 64 || size[1] < 64 || size[0] > SC_MAXW || size[1] > SC_MAXH) {
    snprintf(why, cap, "display size %dx%d", size[0], size[1]);
    return 0;
  }
  if (S.create_pixmap(&pix, g_ctx) != 0 || S.pix_set_iv(pix, S_PROP_FORMAT, &fmt) != 0 || S.pix_set_iv(pix, S_PROP_USAGE, &use) != 0 ||
      S.pix_set_iv(pix, S_PROP_BUFFER_PIXELS, size) != 0 || S.create_pixmap_buffer(pix) != 0 ||
      S.pix_pv(pix, S_PROP_RENDER_BUFFERS, &g_buf) != 0 || !g_buf) {
    snprintf(why, cap, "pixmap");
    return 0;
  }
  if (S.buf_iv(g_buf, S_PROP_STRIDE, &g_stride) != 0 || S.buf_iv(g_buf, S_PROP_FORMAT, &bfmt) != 0 ||
      S.buf_iv(g_buf, S_PROP_BUFFER_PIXELS, bsize) != 0 || bsize[0] != size[0] || bsize[1] != size[1] || g_stride < size[0] * 4 ||
      (bfmt != S_FORMAT_RGBA8888 && bfmt != S_FORMAT_RGBX8888)) {
    snprintf(why, cap, "buffer %dx%d stride %d format %d", bsize[0], bsize[1], g_stride, bfmt);
    return 0;
  }
  g_w = size[0] & ~1;
  g_h = size[1] & ~1;
  return 1;
}

/* ---- the picture ---------------------------------------------------------------------------------------------------------------- */
static sc_u8 *g_y, *g_u, *g_v;  /* the current picture, I420 full range */
static sc_u8 *g_ring[AAS_RING]; /* the last pictures with no warning (I420, g_w x g_h) */
static unsigned g_ringMs[AAS_RING], g_ringN, g_ringH;
static struct sc_work *g_work;

/* BGRA (memory order B, G, R, A) -> I420, full-range BT.601 (as the iPhone's and Android's video): chroma from the 2 x 2 average */
static void to_i420(const sc_u8 *src) {
  const int w = g_w, h = g_h, cw = w >> 1;
  for (int y = 0; y < h; y += 2) {
    const sc_u8 *r0 = src + (long)y * g_stride, *r1 = r0 + g_stride;
    sc_u8 *y0 = g_y + (long)y * w, *y1 = y0 + w, *u = g_u + (long)(y >> 1) * cw, *v = g_v + (long)(y >> 1) * cw;
    for (int x = 0; x < w; x += 2) {
      int sr = 0, sg = 0, sb = 0;
      const sc_u8 *p[4] = { r0 + x * 4, r0 + x * 4 + 4, r1 + x * 4, r1 + x * 4 + 4 };
      sc_u8 *q[4] = { y0 + x, y0 + x + 1, y1 + x, y1 + x + 1 };
      for (int k = 0; k < 4; k++) {
        int b = p[k][0], g = p[k][1], r = p[k][2];
        *q[k] = (sc_u8)((77 * r + 150 * g + 29 * b + 128) >> 8);
        sr += r, sg += g, sb += b;
      }
      int cb = 128 + ((-43 * sr - 85 * sg + 128 * sb + 512) >> 10), cr = 128 + ((128 * sr - 107 * sg - 21 * sb + 512) >> 10);
      u[x >> 1] = (sc_u8)(cb < 0 ? 0 : cb > 255 ? 255 : cb);
      v[x >> 1] = (sc_u8)(cr < 0 ? 0 : cr > 255 ? 255 : cr);
    }
  }
}

/* red (the warning's colour in every app so far: Cr >= 190, Cb <= 135, as sc_find's mask) chroma pixels, counted to 1000 */
static int red_count(void) {
  const int n = (g_w >> 1) * (g_h >> 1);
  int c = 0;
  for (int i = 0; i < n && c < 1000; i += 2)
    c += g_v[i] >= 190 && g_u[i] <= 135;
  return c;
}

/* ms milliseconds, in steps under a second: usleep may refuse 1,000,000 us or more (EINVAL, POSIX) and return at once */
static void sleep_ms(unsigned ms) {
  for (; ms >= 500u; ms -= 500u)
    usleep(500000u);
  if (ms)
    usleep(ms * 1000u);
}

static unsigned now_ms(void) {
  struct aas_ts t;
  if (clock_gettime(2 /* CLOCK_MONOTONIC on QNX */, &t))
    return 0;
  return (unsigned)t.sec * 1000u + ((unsigned)t.nsec >> 20);  /* ~ms within the second: no divide (no EABI helper) */
}

static int sw_on(const char *name) {
  char p[160], b[4];
  snprintf(p, sizeof p, "%s%s", AAS_CFG, name);
  return rg_file_read(p, b, sizeof b) >= 0;
}

static void put_result(const char *s) {
  static int made;
  int fd = open(AAS_RESULT, 0x301 /* O_WRONLY | O_CREAT | O_TRUNC */, 0666);
  if (fd < 0)
    return;
  unsigned long n = 0;
  while (s[n])
    n++;
  write(fd, s, n);
  close(fd);
  if (!made) {
    made = 1;
    chmod(AAS_RESULT, 0666);
  }
}

/* ---- the recording ------------------------------------------------------------------------------------------------------------- */
static int g_rec = -1;
static unsigned g_recLen;
static int g_recIdx = -1;  /* 1.1.14: which of the two files is written now */
static const char *const g_recPath[2] = {AAS_REC, AAS_REC_OLD};
static long file_size(const char *path) {  /* -1 = none */
  int fd = open(path, 0);
  if (fd < 0)
    return -1;
  long n = lseek(fd, 0, 2);
  close(fd);
  return n;
}
static void rec_put_size(const sc_u8 *y, int w, int h, unsigned ms, const char *why) {
  const unsigned pic = (unsigned)w * (unsigned)h * 3u / 2u;
  if (g_rec >= 0 && g_recLen + pic + 32u > AAS_REC_CAP) {
    /* 1.1.14: full: go on in the other file (emptied); this one stays for the log fetch until the other is full in turn */
    close(g_rec);
    g_rec = -1;
    g_recIdx ^= 1;
    g_rec = open(g_recPath[g_recIdx], AAS_O_NEW, 0666);  /* write, create, empty */
    g_recLen = 0;
    if (g_rec < 0)
      return;
    chmod(g_recPath[g_recIdx], 0666);
  }
  if (g_rec < 0) {
    /* first picture of this process: go on in the smaller of the two (the other holds the earlier pictures), appending,
       so a restart of nbt-aad keeps what was recorded */
    long a = file_size(AAS_REC), b = file_size(AAS_REC_OLD);
    g_recIdx = (a < 0 || (b >= 0 && a <= b)) ? 0 : 1;
    long have = g_recIdx ? b : a;
    if (have < 0 || have + (long)pic + 32 > (long)AAS_REC_CAP) {
      g_rec = open(g_recPath[g_recIdx], AAS_O_NEW, 0666);
      have = 0;
    } else
      g_rec = open(g_recPath[g_recIdx], AAS_O_APPEND, 0666);  /* write, create, append */
    g_recLen = (unsigned)have;
    if (g_rec < 0)
      return;
    chmod(g_recPath[g_recIdx], 0666);
  }
  char hd[32];
  int k = snprintf(hd, sizeof hd, "AAS1 %d %d %u %s", w, h, ms, why);
  if (k < 0)
    k = 0;
  for (; k < 31; k++)
    hd[k] = ' ';
  hd[31] = '\n';
  write(g_rec, hd, 32);
  write(g_rec, y, pic);  /* y, u, v are one block (g_y's or a ring slot's) */
  g_recLen += pic + 32u;
}
static void rec_put(const sc_u8 *y, unsigned ms, const char *why) { rec_put_size(y, g_w, g_h, ms, why); }

/* 1.1.15: the picture at half size (each 2x2 block's mean, luma and chroma alike) for the screen_probe recording; w and h even */
static sc_u8 *g_half;
static void rec_put_half(const sc_u8 *y, int w, int h, unsigned ms, const char *why) {
  const int hw = (w >> 1) & ~1, hh = (h >> 1) & ~1, cw = w >> 1, ch = h >> 1;  /* the half picture's own size, even */
  if (!g_half || hw < 2 || hh < 2)
    return;
  sc_u8 *d = g_half;
  for (int yy = 0; yy < hh; yy++) {                                          /* luma: hw x hh */
    const sc_u8 *a = y + (yy * 2) * w, *b = a + w;
    for (int x = 0; x < hw; x++)
      d[yy * hw + x] = (sc_u8)((a[x * 2] + a[x * 2 + 1] + b[x * 2] + b[x * 2 + 1] + 2) >> 2);
  }
  d += hw * hh;
  /* chroma planes are cw x ch with no gap between rows; the half picture's are hw/2 x hh/2 */
  const sc_u8 *u = y + w * h, *v = u + cw * ch;
  for (int p = 0; p < 2; p++) {
    const sc_u8 *s = p ? v : u;
    for (int yy = 0; yy < hh / 2; yy++) {
      const sc_u8 *a = s + (yy * 2) * cw, *b = a + cw;
      for (int x = 0; x < hw / 2; x++)
        *d++ = (sc_u8)((a[x * 2] + a[x * 2 + 1] + b[x * 2] + b[x * 2 + 1] + 2) >> 2);
    }
  }
  rec_put_size(g_half, hw, hh, ms, why);
}

/* ---- the thread ---------------------------------------------------------------------------------------------------------------- */
static volatile int g_active;  /* an Android Auto session runs (aaw_shim.c) */
static volatile unsigned g_lastRx;  /* 1.1.14: now_ms() of the phone's last message (aas_session(1) comes with each) */

/* 1.1.14: is Android Auto the picture on the car screen? NBT-AAD's iDrive app keeps iDrive on its state 13 (visibleContext
   50002) while Android Auto is shown and writes the current context to AAS_GCTX. Another context (iDrive menu, a call, a
   camera view, a notice) = Android Auto is not on screen. Until 50002 was seen once (hold off, older NBT-AAD, no file) the
   answer is always yes, as before. */
static int aa_visible(void) {
  static int seenHold;
  char t[24];
  int fd = open(AAS_GCTX, 0);
  if (fd < 0)
    return 1;
  long n = read(fd, t, sizeof t - 1);
  close(fd);
  if (n < 4 || t[0] != 'v' || t[1] != 'c' || t[2] != ' ')
    return 1;
  t[n] = 0;
  int vc = 0, i = 3, neg = 0;
  if (t[i] == '-')
    neg = 1, i++;
  if (t[i] < '0' || t[i] > '9')
    return 1;
  for (; t[i] >= '0' && t[i] <= '9'; i++)
    vc = vc * 10 + (t[i] - '0');
  if (neg)
    vc = -vc;
  if (vc == AAS_AA_VC) {
    seenHold = 1;
    return 1;
  }
  return seenHold ? 0 : 1;
}
static int g_started;

static void *aas_thread(void *arg) {
  (void)arg;
  char l[240];
  rg_lower_priority(9);
  if (!scr_load()) {
    rg_log_line("scam: no libscreen: the Android Auto screen is not read");
    return 0;
  }
  if (!scr_open(l, sizeof l)) {
    char m[300];
    snprintf(m, sizeof m, "scam: the display could not be read (%s): the Android Auto screen is not read", l);
    rg_log_line(m);
    return 0;
  }
  const unsigned size = (unsigned)g_w * (unsigned)g_h * 3u / 2u;
  g_y = (sc_u8 *)malloc(size);
  g_work = (struct sc_work *)malloc(sizeof(struct sc_work));
  for (int i = 0; i < AAS_RING; i++)
    g_ring[i] = (sc_u8 *)malloc(size);
  g_half = (sc_u8 *)malloc(size / 4u + 64u);  /* 1.1.15; without it only the half-size pictures are left out */
  if (!g_y || !g_work || !g_ring[0] || !g_ring[1]) {
    rg_log_line("scam: no memory: the Android Auto screen is not read");
    return 0;
  }
  g_u = g_y + g_w * g_h;
  g_v = g_u + (g_w >> 1) * (g_h >> 1);
  snprintf(l, sizeof l, "scam: Android Auto screen reader started (display %dx%d, stride %d)", g_w, g_h, g_stride);
  rg_log_line(l);
  unsigned seq = 0, after = 0, lastSample = 0, lastRed = 0, lastHalf = 0, readSum = 0, findSum = 0, pics = 0, hidden = 0, lastLog = now_ms();
  int lastLimit = -1, lastDist = -1, lastKind = -1, lastAvg = -1, wasActive = 0, haveRoute = 0;
  unsigned lastRoute = 0;
  for (;;) {
    sleep_ms(1000);
    /* 1.1.14: the session counts as over when the phone sent nothing for AAS_RX_MS (seen: SSL_free never came, the reader
       went on recording the iDrive menu for a minute after Android Auto had ended) */
    if (!g_active || now_ms() - g_lastRx > AAS_RX_MS || sw_on("scam_off")) {
      if (wasActive)
        put_result("scam1 0 0 0\n");
      wasActive = 0;
      after = 0;
      g_ringN = 0;
      continue;
    }
    wasActive = 1;
    /* 1.1.15: an iDrive screen (menu, call, camera view, notice) is over Android Auto: nothing of the app to read, so the
       display is not read and not searched (the search was 350 ms of a second on the car) and no warning stands */
    if (!aa_visible()) {
      if (!hidden)
        put_result("scam1 0 0 0\n");
      hidden++;
      after = 0;
      g_ringN = 0;
      if (now_ms() - lastLog >= 60000u) {
        snprintf(l, sizeof l, "scam: %u pictures, read %u ms, find %u ms in all; recording %u KB; iDrive on screen %u s", pics, readSum, findSum,
                 g_recLen >> 10, hidden);
        rg_log_line(l);
        lastLog = now_ms();
      }
      continue;
    }
    unsigned t0 = now_ms();
    void *ptr = 0;
    if (S.read_display(g_disp, g_buf, 0, 0, 0) != 0 || S.buf_pv(g_buf, S_PROP_POINTER, &ptr) != 0 || !ptr) {
      rg_log_line("scam: reading the display failed");
      sleep_ms(4000);
      continue;
    }
    unsigned t1 = now_ms();
    to_i420((const sc_u8 *)ptr);
    struct sc_warn w[SC_MAXWARN];
    int nw = sc_find(g_y, g_u, g_v, g_w, g_h, g_w, g_w >> 1, g_work, w, 9000);
    unsigned t2 = now_ms();
    seq++, pics++;
    readSum += t1 - t0, findSum += t2 - t1;
    if (aaw_route_active()) { lastRoute = t2; haveRoute = 1; }
    /* 1.1.13: record while a route is (or was within ~90 s) active; outside that (arrival, parking, idle, media) the
       automatic recording pauses so nav frames are not crowded out. Camera warnings (nw) + their before/after record always. */
    int routeFresh = haveRoute && (unsigned)(t2 - lastRoute) < 90000u;
    int gearR = (rgw_gear() == 2);  /* reverse: the iDrive PDC / reversing-camera top-view owns the screen, not Android Auto */
    const int aaShown = 1;           /* 1.1.15: checked before the read (above) */
    char b[512];  /* 4 warnings of 8 numbers at most: ~300 characters */
    int k = snprintf(b, sizeof b, "scam1 %u %u %d", seq, t2, nw);
    for (int i = 0; i < nw && k > 0 && k < (int)sizeof b - 100; i++)
      k += snprintf(b + k, sizeof b - k, " %d %d %d %d %d %d %d %d", w[i].limit, w[i].dist, w[i].x, w[i].y, w[i].w, w[i].err, w[i].kind,
                    w[i].avg);
    if (k < 0 || k > (int)sizeof b - 2)
      k = snprintf(b, sizeof b, "scam1 %u %u 0", seq, t2);
    b[k] = '\n';
    b[k + 1] = 0;
    put_result(b);
    int lim = nw ? w[0].limit : -1, dist = nw ? w[0].dist : -1, kind = nw ? w[0].kind : -1, avg = nw ? w[0].avg : -1;
    if (lim != lastLimit || (nw && (dist != lastDist || kind != lastKind || avg != lastAvg))) {
      if (nw)
        snprintf(l, sizeof l, "scam: warning %d km/h %d m kind %d avg %d at %d,%d w %d (err %d, read %u ms, find %u ms)", lim, dist, kind,
                 avg, w[0].x, w[0].y, w[0].w, w[0].err, t1 - t0, t2 - t1);
      else
        snprintf(l, sizeof l, "scam: no warning (read %u ms, find %u ms)", t1 - t0, t2 - t1);
      rg_log_line(l);
      lastLimit = lim, lastDist = dist, lastKind = kind, lastAvg = avg;
    }
    /* the recording */
    const int probe = sw_on("screen_probe");
    if (nw) {
      for (unsigned i = 0; i < g_ringN; i++) {  /* the pictures before it, oldest first */
        unsigned s = g_ringH + AAS_RING - g_ringN + i;
        s = s >= AAS_RING ? s - AAS_RING : s;
        s = s >= AAS_RING ? s - AAS_RING : s;
        rec_put(g_ring[s], g_ringMs[s], "before");
      }
      g_ringN = 0;
      rec_put(g_y, t2, "warning");
      after = AAS_RING;
    } else if (after) {
      after--;
      rec_put(g_y, t2, "after");
    } else {
      int red = red_count();
      if (!routeFresh || gearR || !aaShown) {
        /* skip the automatic recording: reverse (PDC / reversing-camera view), or no route for ~90 s (arrival, parking, idle, media).
           1.1.14: or an iDrive screen over Android Auto. Camera warnings (nw) and their before/after still record above; the
           pre-warning ring below still fills. */
      } else if (red >= 150 && t2 - lastRed >= 3000u) {
        lastRed = t2;
        snprintf(l, sizeof l, "red%d", red);
        rec_put(g_y, t2, l);
      } else if (t2 - lastSample >= 30000u) {
        lastSample = t2;
        rec_put(g_y, t2, "sample");
      } else if (probe && t2 - lastHalf >= 5000u) {
        /* 1.1.15: not every picture at full size (26 to a file) but a half-size one every 5 s between the full ones above */
        lastHalf = t2;
        rec_put_half(g_y, g_w, g_h, t2, "probe");
      }
      memcpy(g_ring[g_ringH], g_y, size);
      g_ringMs[g_ringH] = t2;
      g_ringH = g_ringH + 1 >= AAS_RING ? 0 : g_ringH + 1;
      if (g_ringN < AAS_RING)
        g_ringN++;
    }
    if (t2 - lastLog >= 60000u) {
      snprintf(l, sizeof l, "scam: %u pictures, read %u ms, find %u ms in all; recording %u KB; iDrive on screen %u s", pics, readSum, findSum,
               g_recLen >> 10, hidden);
      rg_log_line(l);
      lastLog = t2;
    }
  }
  return 0;
}

/* aaw_shim.c: an Android Auto session's message (on = 1) or its end (on = 0). The thread starts with the first session. */
void aas_session(int on) {
  if (on)
    g_lastRx = now_ms();
  g_active = on;
  if (on && !g_started && !__atomic_exchange_n(&g_started, 1, __ATOMIC_ACQ_REL)) {
    int t;
    if (pthread_create(&t, 0, aas_thread, 0) != 0)
      rg_log_line("scam: the screen reader thread could not start");
  }
}
