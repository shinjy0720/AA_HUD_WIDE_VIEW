/* aa_nav.h - Android Auto channel-10 navigation parser (freestanding C, no float, no division, no STL).
 *
 * Decodes the AA nav messages (each = 2-byte big-endian id + protobuf body) that the phone sends on
 * channel 10, into the fields a turn-by-turn HUD needs. Field numbers follow the published NBT-AAD
 * schema (proto/aa_nav.proto, src/cluster/nav_msg.hpp; aasdk navigationstatus):
 *   0x8003 NavigationStatus          {1 status: 1 ACTIVE, 2 INACTIVE, 3 REROUTING}
 *   0x8006 NavigationState           {1 steps[] {1 maneuver{1 type,2 exit_number,3 exit_angle}, 2 road{1 name},
 *                                     3 lanes[]{1 direction[]{1 shape,2 is_highlighted}}, 4 cue{1 text[]}}}
 *   0x8007 NavigationCurrentPosition {1 step_distance{1 distance{1 meters,2 display_value,3 display_units}},
 *                                     3 current_road{1 name}}
 * Only the subset drawn on the cluster/HUD is extracted. Pure: no I/O, no allocation. Caller zeroes aa_nav_t.
 */
#ifndef AA_NAV_H
#define AA_NAV_H
#include <stdint.h>   /* freestanding-provided */
#include <stddef.h>   /* freestanding-provided */
/* No <string.h> (hosted, absent for the bare target). Declare what we use; signatures match the host libc so the
 * host unit tests that also include <string.h> compile fine (compatible redeclaration). */
#ifndef AA_MEM_DECLS
#define AA_MEM_DECLS
extern void* memcpy(void*, const void*, unsigned long);
extern void* memset(void*, int, unsigned long);
#endif

#define AA_ROAD_CAP 64
#define AA_DIST_CAP 16
#define AA_MAX_LANES 8
#define AA_MAX_DIRS  8

typedef struct { int shape; int highlighted; } aa_lane_dir;

typedef struct {
    int active;                     /* raw NavigationStatus: -1 unknown, 1 ACTIVE, 2 INACTIVE, 3 REROUTING */
    int have_maneuver, maneuver_type;
    int exit_number, exit_angle;    /* 0x8006 steps[0] maneuver 2 exit_number, 3 exit_angle (1..360 along travel; 0 none) */
    int have_road_next; char road_next[AA_ROAD_CAP];   /* road being turned onto (0x8006 step road)  */
    int have_road_cur;  char road_cur[AA_ROAD_CAP];    /* road currently driven (0x8007 current_road) */
    int have_dist, dist_m, dist_unit; char dist_text[AA_DIST_CAP];  /* metres / display value / unit  */
    int n_lanes;
    struct { int n; aa_lane_dir dir[AA_MAX_DIRS]; } lane[AA_MAX_LANES];
    int have_next, next_type, next_exit_number, next_exit_angle; char road_next2[AA_ROAD_CAP];          /* 0x8006 steps[1]: the maneuver after this one */
    int have_rem, rem_unit; char rem_text[AA_DIST_CAP];               /* 0x8007 destination_distances[0].distance  */
    char eta_text[12];                                                /* its estimated_time_at_arrival, if "HH:MM"  */
} aa_nav_t;

/* -- protobuf primitives (standard wire format) ------------------------------------------------- */
static int aa_rd_varint(const uint8_t* b, size_t n, size_t* p, uint64_t* out) {
    uint64_t v = 0; int shift = 0;
    while (*p < n && shift < 64) {
        uint8_t c = b[(*p)++];
        v |= (uint64_t)(c & 0x7f) << shift;
        if (!(c & 0x80)) { *out = v; return 1; }
        shift += 7;
    }
    return 0;
}

/* Find the next field (from *p) matching (field,wire). wire 0 -> *vv; wire 2 -> *sp,*sl. Skips others. */
static int aa_next(const uint8_t* b, size_t n, size_t* p, int field, int wire,
                   const uint8_t** sp, size_t* sl, uint64_t* vv) {
    while (*p < n) {
        uint64_t key; if (!aa_rd_varint(b, n, p, &key)) return 0;
        int f = (int)(key >> 3), w = (int)(key & 7);
        if (w == 0) {
            uint64_t v; if (!aa_rd_varint(b, n, p, &v)) return 0;
            if (f == field && wire == 0) { if (vv) *vv = v; return 1; }
        } else if (w == 2) {
            uint64_t len; if (!aa_rd_varint(b, n, p, &len)) return 0;
            if (*p + len > n) return 0;
            const uint8_t* s = b + *p; *p += (size_t)len;
            if (f == field && wire == 2) { if (sp) *sp = s; if (sl) *sl = (size_t)len; return 1; }
        } else if (w == 1) { if (*p + 8 > n) return 0; *p += 8; }
        else if (w == 5) { if (*p + 4 > n) return 0; *p += 4; }
        else return 0;
    }
    return 0;
}
static int aa_scan(const uint8_t* b, size_t n, int field, int wire,
                   const uint8_t** sp, size_t* sl, uint64_t* vv) {
    size_t p = 0; return aa_next(b, n, &p, field, wire, sp, sl, vv);
}
static void aa_copy(char* dst, size_t cap, const uint8_t* s, size_t n) {
    if (cap == 0) return;
    size_t k = n < cap - 1 ? n : cap - 1;
    if (k) memcpy(dst, s, k);
    dst[k] = 0;
}

/* The arrival time as the HUD shows it ("15:07"): the first "H:MM"/"HH:MM" in the phone's text, 12-hour texts made 24-hour
 * ("3:07 PM", "오후 3:07" -> 15:07; "12:30 AM", "오전 12:30" -> 0:30). Nothing usable: left empty. */
static void aa_eta(const uint8_t* s, size_t n, char* out, size_t cap) {
    out[0] = 0;
    if (cap < 6 || n > 64) return;
    int pm = 0, am = 0;
    for (size_t i = 0; i + 1 < n; i++) {
        if ((s[i] == 'P' || s[i] == 'p') && (s[i + 1] == 'M' || s[i + 1] == 'm')) pm = 1;
        if ((s[i] == 'A' || s[i] == 'a') && (s[i + 1] == 'M' || s[i + 1] == 'm')) am = 1;
        if (i + 5 < n && s[i] == 0xEC && s[i + 1] == 0x98 && s[i + 2] == 0xA4) {   /* "오" */
            if (s[i + 3] == 0xED && s[i + 4] == 0x9B && s[i + 5] == 0x84) pm = 1;  /* "후" */
            if (s[i + 3] == 0xEC && s[i + 4] == 0xA0 && s[i + 5] == 0x84) am = 1;  /* "전" */
        }
    }
    for (size_t i = 0; i + 3 < n; i++) {
        if (s[i] < '0' || s[i] > '9') continue;
        size_t j = i; int h = 0;
        while (j < n && j - i < 2 && s[j] >= '0' && s[j] <= '9') { h = h * 10 + (s[j] - '0'); j++; }
        if (j + 2 >= n || s[j] != ':' || s[j + 1] < '0' || s[j + 1] > '5' || s[j + 2] < '0' || s[j + 2] > '9') { i = j; continue; }
        if (j + 3 < n && s[j + 3] >= '0' && s[j + 3] <= '9') { i = j; continue; }
        if (pm && h < 12) h += 12;
        if (am && h == 12) h = 0;
        if (h > 23) return;
        size_t k = 0;
        if (h >= 10) out[k++] = (char)('0' + h / 10);
        out[k++] = (char)('0' + h % 10);
        out[k++] = ':'; out[k++] = (char)s[j + 1]; out[k++] = (char)s[j + 2]; out[k] = 0;
        return;
    }
}

/* -- message parsers ----------------------------------------------------------------------------- */
static void aa_parse_status(const uint8_t* b, size_t n, aa_nav_t* o) {
    uint64_t v; if (aa_scan(b, n, 1, 0, 0, 0, &v)) o->active = (int)v;
}
static void aa_parse_state(const uint8_t* b, size_t n, aa_nav_t* o) {
    const uint8_t* step; size_t sl;
    {   /* steps[1]: the next maneuver (type + road), when the phone sends more than one step */
        size_t sp = 0; const uint8_t* s0; size_t s0l; const uint8_t* s1; size_t s1l;
        o->have_next = 0; o->road_next2[0] = 0;
        if (aa_next(b, n, &sp, 1, 2, &s0, &s0l, 0) && aa_next(b, n, &sp, 1, 2, &s1, &s1l, 0)) {
            const uint8_t* m1; size_t m1l; uint64_t t1;
            o->next_exit_number = o->next_exit_angle = 0;
            if (aa_scan(s1, s1l, 1, 2, &m1, &m1l, 0) && aa_scan(m1, m1l, 1, 0, 0, 0, &t1)) {
                uint64_t en = 0, ea = 0;
                o->have_next = 1; o->next_type = (int)t1;
                if (aa_scan(m1, m1l, 2, 0, 0, 0, &en)) o->next_exit_number = (int)en;
                if (aa_scan(m1, m1l, 3, 0, 0, 0, &ea)) o->next_exit_angle = (int)ea;
            }
            const uint8_t* r1; size_t r1l; const uint8_t* nm1; size_t nm1l;
            if (aa_scan(s1, s1l, 2, 2, &r1, &r1l, 0) && aa_scan(r1, r1l, 1, 2, &nm1, &nm1l, 0)) aa_copy(o->road_next2, AA_ROAD_CAP, nm1, nm1l);
        }
    }
    if (!aa_scan(b, n, 1, 2, &step, &sl, 0)) return;           /* steps[0] */
    /* a new state replaces the step's fields (lanes used to pile up across messages: after 8 the old ones stayed) */
    o->have_maneuver = 0; o->exit_number = o->exit_angle = 0; o->have_road_next = 0; o->road_next[0] = 0; o->n_lanes = 0;
    const uint8_t* mv; size_t ml;
    if (aa_scan(step, sl, 1, 2, &mv, &ml, 0)) {                /* maneuver */
        uint64_t t; if (aa_scan(mv, ml, 1, 0, 0, 0, &t)) { o->have_maneuver = 1; o->maneuver_type = (int)t; }
        uint64_t en = 0, ea = 0;   /* roundabouts: which exit, and its angle along the direction of travel */
        if (aa_scan(mv, ml, 2, 0, 0, 0, &en)) o->exit_number = (int)en;
        if (aa_scan(mv, ml, 3, 0, 0, 0, &ea)) o->exit_angle = (int)ea;
    }
    const uint8_t* rd; size_t rl;
    if (aa_scan(step, sl, 2, 2, &rd, &rl, 0)) {                /* road { name } */
        const uint8_t* nm; size_t nl;
        if (aa_scan(rd, rl, 1, 2, &nm, &nl, 0)) { aa_copy(o->road_next, AA_ROAD_CAP, nm, nl); o->have_road_next = 1; }
    }
    size_t lp = 0; const uint8_t* ln; size_t ll;             /* lanes[] (repeated field 3) */
    while (o->n_lanes < AA_MAX_LANES && aa_next(step, sl, &lp, 3, 2, &ln, &ll, 0)) {
        size_t dp = 0; const uint8_t* dr; size_t dl; int k = 0;
        while (k < AA_MAX_DIRS && aa_next(ln, ll, &dp, 1, 2, &dr, &dl, 0)) {  /* direction[] */
            uint64_t sh = 0, hl = 0;
            aa_scan(dr, dl, 1, 0, 0, 0, &sh);
            aa_scan(dr, dl, 2, 0, 0, 0, &hl);
            o->lane[o->n_lanes].dir[k].shape = (int)sh;
            o->lane[o->n_lanes].dir[k].highlighted = (int)hl;
            k++;
        }
        o->lane[o->n_lanes].n = k; o->n_lanes++;
    }
}
static void aa_parse_position(const uint8_t* b, size_t n, aa_nav_t* o) {
    const uint8_t* sd; size_t sdl;
    if (aa_scan(b, n, 1, 2, &sd, &sdl, 0)) {                   /* step_distance */
        const uint8_t* ds; size_t dsl;
        if (aa_scan(sd, sdl, 1, 2, &ds, &dsl, 0)) {            /* distance */
            uint64_t m; if (aa_scan(ds, dsl, 1, 0, 0, 0, &m)) { o->have_dist = 1; o->dist_m = (int)m; }
            const uint8_t* dv; size_t dvl;
            if (aa_scan(ds, dsl, 2, 2, &dv, &dvl, 0)) { aa_copy(o->dist_text, AA_DIST_CAP, dv, dvl); o->have_dist = 1; }
            uint64_t u; if (aa_scan(ds, dsl, 3, 0, 0, 0, &u)) o->dist_unit = (int)u;
        }
    }
    const uint8_t* dd; size_t ddl;
    if (aa_scan(b, n, 2, 2, &dd, &ddl, 0)) {                   /* destination_distances[0] */
        const uint8_t* ds; size_t dsl;
        if (aa_scan(dd, ddl, 1, 2, &ds, &dsl, 0)) {            /* distance { meters, display_value, display_units } */
            const uint8_t* dv; size_t dvl;
            if (aa_scan(ds, dsl, 2, 2, &dv, &dvl, 0)) { aa_copy(o->rem_text, AA_DIST_CAP, dv, dvl); o->have_rem = 1; }
            uint64_t u; if (aa_scan(ds, dsl, 3, 0, 0, 0, &u)) o->rem_unit = (int)u;
        }
        const uint8_t* et; size_t etl;                         /* eta (string, the phone's own format) */
        if (aa_scan(dd, ddl, 2, 2, &et, &etl, 0)) aa_eta(et, etl, o->eta_text, sizeof o->eta_text);
    }
    const uint8_t* cr; size_t crl;
    if (aa_scan(b, n, 3, 2, &cr, &crl, 0)) {                   /* current_road { name } */
        const uint8_t* nm; size_t nl;
        if (aa_scan(cr, crl, 1, 2, &nm, &nl, 0)) { aa_copy(o->road_cur, AA_ROAD_CAP, nm, nl); o->have_road_cur = 1; }
    }
}

/* Feed one channel-10 message body (after the 2-byte id). Unknown ids are ignored. */
static void aa_nav_feed(aa_nav_t* o, uint16_t msg_id, const uint8_t* body, size_t len) {
    switch (msg_id) {
        case 0x8003: aa_parse_status(body, len, o);   break;
        case 0x8006: aa_parse_state(body, len, o);    break;
        case 0x8007: aa_parse_position(body, len, o); break;
        default: break;
    }
}

#endif /* AA_NAV_H */
