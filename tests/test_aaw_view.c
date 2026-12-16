/* Host unit test of aa/aaw_shim.c: Android Auto messages in through SSL_read, rghook.c's answers out (rg_view_get, rg_wide_get).
 *   clang -std=gnu99 -w -DAAW_HOST -DRGHOOK_CHS -Iaa -I<work>/src tests/test_aaw_view.c -o /tmp/t && /tmp/t
 */
#include "../aa/aaw_shim.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned char q[4096];
static int qn;
int aaw_test_real_read(SSL *s, void *buf, int num) { (void)s; int n = qn < num ? qn : num; memcpy(buf, q, (size_t)n); qn = 0; return n; }

static unsigned char *pv(unsigned char *p, unsigned v) { do { *p++ = (unsigned char)((v & 0x7f) | (v > 0x7f ? 0x80 : 0)); v >>= 7; } while (v); return p; }
static unsigned char *pf(unsigned char *p, int f, unsigned v) { p = pv(p, (unsigned)(f << 3)); return pv(p, v); }
static unsigned char *ps(unsigned char *p, int f, const void *b, unsigned n) { p = pv(p, (unsigned)(f << 3 | 2)); p = pv(p, n); memcpy(p, b, n); return p + n; }
static void feed(unsigned id, const unsigned char *b, unsigned n) {
  q[0] = (unsigned char)(id >> 8), q[1] = (unsigned char)id;
  memcpy(q + 2, b, n);
  qn = (int)n + 2;
  unsigned char buf[4096];
  SSL_read((SSL *)1, buf, sizeof buf);
}

int main(void) {
  unsigned char a[512], b[512], c[512], *p;
  struct rg_view v;
  struct rg_wide w;

  assert(!rg_view_get(&v)); /* nothing yet */

  p = pf(a, 1, 1); feed(0x8003, a, (unsigned)(p - a)); /* ACTIVE */

  /* steps[0]: TURN_NORMAL_RIGHT onto 호수로, 3 lanes (the 2nd and 3rd highlighted); steps[1]: TURN_NORMAL_LEFT onto 서부간선로 */
  unsigned char man[16], road[64], dir[16], lane[64], st0[256], st1[128], *q2;
  q2 = pf(man, 1, 8); unsigned mn = (unsigned)(q2 - man);
  q2 = ps(road, 1, "호수로", strlen("호수로")); unsigned rn = (unsigned)(q2 - road);
  p = ps(st0, 1, man, mn); p = ps(p, 2, road, rn);
  for (int i = 0; i < 3; i++) {
    q2 = pf(dir, 1, i == 2 ? 3 : 1); q2 = pf(q2, 2, i ? 1 : 0);
    unsigned char *l = ps(lane, 1, dir, (unsigned)(q2 - dir));
    p = ps(p, 3, lane, (unsigned)(l - lane));
  }
  unsigned s0 = (unsigned)(p - st0);
  q2 = pf(man, 1, 7); mn = (unsigned)(q2 - man);
  q2 = ps(road, 1, "서부간선로", strlen("서부간선로")); rn = (unsigned)(q2 - road);
  p = ps(st1, 1, man, mn); p = ps(p, 2, road, rn); unsigned s1 = (unsigned)(p - st1);
  p = ps(b, 1, st0, s0); p = ps(p, 1, st1, s1);
  feed(0x8006, b, (unsigned)(p - b));

  /* 0x8007: 320 m ("320", unit 1 m), remaining "4.3" km (unit 2), ETA "오후 5:54", current road 중앙로 */
  unsigned char dist[64], sd[64], dd[128], rem[64], cr[64];
  q2 = pf(dist, 1, 320); q2 = ps(q2, 2, "320", 3); q2 = pf(q2, 3, 1); unsigned dl = (unsigned)(q2 - dist);
  q2 = ps(sd, 1, dist, dl); unsigned sdl = (unsigned)(q2 - sd);
  q2 = ps(rem, 2, "4.3", 3); q2 = pf(q2, 3, 2); unsigned reml = (unsigned)(q2 - rem);
  q2 = ps(dd, 1, rem, reml); q2 = ps(q2, 2, "오후 5:54", strlen("오후 5:54")); unsigned ddl = (unsigned)(q2 - dd);
  q2 = ps(cr, 1, "중앙로", strlen("중앙로")); unsigned crl = (unsigned)(q2 - cr);
  p = ps(c, 1, sd, sdl); p = ps(p, 2, dd, ddl); p = ps(p, 3, cr, crl);
  feed(0x8007, c, (unsigned)(p - c));

  assert(rg_view_get(&v));
  assert(v.active == 1 && v.rs == 1 && v.known == 1);
  assert(v.type == 2);                 /* iAP2 right */
  assert(v.dist == 320 && v.units == 2); /* metres */
  assert(!strcmp(v.dist_s, "320 m"));
  assert(!strcmp(v.road, "호수로") && !v.roadfb);
  assert(!strcmp(v.curroad, "중앙로"));
  assert(v.rem == 4300);
  assert(v.nl == 3 && v.lanes[0].status == 0 && v.lanes[1].status == 2 && v.lanes[2].status == 2);
  assert(v.lanes[2].na == 1 && v.lanes[2].ang[0] == 30 && v.lanes[0].hl == 1000);

  assert(rg_wide_get(&w));
  assert(w.has_next && w.next_type == 1 && !strcmp(w.next_road, "서부간선로") && w.next_step == 0);
  assert(!strcmp(w.eta_s, "17:54"));
  assert(!strcmp(w.rem_s, "4.3") && w.rem_units == 0);

  /* the song: the session's first is not a change, the next one is */
  p = ps(a, 1, "Love wins all", 13); p = ps(p, 2, "IU", 2); feed(0x8003, a, (unsigned)(p - a));
  rg_wide_get(&w);
  assert(w.song_known && w.song_seq == 0 && !strcmp(w.title, "Love wins all") && !strcmp(w.artist, "IU"));
  p = ps(a, 1, "Blueming", 8); p = ps(p, 2, "IU", 2); feed(0x8003, a, (unsigned)(p - a));
  rg_wide_get(&w);
  assert(w.song_seq == 1 && !strcmp(w.title, "Blueming"));

  /* rerouting keeps the maneuver (route state 5); inactive drops it */
  p = pf(a, 1, 3); feed(0x8003, a, (unsigned)(p - a));
  assert(rg_view_get(&v) && v.rs == 5);
  p = pf(a, 1, 2); feed(0x8003, a, (unsigned)(p - a));
  assert(!rg_view_get(&v) && v.rs == 0);

  /* the session's end forgets everything */
  p = pf(a, 1, 1); feed(0x8003, a, (unsigned)(p - a));
  SSL_free((SSL *)1);
  assert(!rg_view_get(&v));
  rg_wide_get(&w);
  assert(!w.song_known && !w.title[0]);

  /* metres of the remaining distance */
  assert(aaw_metres("12", 2) == 12000 && aaw_metres("0.8", 2) == 800 && aaw_metres("750", 1) == 750 && aaw_metres("x", 1) == 0);
  printf("test_aaw_view: ALL OK\n");
  return 0;
}
