/* aa_to_rg.h - translate parsed AA guidance (aa_nav.h) into the carplay-advanced routeguidance record, so the
 * existing, car-proven HUD renderer (hud.h, 6WA+6WB) draws Android Auto guidance UNCHANGED.
 *
 * The renderer reads a PPS-style "key::value" text record from /dev/shmem/carplaymenu-routeguidance (src/rghook.c
 * publish(), src/hud.h). Its maneuver_type is an iAP2 RouteGuidanceManeuverType (src/hudshapes.h shapeOf); its
 * dist units are iAP2 (0 km,1 mi,2 m,3 yd,4 ft). AA sends androidx Maneuver.TYPE_* and its own units, so we map.
 *
 * The AA->iAP2 maneuver map mirrors NBT-AAD's own authoritative, car-derived grouping (src/cluster/nav_msg.hpp
 * kombiDirection) but emits iAP2 codes. Turn directions are exact; roundabouts carry the exit number and angle
 * (aa_rg_type below, v0.5.14, car-checked 2026-12-13); destinations map to arrived / arrive left / arrive right.
 */
#ifndef AA_TO_RG_H
#define AA_TO_RG_H
#include "aa_nav.h"
#include <stddef.h>
extern int snprintf(char*, size_t, const char*, ...);

/* androidx Maneuver.TYPE_* -> iAP2 RouteGuidanceManeuverType (hudshapes.h). */
static int aa_man_to_iap2(int t) {
    /* androidx.car.app.navigation.model.Maneuver.TYPE_* (the AA NavigationState step maneuver uses the same numbers) */
    switch (t) {
        case 1:  return 11;   /* DEPART            -> start marker        */
        case 2:  return 5;    /* NAME_CHANGE       -> follow road (straight arrow) */
        case 36: return 3;    /* STRAIGHT          -> straight ahead      */
        case 0:  return 3;    /* UNKNOWN           -> straight ahead (an arrow, not the "change highway" picture) */
        case 7:  return 1;    /* TURN_NORMAL_LEFT  -> left                */
        case 8:  return 2;    /* TURN_NORMAL_RIGHT -> right               */
        case 5:  return 49;   /* TURN_SLIGHT_LEFT  -> slight left         */
        case 6:  return 50;   /* TURN_SLIGHT_RIGHT -> slight right        */
        case 9:  return 47;   /* TURN_SHARP_LEFT   -> sharp left          */
        case 10: return 48;   /* TURN_SHARP_RIGHT  -> sharp right         */
        case 11: case 12: return 4;        /* U_TURN_*       -> u-turn (side field) */
        case 3:  case 25: return 13;       /* KEEP_LEFT / FORK_LEFT  -> fork left   */
        case 4:  case 26: return 14;       /* KEEP_RIGHT / FORK_RIGHT-> fork right  */
        case 13: case 15: case 17: case 19: case 27: return 9;   /* ON_RAMP_* / MERGE_LEFT  -> on-ramp/merge */
        case 14: case 16: case 18: case 20: case 28: case 29: return 9;   /* ON_RAMP_* / MERGE_RIGHT / MERGE -> on-ramp/merge */
        case 21: case 23: return 22;       /* OFF_RAMP_*_LEFT  -> highway exit left  */
        case 22: case 24: return 23;       /* OFF_RAMP_*_RIGHT -> highway exit right */
        case 30: case 31: case 32: case 33: case 34: case 35:
        case 43: case 44: case 45: case 46: return 6;    /* ROUNDABOUT_* -> roundabout enter (aa_rg_type adds exit/angle) */
        case 39: case 40: return 12;       /* DESTINATION / DESTINATION_STRAIGHT -> arrived */
        case 41: return 24;                /* DESTINATION_LEFT  -> arrive left  */
        case 42: return 25;                /* DESTINATION_RIGHT -> arrive right */
        case 37: case 38: case 47: case 48: case 49: case 50: return 15;   /* FERRY_* -> ferry */
        default: return 3;                 /* anything new -> straight ahead */
    }
}

/* Roundabouts (v0.5.14, car 2026-12-13: a roundabout exit to the left drew as "enter roundabout", straight-ish).
 * AA types: clockwise 32 33 43 44 (left-hand traffic), counter-clockwise 30 31 34 35 45 46 (NBT-AAD kombiDirection).
 * exit_angle: 1..360 degrees round the ring along the direction of travel. hud.h wants the real-world exit angle
 * (0 straight on, +right, -left) and the driving side (1 = left-hand traffic: it mirrors the ring), then picks the
 * nearest 15-degree picture (+-150 max, U-turn apart). Counter-clockwise: 90 = first right = +90, 180 = 0, 270 = -90. */
static int aa_is_rb(int t) { return (t >= 30 && t <= 35) || (t >= 43 && t <= 46); }
static int aa_rb_cw(int t) { return t == 32 || t == 33 || t == 43 || t == 44; }
static int aa_rb_type(int t, int exit_number, int exit_angle) {
    if (t == 32 || t == 33) return 7;                                   /* EXIT_CW / EXIT_CCW -> exit roundabout */
    if (exit_angle >= 330) return 19;                                  /* (nearly) all the way round -> U-turn at roundabout */
    if (exit_number >= 1 && exit_number <= 19) return 27 + exit_number; /* RoundaboutExit1..19 (the exit number in the ring) */
    return 6;                                                           /* enter roundabout */
}
static int aa_rb_angle(int t, int exit_angle) {
    if (exit_angle <= 0 || exit_angle > 360) return 0;
    return aa_rb_cw(t) ? exit_angle - 180 : 180 - exit_angle;
}
/* One maneuver (current or next) -> the record's type, exit angle and driving side. */
static unsigned aa_rg_type(int t, int exit_number, int exit_angle) {
    return (unsigned)(aa_is_rb(t) ? aa_rb_type(t, exit_number, exit_angle) : aa_man_to_iap2(t));
}
static int aa_rg_angle(int t, int exit_angle) { return aa_is_rb(t) ? aa_rb_angle(t, exit_angle) : 0; }
static unsigned aa_rg_side(int t) { return aa_is_rb(t) && aa_rb_cw(t) ? 1u : 0u; }

/* AA distance unit (aa display_units: 1 m,2/3 km,4/5 mi,6 ft,7 yd) -> iAP2 units (0 km,1 mi,2 m,3 yd,4 ft). */
static int aa_unit_to_iap2(int u) {
    switch (u) { case 1: return 2; case 2: case 3: return 0; case 4: case 5: return 1; case 6: return 4; case 7: return 3; default: return 0; }
}
static const char* aa_unit_label(int u) {
    switch (u) { case 1: return "m"; case 2: case 3: return "km"; case 4: case 5: return "mi"; case 6: return "ft"; case 7: return "yd"; default: return ""; }
}
/* AA LaneDirection.Shape -> angle (deg, +right/-left) and the renderer's lane-status helper. */
static int aa_lane_angle(int shape) {
    switch (shape) { case 1: return 0; case 2: return -30; case 3: return 30; case 4: return -60; case 5: return 60;
                     case 6: return -90; case 7: return 90; case 8: return -180; case 9: return 180; default: return 0; }
}

/* Build the routeguidance record text. Returns the length written (clamped to cap-1). */
static int aa_to_rg_text(const aa_nav_t* o, char* b, size_t cap) {
    int rs = (o->active == 1) ? 1 : (o->active == 3) ? 5 : 0;   /* iAP2 route state: 1 set, 5 rerouting */
    int ms = o->have_maneuver ? 1 : 0;
    int units = aa_unit_to_iap2(o->dist_unit);
    char ds[32];
    if (o->have_dist && o->dist_text[0]) snprintf(ds, sizeof ds, "%s %s", o->dist_text, aa_unit_label(o->dist_unit));
    else ds[0] = 0;
    int k = snprintf(b, cap,
        "@routeguidance\nroute_state:n:%u\nmaneuver_state:n:%u\n"
        "dist_to_maneuver:n:%u\ndist_to_maneuver_units:n:%u\ndist_to_maneuver_string::%s\n"
        "distance_remaining:n:0\ndistance_remaining_string::\ncurrent_road::%s\ndestination::\nsource::androidauto\n",
        (unsigned)rs, (unsigned)ms, (unsigned)(o->have_dist ? o->dist_m : 0), (unsigned)units, ds,
        o->have_road_cur ? o->road_cur : "");
    if (k < 0) { if (cap) b[0] = 0; return 0; }
    if ((size_t)k >= cap) return (int)cap - 1;
    if (o->have_maneuver) {
        k += snprintf(b + k, cap - (size_t)k,
            "maneuver_index:n:0\nmaneuver_type:n:%u\nmaneuver_exit_angle:n:%d\nmaneuver_driving_side:n:%u\n"
            "maneuver_road::%s\nmaneuver_description::\nmaneuver_step_length:n:%u\n",
            aa_rg_type(o->maneuver_type, o->exit_number, o->exit_angle), aa_rg_angle(o->maneuver_type, o->exit_angle),
            aa_rg_side(o->maneuver_type), o->have_road_next ? o->road_next : "",
            (unsigned)(o->have_dist ? o->dist_m : 0));
    }
    if (o->have_next && (size_t)k < cap) {   /* the step after this one (0x8006 steps[1]): hud.h's next-turn row / lanes strip */
        k += snprintf(b + k, cap - (size_t)k,
            "next_maneuver_index:n:1\nnext_maneuver_type:n:%u\nnext_maneuver_exit_angle:n:%d\nnext_maneuver_driving_side:n:%u\n"
            "next_maneuver_step_length:n:0\nnext_maneuver_step_string::\nnext_maneuver_road::%s\n",
            aa_rg_type(o->next_type, o->next_exit_number, o->next_exit_angle), aa_rg_angle(o->next_type, o->next_exit_angle),
            aa_rg_side(o->next_type), o->road_next2);
    }
    if ((o->have_rem || o->eta_text[0]) && (size_t)k < cap) {
        char rs2[32];
        if (o->have_rem && o->rem_text[0]) snprintf(rs2, sizeof rs2, "%s %s", o->rem_text, aa_unit_label(o->rem_unit));
        else rs2[0] = 0;
        k += snprintf(b + k, cap - (size_t)k, "distance_remaining_string::%s\neta_string::%s\n", rs2, o->eta_text);
    }
    if (o->n_lanes > 0 && (size_t)k < cap) {
        k += snprintf(b + k, cap - (size_t)k, "lane_guidance_index:n:0\nlane_guidance_showing:n:1\nlanes::");
        for (int i = 0; i < o->n_lanes && (size_t)k + 24 < cap; i++) {
            int pref = 0, j;
            for (j = 0; j < o->lane[i].n; j++) if (o->lane[i].dir[j].highlighted) pref = 1;
            k += snprintf(b + k, cap - (size_t)k, "%s%d/1000/", i ? ";" : "", pref ? 2 : 0);
            for (j = 0; j < o->lane[i].n && (size_t)k + 8 < cap; j++)
                k += snprintf(b + k, cap - (size_t)k, j ? ",%d" : "%d", aa_lane_angle(o->lane[i].dir[j].shape));
        }
        if ((size_t)k < cap) k += snprintf(b + k, cap - (size_t)k, "\n");
    }
    return k;
}

#endif /* AA_TO_RG_H */
