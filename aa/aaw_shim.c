/* aaw_shim.c - AA HUD Wide View: Android Auto directions drawn as CarPlay HUD Wide View's one-picture HUD, from inside NBT-AAD's daemon.
 *
 * Part of libaahud.so (LD_PRELOAD in nbt-aad.env, install/install.sh). It replaces what librghook.so does in mm-ipod for CarPlay:
 *   - nbt-aad decrypts each AA frame with SSL_read; we read the plaintext it got (never change it) and keep the channel-10 guidance
 *     (aa_nav.h: maneuver, distance, road, lanes, the step after, remaining distance, arrival time) and channel 12's song;
 *   - we answer the questions rghook.c answers for Wide View 0.2's clusterhud client (rgchs.c + rgwide.cpp of Carplay-Hud-Wide-View,
 *     unchanged but for the renames of build/build-aa.sh): rg_view_get, rg_wide_get, rg_file_*, rg_log_line, rg_lower_priority,
 *     rg_debug_log;
 *   - the client starts on the AA session's first message (rgc_kick: the no-route picture shows before a route, as CarPlay's from the
 *     moment it connects) and ends with the session (SSL_free: rgc_session_end, the picture comes down and the HUD is free again).
 *
 * 무충돌: hooks call the real function first and return its result untouched; they act only in nbt-aad (/proc/self/exefile), not in
 * what it spawns. Nothing of CarPlay's is opened (paths renamed in the copy: rw/aahudmenu, /dev/shmem/aahud-*).
 *
 * Freestanding (no system headers): libc / libdl / OpenSSL symbols are declared and resolved at run time in nbt-aad.
 * AAW_HOST: the host test build (Linux open flags, no dlopen of libssl).
 */
#include "aa_to_rg.h" /* -> aa_nav.h: stdint/stddef + memcpy/memset externs; snprintf extern */

typedef struct ssl_st SSL;
typedef struct ssl_ctx_st SSL_CTX;
extern void *dlsym(void *, const char *);
extern void *dlopen(const char *, int);
extern int open(const char *, int, ...);
extern long read(int, void *, unsigned long);
extern long write(int, const void *, unsigned long);
extern int close(int);
extern int unlink(const char *);
extern long lseek(int, long, int);
extern int usleep(unsigned);

#ifdef AAW_HOST
#define O_WRONLY_CREAT_TRUNC 01101 /* Linux O_WRONLY|O_CREAT|O_TRUNC */
#define O_WRONLY_CREAT_APPEND 02101
#else
#define O_WRONLY_CREAT_TRUNC 0x301 /* QNX O_WRONLY|O_CREAT|O_TRUNC */
#define O_WRONLY_CREAT_APPEND 0x109 /* QNX O_WRONLY|O_CREAT|O_APPEND */
#endif
#ifndef AAW_LOG
#define AAW_LOG "/dev/shmem/aahud-rghook.log" /* rghook.log's place for the AA copy */
#endif
#ifndef AAW_CFG
#define AAW_CFG "/var/opt/hmi/data/rw/aahudmenu/"
#endif
#define AAW_LOG_CAP 65536

/* rgchs.c (the AA copy): start the clusterhud client once / end it with the session (build-aa.sh adds rgc_session_end) */
extern void rgc_kick(void) __attribute__((weak));
extern void rgc_session_end(void) __attribute__((weak));
extern void aas_session(int on) __attribute__((weak)); /* aa_screen.c (1.2.0): the Android Auto screen reader */

/* ---- the AA state, under one lock (SSL_read runs on nbt-aad's thread, rg_view_get on the client's worker) ------------------------- */
static aa_nav_t g_nav;
static volatile int g_lock;
static void st_lock(void) {
  while (__atomic_test_and_set(&g_lock, __ATOMIC_ACQUIRE))
    usleep(1000); /* a sleep, not a spin: with QNX's fixed priorities a spinning worker could starve nbt-aad's thread */
}
static void st_unlock(void) { __atomic_clear(&g_lock, __ATOMIC_RELEASE); }

#define NP_CAP 128
static struct {
  char title[NP_CAP], artist[NP_CAP];
  unsigned seq, known;
} g_np;

static void copy_z(char *d, unsigned cap, const char *s) {
  unsigned i = 0;
  if (!cap)
    return;
  for (; s && s[i] && i + 1 < cap; i++)
    d[i] = s[i];
  d[i] = 0;
}
static unsigned slen(const char *s) {
  unsigned n = 0;
  while (s[n])
    n++;
  return n;
}

/* ---- the files rgchs.c / rgwide.cpp read and write (rghook.c's helpers; here plain libc: this library hooks no read/write) -------- */
int rg_file_read(const char *path, char *buf, unsigned cap) {
  int fd = open(path, 0);
  if (fd < 0)
    return -1;
  long n = read(fd, buf, cap ? cap - 1 : 0);
  close(fd);
  if (n < 0)
    n = 0;
  if (cap)
    buf[n] = 0;
  return (int)n;
}
int rg_file_write(const char *path, const char *text) {
  int fd = open(path, O_WRONLY_CREAT_TRUNC, 0644);
  if (fd < 0)
    return -1;
  write(fd, text, slen(text));
  close(fd);
  return 0;
}
void rg_file_unlink(const char *path) { unlink(path); }
long rg_fd_read(int fd, void *buf, unsigned n) { return read(fd, buf, n); }

int aaw_capture_on(void);
/* the log (rghook.log's lines: "chs: ..." from rgchs.c, "wide view: ..." from rgwide.cpp), started again past 64 KB
   (1.0.20: past 900 KB while the route capture is on, so the app's log section, 1 MB, holds a drive's worth) */
void rg_log_line(const char *s) {
  char b[320];
  int n = snprintf(b, sizeof b, "%s\n", s);
  if (n <= 0)
    return;
  if (n >= (int)sizeof b)
    n = (int)sizeof b - 1;
  const char *path = AAW_LOG;
#ifdef AAW_HOST
  extern char *getenv(const char *);
  if (getenv("RGHOOK_LOG"))
    path = getenv("RGHOOK_LOG"); /* the host test's own file */
#endif
  int fd = open(path, O_WRONLY_CREAT_APPEND, 0644);
  if (fd < 0)
    return;
  long end = lseek(fd, 0, 2);
  if (end > (aaw_capture_on() ? 900L * 1024L : (long)AAW_LOG_CAP)) {
    close(fd);
    fd = open(path, O_WRONLY_CREAT_TRUNC, 0644);
    if (fd < 0)
      return;
  }
  write(fd, b, (unsigned long)n);
  close(fd);
}

/* QNX getprio / setprio of the calling thread, looked up at run time (rghook.c's) */
int rg_lower_priority(int max) {
#ifdef AAW_HOST
  (void)max;
  return -1;
#else
  void *h = dlopen("libc.so.3", 2);
  int (*gp)(int) = h ? (int (*)(int))dlsym(h, "getprio") : 0;
  int (*sp)(int, int) = h ? (int (*)(int, int))dlsym(h, "setprio") : 0;
  if (!gp || !sp)
    return -1;
  int p = gp(0);
  if (p > max)
    sp(0, max);
  return p;
#endif
}

/* switch debug_log in the AA menu's folder: the per-drawing lines (read once, as rghook.c) */
static volatile int g_dbg = -1; /* read again for each session (forget), as a new mm-ipod does for CarPlay */
int rg_debug_log(void) {
  int on = g_dbg;
  if (on < 0) {
    char p[160], b[4];
    const char *cfg = AAW_CFG;
#ifdef AAW_HOST
    extern char *getenv(const char *);
    if (getenv("RGHOOK_CFG"))
      cfg = getenv("RGHOOK_CFG"); /* the host test's folder (no trailing slash) */
    snprintf(p, sizeof p, "%s/debug_log", cfg);
#else
    snprintf(p, sizeof p, "%sdebug_log", cfg);
#endif
    g_dbg = on = rg_file_read(p, b, sizeof b) >= 0;
  }
  return on;
}

/* 1.0.20 (the user 12/23: a rival's HUD shows speed cameras "from TMAP / KakaoNavi / Naver Map" — do the apps send them in AA's
   navigation messages?): switch route_capture (or debug_log) in the AA menu's folder writes each navigation message (0x8001..0x801f)
   into the log as "AACAP <id> <hex, up to 400 bytes> | <its texts>", among Wide View's "camera up / gone" lines; a message the
   same as the last one of its id is left out. Read once a session (forget). */
static volatile int g_cap = -1;
int aaw_capture_on(void) {
  int on = g_cap;
  if (on < 0) {
    char p[160], b[4];
    const char *cfg = AAW_CFG;
#ifdef AAW_HOST
    extern char *getenv(const char *);
    if (getenv("RGHOOK_CFG"))
      cfg = getenv("RGHOOK_CFG");
    snprintf(p, sizeof p, "%s/route_capture", cfg);
#else
    snprintf(p, sizeof p, "%sroute_capture", cfg);
#endif
    g_cap = on = rg_file_read(p, b, sizeof b) >= 0 || rg_debug_log();
  }
  return on;
}
static int aaw_is_text(const uint8_t *b, unsigned long n) {
  if (!n)
    return 0;
  for (unsigned long i = 0; i < n; i++)
    if (b[i] < 0x20 || b[i] == 0x7f)
      return 0;
  return 1;
}
/* the texts of a protobuf message into o from k (cap c): each length-delimited field that is all text, else walked as a message */
static int aaw_texts(const uint8_t *b, unsigned long n, char *o, int k, int c, int depth) {
  unsigned long i = 0;
  while (i < n && k < c - 8) {
    uint64_t key = 0, v = 0;
    int sh = 0;
    while (i < n && sh < 64) { uint8_t x = b[i++]; key |= (uint64_t)(x & 0x7f) << sh; sh += 7; if (!(x & 0x80)) break; }
    unsigned w = (unsigned)(key & 7);
    if (w == 0) {
      while (i < n && (b[i++] & 0x80))
        ;
    } else if (w == 1) {
      i += 8;
    } else if (w == 5) {
      i += 4;
    } else if (w == 2) {
      sh = 0;
      while (i < n && sh < 64) { uint8_t x = b[i++]; v |= (uint64_t)(x & 0x7f) << sh; sh += 7; if (!(x & 0x80)) break; }
      if (v > n - i)
        return k;  /* not a message (or cut): stop here */
      const uint8_t *d = b + i;
      if (aaw_is_text(d, (unsigned long)v)) {
        o[k++] = ' ', o[k++] = '"';
        for (unsigned long q = 0; q < v && k < c - 4; q++)
          o[k++] = d[q] == '"' ? '\'' : (char)d[q];
        o[k++] = '"';
      } else if (depth < 6)
        k = aaw_texts(d, (unsigned long)v, o, k, c, depth + 1);
      i += (unsigned long)v;
    } else
      return k;  /* groups / bad wire type: not a message */
  }
  return k;
}
static void aaw_capture(uint16_t id, const uint8_t *b, unsigned long n) {
  static uint32_t last[32];
  if (id < 0x8001 || id > 0x801f || !aaw_capture_on())
    return;
  uint32_t h = 2166136261u;  /* FNV-1a of the body: the same message again is left out */
  for (unsigned long i = 0; i < n; i++)
    h = (h ^ b[i]) * 16777619u;
  if (last[id & 31] == h)
    return;
  last[id & 31] = h;
  static char o[1400];
  int k = snprintf(o, sizeof o, "AACAP %04x ", id);  /* in the log among the camera lines: their order is the time */
  static const char hx[] = "0123456789abcdef";
  for (unsigned long i = 0; i < n && i < 400 && k < (int)sizeof o - 4; i++)
    o[k++] = hx[b[i] >> 4], o[k++] = hx[b[i] & 15];
  if (n > 400)
    k += snprintf(o + k, sizeof o - k, "..(%lu)", n);
  /* its texts: the protobuf's length-delimited fields that are all text (printable, UTF-8 whole), nested messages walked */
  k += snprintf(o + k, sizeof o - k, " |");
  k = aaw_texts(b, n, o, k, (int)sizeof o, 0);
  o[k < (int)sizeof o - 1 ? k : (int)sizeof o - 1] = 0;
  /* rg_log_line keeps 320 bytes a line: write in pieces of one line each */
  char piece[300];
  int len = k < (int)sizeof o - 1 ? k : (int)sizeof o - 1, at = 0, part = 0;
  while (at < len) {
    int m = len - at > 260 ? 260 : len - at;
    int w = snprintf(piece, sizeof piece, "%s", part ? "AACAP+ " : "");
    memcpy(piece + w, o + at, (unsigned long)m);
    piece[w + m] = 0;
    rg_log_line(piece);
    at += m, part++;
  }
}

/* ---- rg_view / rg_wide from the AA state -------------------------------------------------------------------------------------- */
#include "rgview.h"
#include "rgwide.h"

/* "4.3" + unit -> metres (0 = unknown): the remaining distance as rghook's st.rem */
static unsigned aaw_metres(const char *s, int aa_unit) {
  unsigned whole = 0, frac = 0, fd = 0;
  const char *p = s;
  while (*p == ' ')
    p++;
  if (*p < '0' || *p > '9')
    return 0;
  for (; *p >= '0' && *p <= '9'; p++)
    whole = whole * 10 + (unsigned)(*p - '0');
  if (*p == '.' || *p == ',')
    for (p++; *p >= '0' && *p <= '9' && fd < 3; p++, fd++)
      frac = frac * 10 + (unsigned)(*p - '0');
  int u = aa_unit_to_iap2(aa_unit);
  if (u == 2) /* m */
    return whole;
  if (u == 0) { /* km */
    unsigned m = whole * 1000;
    if (fd == 1)
      m += frac * 100;
    else if (fd == 2)
      m += frac * 10;
    else if (fd == 3)
      m += frac;
    return m;
  }
  return 0; /* miles / yards / feet: not on a Korean phone; Wide View then takes the text */
}

/* The rg_view of the AA state (caller holds the lock). AA's NavigationStatus: 1 active, 2 inactive, 3 rerouting -> iAP2 route state 1 / 0 / 5. */
static int aaw_view(const aa_nav_t *o, struct rg_view *v) {
  memset(v, 0, sizeof *v);
  v->rs = o->active == 1 ? 1u : o->active == 3 ? 5u : 0u;
  if (!o->have_maneuver || v->rs == 0)
    return 0;
  v->active = 1;
  v->known = 1;
  v->type = aa_rg_type(o->maneuver_type, o->exit_number, o->exit_angle);
  v->side = aa_rg_side(o->maneuver_type);
  v->angle = aa_rg_angle(o->maneuver_type, o->exit_angle);
  v->dist = o->have_dist ? (unsigned)o->dist_m : 0;
  v->units = (unsigned)aa_unit_to_iap2(o->dist_unit);
  if (o->have_dist && o->dist_text[0])
    snprintf(v->dist_s, sizeof v->dist_s, "%s %s", o->dist_text, aa_unit_label(o->dist_unit));
  if (o->have_road_next && o->road_next[0])
    copy_z(v->road, sizeof v->road, o->road_next);
  else {
    copy_z(v->road, sizeof v->road, o->have_road_cur ? o->road_cur : "");
    v->roadfb = 1;
  }
#ifdef RGHOOK_CHS
  v->jtype = aa_is_rb(o->maneuver_type) ? 1u : 0u;
  v->rem = o->have_rem ? aaw_metres(o->rem_text, o->rem_unit) : 0;
  copy_z(v->curroad, sizeof v->curroad, o->have_road_cur ? o->road_cur : "");
#endif
  for (int i = 0; i < o->n_lanes && v->nl < 8; i++) {
    struct rg_lane *L = &v->lanes[v->nl++];
    int pref = 0;
    L->hl = 1000;
    for (int j = 0; j < o->lane[i].n && L->na < 4; j++) {
      if (o->lane[i].dir[j].highlighted)
        pref = 1;
      L->ang[L->na++] = aa_lane_angle(o->lane[i].dir[j].shape);
    }
    L->status = pref ? 2u : 0u;
  }
  return 1;
}

int rg_view_get(struct rg_view *v) {
  st_lock();
  int have = aaw_view(&g_nav, v);
  st_unlock();
  return have;
}

/* 1.1.13: is route guidance (or a rerouting / a live maneuver) on right now? The AA screen reader (aa_screen.c) uses this to stop
   filling the recording during arrival / parking / an idle or media screen, where frames would otherwise crowd out the nav ones.
   Instantaneous; the reader keeps a ~90 s window so a brief gap mid-route never drops nav frames. */
int aaw_route_active(void) {
  st_lock();
  int a = (g_nav.active == 1 || g_nav.active == 3 || g_nav.have_maneuver) ? 1 : 0;
  st_unlock();
  return a;
}

int rg_wide_get(struct rg_wide *w) {
  struct rg_view v;
  memset(w, 0, sizeof *w);
  st_lock();
  const aa_nav_t *o = &g_nav;
  int have = aaw_view(o, &v);
  if (have) {
    if (o->have_next) { /* AA's step after this one: no distance of its own (next_step 0: Wide View shows the arrow and the road) */
      w->has_next = 1;
      w->next_type = aa_rg_type(o->next_type, o->next_exit_number, o->next_exit_angle);
      w->next_side = aa_rg_side(o->next_type);
      w->next_angle = aa_rg_angle(o->next_type, o->next_exit_angle);
      copy_z(w->next_road, sizeof w->next_road, o->road_next2);
    }
    copy_z(w->eta_s, sizeof w->eta_s, o->eta_text); /* "HH:MM": Wide View's etaClock reads it */
    if (o->have_rem && o->rem_text[0]) {
      copy_z(w->rem_s, sizeof w->rem_s, o->rem_text); /* "4.3" alone, the unit from rem_units (as a Korean iPhone) */
      w->rem_units = (unsigned)aa_unit_to_iap2(o->rem_unit);
    }
  }
  copy_z(w->title, sizeof w->title, g_np.title);
  copy_z(w->artist, sizeof w->artist, g_np.artist);
  w->song_seq = g_np.seq;
  w->song_known = g_np.known;
  st_unlock();
  return have;
}

/* ---- now playing (AA media channel 12, 0x8003 MediaPlaybackMetadata {1 song, 2 artist, ...}): rghook's rules -------------------
   the last title / artist kept, seq++ when either changes, the session's first song not counted. Nav's 0x8003 starts with a varint
   field 1 (key 0x08), the media one with a string field 1 (key 0x0a). A message with album art comes in fragments: song and artist
   first, so a cut fragment is read up to where it is cut. */
static int np_same(const char *a, const char *b) {
  unsigned i = 0;
  for (; a[i] && a[i] == b[i]; i++) {
  }
  return a[i] == b[i];
}
static void np_copy(char *d, unsigned cap, const uint8_t *s, unsigned long n) {
  unsigned i = 0;
  for (; i < n && i + 1 < cap && s[i]; i++)
    d[i] = (char)s[i];
  d[i] = 0;
}
static int media_meta(const uint8_t *b, unsigned long n) {
  if (n < 2 || b[0] != 0x0a)
    return 0;
  char t[NP_CAP], a[NP_CAP];
  t[0] = a[0] = 0;
  unsigned long i = 0;
  while (i < n) {
    uint64_t key, len;
    size_t p = i;
    if (!aa_rd_varint(b, (size_t)n, &p, &key))
      break;
    int f = (int)(key >> 3), wt = (int)(key & 7);
    if (wt == 0) {
      uint64_t x;
      if (!aa_rd_varint(b, (size_t)n, &p, &x))
        break;
      i = p;
      continue;
    }
    if (wt != 2 || !aa_rd_varint(b, (size_t)n, &p, &len))
      break;
    unsigned long avail = n - p, take = len < avail ? (unsigned long)len : avail;
    if (f == 1)
      np_copy(t, sizeof t, b + p, take);
    else if (f == 2)
      np_copy(a, sizeof a, b + p, take);
    if (len > avail)
      break;
    i = p + (unsigned long)len;
  }
  if (!t[0])
    return 0;
  st_lock();
  if (!np_same(t, g_np.title) || !np_same(a, g_np.artist)) {
    copy_z(g_np.title, NP_CAP, t);
    copy_z(g_np.artist, NP_CAP, a);
    if (g_np.known)
      g_np.seq++;
    g_np.known = 1;
  }
  st_unlock();
  return 1;
}

/* ---- the hooks ---------------------------------------------------------------------------------------------------------------- */
typedef int (*ssl_read_fn)(SSL *, void *, int);
typedef SSL *(*ssl_new_fn)(SSL_CTX *);
typedef void (*ssl_free_fn)(SSL *);
#ifdef AAW_HOST
/* the host test defines the "real" OpenSSL functions under these names */
extern int aaw_test_real_read(SSL *, void *, int);
static void *real_sym(const char *name, void *self) {
  (void)self;
  return name[4] == 'r' ? (void *)aaw_test_real_read : 0;
}
static int is_nbt_aad(void) { return 1; }
#else
/* QNX has no useful RTLD_NEXT (car 2026-12-11): the real OpenSSL functions on libssl's own handle, never our own function */
static void *real_sym(const char *name, void *self) {
  static const char *const libs[] = { "libssl.so.2", "libssl.so", "/usr/lib/libssl.so.2", "/lib/libssl.so.2", "/opt/mm/lib/libssl.so.2", 0 };
  for (int i = 0; libs[i]; i++) {
    void *h = dlopen(libs[i], 2);
    void *f = h ? dlsym(h, name) : 0;
    if (f && f != self)
      return f;
  }
  return 0;
}
static int ends_with(const char *s, unsigned long n, const char *tail) {
  unsigned long t = slen(tail);
  if (n < t)
    return 0;
  for (unsigned long i = 0; i < t; i++)
    if (s[n - t + i] != tail[i])
      return 0;
  return n == t || s[n - t - 1] == '/';
}
static int is_nbt_aad(void) { /* QNX: /proc/self/exefile holds the executable's path; unreadable -> yes (only nbt-aad calls OpenSSL) */
  char p[256];
  int fd = open("/proc/self/exefile", 0);
  if (fd < 0)
    return 1;
  long n = read(fd, p, sizeof p - 1);
  close(fd);
  if (n <= 0)
    return 1;
  while (n > 0 && (p[n - 1] == '\n' || p[n - 1] == 0))
    n--;
  return ends_with(p, (unsigned long)n, "nbt-aad");
}
#endif

static ssl_read_fn real_ssl_read;
static ssl_new_fn real_ssl_new;
static ssl_free_fn real_ssl_free;
static int g_on = -1;  /* -1 not decided, 0 not nbt-aad (pass-through), 1 nbt-aad */
static SSL *g_ssl;     /* the AA session's SSL object (the one guidance came on) */
static int g_session;  /* 1 = the clusterhud client was started for this session */

static void forget(void) { /* a new or ended session: no route, no song */
  st_lock();
  memset(&g_nav, 0, sizeof g_nav);
  g_nav.active = -1;
  g_np.title[0] = g_np.artist[0] = 0;
  g_np.known = 0;
  st_unlock();
  g_dbg = -1;
  g_cap = -1;
}
static int on(void) {
  if (g_on < 0) {
    g_on = is_nbt_aad();
    forget();
  }
  return g_on;
}
static int nav_looks(uint16_t id, const uint8_t *b, unsigned long n) {
  if (id == 0x8003) {
    uint64_t s;
    return n <= 6 && aa_scan(b, (size_t)n, 1, 0, 0, 0, &s) && s >= 1 && s <= 3;
  }
  if (id == 0x8006 || id == 0x8007) {
    const uint8_t *sp;
    size_t sl;
    return aa_scan(b, (size_t)n, 1, 2, &sp, &sl, 0);
  }
  return 0;
}

int SSL_read(SSL *ssl, void *buf, int num) {
  if (!real_ssl_read)
    real_ssl_read = (ssl_read_fn)real_sym("SSL_read", (void *)SSL_read);
  int ret = real_ssl_read ? real_ssl_read(ssl, buf, num) : -1;
  if (ret > 2 && buf && on()) {
    const uint8_t *p = (const uint8_t *)buf;
    uint16_t id = (uint16_t)((p[0] << 8) | p[1]);
    if (!g_ssl)
      g_ssl = ssl; /* AA's session runs on one SSL object: the first one data comes on */
    if (ssl == g_ssl && rgc_kick) { /* every message: does nothing while the worker runs; starts it once the last session's has ended */
      /* the session's first message: Wide View's client (the no-route picture until a route) */
      g_session = 1;
      rgc_kick();
    }
    if (ssl == g_ssl && aas_session)
      aas_session(1);
    if (ssl == g_ssl)
      aaw_capture(id, p + 2, (unsigned long)ret - 2);  /* 1.0.20 */
    if (nav_looks(id, p + 2, (unsigned long)ret - 2)) {
      g_ssl = ssl;
      st_lock();
      aa_nav_feed(&g_nav, id, p + 2, (size_t)ret - 2);
      st_unlock();
    } else if (id == 0x8003)
      media_meta(p + 2, (unsigned long)ret - 2);
  }
  return ret;
}

SSL *SSL_new(SSL_CTX *ctx) {
  if (!real_ssl_new)
    real_ssl_new = (ssl_new_fn)real_sym("SSL_new", (void *)SSL_new);
  SSL *s = real_ssl_new ? real_ssl_new(ctx) : 0;
  if (s && on()) {
    g_ssl = 0;
    forget();
  }
  return s;
}

void SSL_free(SSL *ssl) {
  if (!real_ssl_free)
    real_ssl_free = (ssl_free_fn)real_sym("SSL_free", (void *)SSL_free);
  if (ssl && on() && ssl == g_ssl) { /* the session is over (phone out, AA stopped): the picture down, the HUD free */
    g_ssl = 0;
    forget();
    if (aas_session)
      aas_session(0);
    if (g_session && rgc_session_end)
      rgc_session_end();
    g_session = 0;
  }
  if (real_ssl_free)
    real_ssl_free(ssl);
}
