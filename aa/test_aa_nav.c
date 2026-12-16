/* Host unit test for aa_nav.h: hand-encode channel-10 protobuf bodies, parse, assert the fields. */
#include "aa_nav.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint8_t b[512]; size_t n; } buf;
static void vput(buf* o, uint64_t v) { do { uint8_t c = v & 0x7f; v >>= 7; if (v) c |= 0x80; o->b[o->n++] = c; } while (v); }
static void key(buf* o, int field, int wire) { vput(o, ((uint64_t)field << 3) | (uint64_t)wire); }
static void vfield(buf* o, int field, uint64_t v) { key(o, field, 0); vput(o, v); }
static void ld(buf* o, int field, const uint8_t* s, size_t n) { key(o, field, 2); vput(o, n); memcpy(o->b + o->n, s, n); o->n += n; }
static void sfield(buf* o, int field, const char* s) { ld(o, field, (const uint8_t*)s, strlen(s)); }

int main(void) {
    aa_nav_t o; memset(&o, 0, sizeof o); o.active = -1;

    /* 0x8003 status = 1 (ACTIVE) */
    { buf m; m.n = 0; vfield(&m, 1, 1); aa_nav_feed(&o, 0x8003, m.b, m.n); }

    /* 0x8006 NavigationState: steps[0] = { maneuver{type=17}, road{name="Hauptstr"}, lane{dir[0]{shape=4,hl=1}} } */
    {
        buf mv; mv.n = 0; vfield(&mv, 1, 17);                         /* Maneuver.type */
        buf rd; rd.n = 0; sfield(&rd, 1, "Hauptstr");                 /* Road.name */
        buf dir; dir.n = 0; vfield(&dir, 1, 4); vfield(&dir, 2, 1);   /* LaneDirection{shape, is_highlighted} */
        buf lane; lane.n = 0; ld(&lane, 1, dir.b, dir.n);            /* Lane.direction[0] */
        buf step; step.n = 0;
        ld(&step, 1, mv.b, mv.n);                                     /* Step.maneuver */
        ld(&step, 2, rd.b, rd.n);                                     /* Step.road */
        ld(&step, 3, lane.b, lane.n);                                 /* Step.lanes[0] */
        buf st; st.n = 0; ld(&st, 1, step.b, step.n);                 /* NavigationState.steps[0] */
        aa_nav_feed(&o, 0x8006, st.b, st.n);
    }

    /* 0x8007 NavigationCurrentPosition: step_distance{distance{meters=300, display_value="0.3", units=2}},
       current_road{name="A5"} */
    {
        buf dist; dist.n = 0; vfield(&dist, 1, 300); sfield(&dist, 2, "0.3"); vfield(&dist, 3, 2);
        buf sdm; sdm.n = 0; ld(&sdm, 1, dist.b, dist.n);             /* StepDistance.distance */
        buf cr; cr.n = 0; sfield(&cr, 1, "A5");                      /* Road.name */
        buf pos; pos.n = 0; ld(&pos, 1, sdm.b, sdm.n); ld(&pos, 3, cr.b, cr.n);
        aa_nav_feed(&o, 0x8007, pos.b, pos.n);
    }

    assert(o.active == 1);
    assert(o.have_maneuver && o.maneuver_type == 17);
    assert(o.have_road_next && !strcmp(o.road_next, "Hauptstr"));
    assert(o.have_dist && o.dist_m == 300 && o.dist_unit == 2 && !strcmp(o.dist_text, "0.3"));
    assert(o.have_road_cur && !strcmp(o.road_cur, "A5"));
    assert(o.n_lanes == 1 && o.lane[0].n == 1 && o.lane[0].dir[0].shape == 4 && o.lane[0].dir[0].highlighted == 1);

    /* v0.5.14: roundabout maneuver{type 45, exit_number 2, exit_angle 270}, next {type 35, 1, 90}; a later plain step clears them */
    {
        aa_nav_t r; memset(&r, 0, sizeof r);
        buf m0; m0.n = 0; vfield(&m0, 1, 45); vfield(&m0, 2, 2); vfield(&m0, 3, 270);
        buf s0; s0.n = 0; ld(&s0, 1, m0.b, m0.n);
        buf m1; m1.n = 0; vfield(&m1, 1, 35); vfield(&m1, 2, 1); vfield(&m1, 3, 90);
        buf s1; s1.n = 0; ld(&s1, 1, m1.b, m1.n);
        buf st; st.n = 0; ld(&st, 1, s0.b, s0.n); ld(&st, 1, s1.b, s1.n);
        aa_nav_feed(&r, 0x8006, st.b, st.n);
        assert(r.maneuver_type == 45 && r.exit_number == 2 && r.exit_angle == 270);
        assert(r.next_type == 35 && r.next_exit_number == 1 && r.next_exit_angle == 90);
        buf m2; m2.n = 0; vfield(&m2, 1, 7);
        buf s2; s2.n = 0; ld(&s2, 1, m2.b, m2.n);
        buf st2; st2.n = 0; ld(&st2, 1, s2.b, s2.n);
        aa_nav_feed(&r, 0x8006, st2.b, st2.n);
        assert(r.maneuver_type == 7 && r.exit_number == 0 && r.exit_angle == 0);
    }

    /* two steps: steps[1] = the next maneuver; destination_distances[0] = remaining distance + ETA */
    {
        aa_nav_t x; memset(&x, 0, sizeof x);
        buf m0; m0.n = 0; vfield(&m0, 1, 36);
        buf s0; s0.n = 0; ld(&s0, 1, m0.b, m0.n);
        buf m1; m1.n = 0; vfield(&m1, 1, 7);
        buf r1; r1.n = 0; sfield(&r1, 1, "Ring");
        buf s1; s1.n = 0; ld(&s1, 1, m1.b, m1.n); ld(&s1, 2, r1.b, r1.n);
        buf st; st.n = 0; ld(&st, 1, s0.b, s0.n); ld(&st, 1, s1.b, s1.n);
        aa_nav_feed(&x, 0x8006, st.b, st.n);
        assert(x.have_maneuver && x.maneuver_type == 36);
        assert(x.have_next && x.next_type == 7 && !strcmp(x.road_next2, "Ring"));
        buf dv; dv.n = 0; vfield(&dv, 1, 4300); sfield(&dv, 2, "4.3"); vfield(&dv, 3, 2);
        buf dd; dd.n = 0; ld(&dd, 1, dv.b, dv.n); sfield(&dd, 2, "15:07");
        buf pos; pos.n = 0; ld(&pos, 2, dd.b, dd.n);
        aa_nav_feed(&x, 0x8007, pos.b, pos.n);
        assert(x.have_rem && !strcmp(x.rem_text, "4.3") && x.rem_unit == 2 && !strcmp(x.eta_text, "15:07"));
        buf dd2; dd2.n = 0; ld(&dd2, 1, dv.b, dv.n); sfield(&dd2, 2, "tomorrow");   /* not a clock time: no ETA */
        buf pos2; pos2.n = 0; ld(&pos2, 2, dd2.b, dd2.n);
        aa_nav_t y; memset(&y, 0, sizeof y); aa_nav_feed(&y, 0x8007, pos2.b, pos2.n);
        assert(y.have_rem && y.eta_text[0] == 0);
        { char e[12];
          aa_eta((const uint8_t*)"3:07 PM", strlen("3:07 PM"), e, sizeof e); assert(!strcmp(e, "15:07"));
          aa_eta((const uint8_t*)"\xec\x98\xa4\xed\x9b\x84 3:07", strlen("\xec\x98\xa4\xed\x9b\x84 3:07"), e, sizeof e); assert(!strcmp(e, "15:07"));
          aa_eta((const uint8_t*)"\xec\x98\xa4\xec\xa0\x84 12:30", strlen("\xec\x98\xa4\xec\xa0\x84 12:30"), e, sizeof e); assert(!strcmp(e, "0:30"));
          aa_eta((const uint8_t*)"ETA 09:41", strlen("ETA 09:41"), e, sizeof e); assert(!strcmp(e, "9:41"));
          aa_eta((const uint8_t*)"15:07", strlen("15:07"), e, sizeof e); assert(!strcmp(e, "15:07"));
          aa_eta((const uint8_t*)"tomorrow", strlen("tomorrow"), e, sizeof e); assert(e[0] == 0); }
        assert(!o.have_next);   /* one step only: no next */
        /* a second state with fewer lanes replaces the first one's (no pile-up) */
        aa_nav_t z; memset(&z, 0, sizeof z);
        for (int round = 0; round < 3; round++) {
            buf d0; d0.n = 0; vfield(&d0, 1, 1);
            buf l0; l0.n = 0; ld(&l0, 1, d0.b, d0.n);
            buf sx; sx.n = 0; ld(&sx, 1, m0.b, m0.n); ld(&sx, 3, l0.b, l0.n); if (round == 0) { ld(&sx, 3, l0.b, l0.n); ld(&sx, 3, l0.b, l0.n); }
            buf stx; stx.n = 0; ld(&stx, 1, sx.b, sx.n);
            aa_nav_feed(&z, 0x8006, stx.b, stx.n);
            assert(z.n_lanes == (round == 0 ? 3 : 1));
        }
    }

    /* unknown id ignored; malformed body must not crash (truncated varint) */
    aa_nav_feed(&o, 0x9999, (const uint8_t*)"\x08", 1);
    { uint8_t bad[2] = { 0x08, 0xff }; aa_nav_t j; memset(&j, 0, sizeof j); aa_nav_feed(&j, 0x8003, bad, 2); }

    printf("AA-NAV PARSER OK (maneuver=%d road_next=%s dist=%dm/%s u%d road_cur=%s lanes=%d shape=%d hl=%d)\n",
           o.maneuver_type, o.road_next, o.dist_m, o.dist_text, o.dist_unit, o.road_cur,
           o.n_lanes, o.lane[0].dir[0].shape, o.lane[0].dir[0].highlighted);
    return 0;
}
