#include "pelagic_ui_internal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline float clampf_ui(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float unpack_i8_w(uint32_t word, int byte_idx) {
    int8_t s = (int8_t)((word >> (unsigned)(byte_idx * 8)) & 0xFFu);
    return (float)s * (1.0f / 64.0f);
}

// =========================================================================
// MODULAR 8-NODE BILATERAL TISSUE ANATOMY RENDERER (Cairo — Matches GPU SDF!)
// =========================================================================

static void tissue_color_rgb(uint32_t tis, float diet, const float rgb[3],
                             double* out_r, double* out_g, double* out_b) {
    double cr = rgb ? (double)rgb[0] : 0.35;
    double cg = rgb ? (double)rgb[1] : 0.80;
    double cb = rgb ? (double)rgb[2] : 0.72;
    if (tis == 0u) { // Muscle: aqua-cyan propulsion fin/tail
        *out_r = cr * 0.55 + 0.12;
        *out_g = cg * 0.55 + 0.38;
        *out_b = cb * 0.55 + 0.45;
    } else if (tis == 1u) { // Digestive / Mouth: emerald plant-feeder -> coral carnivore
        double d = (double)clampf_ui(diet, 0.0f, 1.0f);
        double mr = 0.24 + d * 0.72;
        double mg = 0.88 - d * 0.46;
        double mb = 0.46 - d * 0.24;
        *out_r = cr * 0.22 + mr * 0.78;
        *out_g = cg * 0.22 + mg * 0.78;
        *out_b = cb * 0.22 + mb * 0.78;
    } else if (tis == 2u) { // Armor: metallic silver-pearl carapace
        *out_r = 0.74; *out_g = 0.82; *out_b = 0.92;
    } else if (tis == 3u) { // Sensor: luminous cyan eye stalk
        *out_r = 0.42; *out_g = 0.90; *out_b = 1.00;
    } else if (tis == 4u) { // Storage: warm golden-amber energy sac
        *out_r = 0.96; *out_g = 0.76; *out_b = 0.26;
    } else if (tis == 6u) { // Brood / Egg Sac: warm pearlescent coral-pink
        *out_r = 0.98; *out_g = 0.56; *out_b = 0.74;
    } else { // Venom: glowing electric violet stinger
        *out_r = 0.82; *out_g = 0.34; *out_b = 1.00;
    }
}

static void draw_capsule_cairo(cairo_t* cr, double x0, double y0, double x1, double y1, double rad,
                               double r, double g, double b, double alpha, int outline) {
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    if (outline) {
        cairo_move_to(cr, x0, y0);
        cairo_line_to(cr, x1, y1);
        cairo_set_line_width(cr, rad * 2.0 + 2.2);
        cairo_set_source_rgba(cr, 0.02, 0.06, 0.11, alpha * 0.75);
        cairo_stroke(cr);
    }
    cairo_move_to(cr, x0, y0);
    cairo_line_to(cr, x1, y1);
    cairo_set_line_width(cr, fmax(1.2, rad * 2.0));
    cairo_set_source_rgba(cr, r, g, b, alpha);
    cairo_stroke(cr);
}

static void draw_sensor_eye_cairo(cairo_t* cr, double ex, double ey, double dir_ang,
                                  double rad_px, double alpha) {
    double er = fmax(2.0, rad_px * 0.88);
    cairo_arc(cr, ex, ey, er, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, 0.98, 0.98, 0.93, alpha);
    cairo_fill(cr);

    double px = ex + cos(dir_ang) * er * 0.26;
    double py = ey + sin(dir_ang) * er * 0.26;
    cairo_arc(cr, px, py, er * 0.46, 0.0, 2.0 * M_PI);
    cairo_set_source_rgba(cr, 0.04, 0.06, 0.11, alpha);
    cairo_fill(cr);

    if (er >= 3.0) {
        cairo_arc(cr, px - er * 0.16, py - er * 0.16, er * 0.17, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, alpha * 0.88);
        cairo_fill(cr);
    }
}

void draw_modular_body_animated(
    cairo_t* cr, double cx, double cy, double scale_px,
    const uint32_t body8[8], float diet, const float rgb[3], double alpha, float phase
) {
    if (!cr || !body8 || scale_px <= 0.5 || alpha <= 0.001) return;

    double rest_x[8], rest_y[8], rest_a[8];
    double nx[8], ny[8], na[8];
    double sx0[8], sy0[8], sx1[8], sy1[8], sa[8];
    int active[8];
    memset(rest_x, 0, sizeof(rest_x));
    memset(rest_y, 0, sizeof(rest_y));
    memset(rest_a, 0, sizeof(rest_a));
    memset(nx, 0, sizeof(nx));
    memset(ny, 0, sizeof(ny));
    memset(na, 0, sizeof(na));
    memset(sx0, 0, sizeof(sx0));
    memset(sy0, 0, sizeof(sy0));
    memset(sx1, 0, sizeof(sx1));
    memset(sy1, 0, sizeof(sy1));
    memset(sa, 0, sizeof(sa));
    memset(active, 0, sizeof(active));

    // Smooth dual-phase travelling swim wave (strictly zero when phase == 0.0f)
    double j0 = (phase != 0.0f) ? (0.34 * sin((double)phase)) : 0.0;
    double j1 = (phase != 0.0f) ? (0.34 * sin((double)phase - 1.1)) : 0.0;

    // Pass 1: Rest-pose forward kinematics for stable centering (prevents jitter while swimming!)
    // + animated forward kinematics for live undulating segments
    double min_x = 0.0, max_x = 0.0, min_y = 0.0, max_y = 0.0;
    for (int k = 0; k < 8; k++) {
        uint32_t nd = body8[k];
        uint32_t par = nd & 7u;
        int is_act = (k == 0) ? 1 : ((int)par < k && active[par]);
        active[k] = is_act;
        if (!is_act) continue;

        uint32_t tis = (nd >> 3u) & 7u;
        double ang = ((double)((nd >> 6u) & 63u) - 32.0) * 0.098175;
        double len = 0.18 + (double)((nd >> 12u) & 31u) * 0.024;
        double rad = 0.09 + (double)((nd >> 17u) & 31u) * 0.011;
        int sym = (k > 0) ? (int)((nd >> 22u) & 1u) : 0;
        uint32_t jch = (nd >> 23u) & 1u;

        double raw_j = (jch == 0u) ? j0 : j1;
        double flex = (tis == 0u) ? 0.82 : ((tis == 2u) ? 0.14 : 0.32);
        double bend = raw_j * flex;

        if (k == 0) {
            rest_x[0] = 0.0; rest_y[0] = 0.0; rest_a[0] = 0.0;
            nx[0] = 0.0; ny[0] = 0.0; na[0] = (phase != 0.0f) ? (j0 * 0.08) : 0.0;
            if (-len * 0.5 - rad < min_x) min_x = -len * 0.5 - rad;
            if ( len * 0.5 + rad > max_x) max_x =  len * 0.5 + rad;
            if (-rad < min_y) min_y = -rad;
            if ( rad > max_y) max_y =  rad;
        } else {
            // Rest pose bounds
            rest_a[k] = rest_a[par] + ang;
            rest_x[k] = rest_x[par] + cos(rest_a[k]) * len;
            rest_y[k] = rest_y[par] + sin(rest_a[k]) * len;
            if (rest_x[k] - rad < min_x) min_x = rest_x[k] - rad;
            if (rest_x[k] + rad > max_x) max_x = rest_x[k] + rad;
            if (rest_y[k] - rad < min_y) min_y = rest_y[k] - rad;
            if (rest_y[k] + rad > max_y) max_y = rest_y[k] + rad;

            // Animated pose
            na[k] = na[par] + ang + bend;
            nx[k] = nx[par] + cos(na[k]) * len;
            ny[k] = ny[par] + sin(na[k]) * len;

            if (sym) {
                double r_ar = -(rest_a[par] + ang);
                double r_txr = rest_x[par] + cos(r_ar) * len;
                double r_tyr = -rest_y[par] + sin(r_ar) * len;
                if (r_txr - rad < min_x) min_x = r_txr - rad;
                if (r_txr + rad > max_x) max_x = r_txr + rad;
                if (r_tyr - rad < min_y) min_y = r_tyr - rad;
                if (r_tyr + rad > max_y) max_y = r_tyr + rad;

                double n_ar = -(na[par] + ang) + bend * 0.65;
                sa[k]  = n_ar;
                sx0[k] = nx[par];
                sy0[k] = -ny[par];
                sx1[k] = nx[par] + cos(n_ar) * len;
                sy1[k] = -ny[par] + sin(n_ar) * len;
            }
        }
    }

    double pad_mult = (phase != 0.0f) ? 1.08 : 1.00;
    double span = fmax(0.85, fmax(max_x - min_x, max_y - min_y) * pad_mult);
    double sc = scale_px / span;
    double ox = cx - (min_x + max_x) * 0.5 * sc;
    double oy = cy - (min_y + max_y) * 0.5 * sc;

    // Pass 2: Translucent webbed muscle fin membranes underneath
    for (int k = 1; k < 8; k++) {
        if (!active[k]) continue;
        uint32_t nd = body8[k];
        uint32_t tis = (nd >> 3u) & 7u;
        if (tis != 0u) continue;
        uint32_t par = nd & 7u;
        double rad = (0.09 + (double)((nd >> 17u) & 31u) * 0.011) * 1.48;
        int sym = (int)((nd >> 22u) & 1u);
        double tr, tg, tb;
        tissue_color_rgb(0u, diet, rgb, &tr, &tg, &tb);
        draw_capsule_cairo(cr, ox + nx[par] * sc, oy + ny[par] * sc,
                           ox + nx[k] * sc, oy + ny[k] * sc,
                           rad * sc, tr, tg, tb, alpha * 0.34, 0);
        if (sym) {
            draw_capsule_cairo(cr, ox + sx0[k] * sc, oy + sy0[k] * sc,
                               ox + sx1[k] * sc, oy + sy1[k] * sc,
                               rad * sc, tr, tg, tb, alpha * 0.34, 0);
        }
    }

    // Pass 3: Solid tissue capsules + venom aura + armor ridge + storage core + sensor eyes
    for (int k = 0; k < 8; k++) {
        if (!active[k]) continue;
        uint32_t nd = body8[k];
        uint32_t par = nd & 7u;
        uint32_t tis = (nd >> 3u) & 7u;
        double len = 0.18 + (double)((nd >> 12u) & 31u) * 0.024;
        double rad = 0.09 + (double)((nd >> 17u) & 31u) * 0.011;
        int sym = (k > 0) ? (int)((nd >> 22u) & 1u) : 0;
        double tr, tg, tb;
        tissue_color_rgb(tis, diet, rgb, &tr, &tg, &tb);

        double x0, y0, x1, y1;
        if (k == 0) {
            double c0 = cos(na[0]), s0 = sin(na[0]);
            double hl = len * 0.45 * sc;
            x0 = ox - c0 * hl; y0 = oy - s0 * hl;
            x1 = ox + c0 * hl; y1 = oy + s0 * hl;
        } else {
            x0 = ox + nx[par] * sc; y0 = oy + ny[par] * sc;
            x1 = ox + nx[k] * sc;   y1 = oy + ny[k] * sc;
        }

        if (tis == 5u) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 1.58,
                               0.78, 0.24, 1.0, alpha * 0.30, 0);
        }
        draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc, tr, tg, tb, alpha * 0.96, scale_px > 26.0);
        if (tis == 2u && scale_px > 24.0) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 0.45,
                               0.96, 0.98, 1.0, alpha * 0.56, 0);
        } else if (tis == 4u && scale_px > 24.0) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 0.46,
                               1.0, 0.92, 0.56, alpha * 0.48, 0);
        } else if (tis == 6u && scale_px > 24.0) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 0.48,
                               1.0, 0.86, 0.92, alpha * 0.58, 0);
        }
        if (tis == 3u) {
            draw_sensor_eye_cairo(cr, x1, y1, na[k], rad * sc, alpha);
        }

        if (sym) {
            double rx0 = ox + sx0[k] * sc;
            double ry0 = oy + sy0[k] * sc;
            double rx1 = ox + sx1[k] * sc;
            double ry1 = oy + sy1[k] * sc;
            if (tis == 5u) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 1.58,
                                   0.78, 0.24, 1.0, alpha * 0.30, 0);
            }
            draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc, tr, tg, tb, alpha * 0.96, scale_px > 26.0);
            if (tis == 2u && scale_px > 24.0) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 0.45,
                                   0.96, 0.98, 1.0, alpha * 0.56, 0);
            } else if (tis == 4u && scale_px > 24.0) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 0.46,
                                   1.0, 0.92, 0.56, alpha * 0.48, 0);
            } else if (tis == 6u && scale_px > 24.0) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 0.48,
                                   1.0, 0.86, 0.92, alpha * 0.58, 0);
            }
            if (tis == 3u) {
                draw_sensor_eye_cairo(cr, rx1, ry1, sa[k], rad * sc, alpha);
            }
        }
    }
}

void draw_modular_body_cairo(
    cairo_t* cr, double cx, double cy, double scale_px,
    const uint32_t body8[8], float diet, const float rgb[3], double alpha
) {
    draw_modular_body_animated(cr, cx, cy, scale_px, body8, diet, rgb, alpha, 0.0f);
}

typedef struct BodyFkPose {
    double rest_x[8], rest_y[8], rest_a[8];
    double nx[8], ny[8], na[8];
    double sx0[8], sy0[8], sx1[8], sy1[8], sa[8];
    int    active[8];
    double min_x, max_x, min_y, max_y;
} BodyFkPose;

static void compute_body_fk_pose(const uint32_t body8[8], float phase, BodyFkPose* out) {
    memset(out, 0, sizeof(*out));
    double j0 = (phase != 0.0f) ? (0.34 * sin((double)phase)) : 0.0;
    double j1 = (phase != 0.0f) ? (0.34 * sin((double)phase - 1.1)) : 0.0;

    for (int k = 0; k < 8; k++) {
        uint32_t nd = body8[k];
        uint32_t par = nd & 7u;
        int is_act = (k == 0) ? 1 : ((int)par < k && out->active[par]);
        out->active[k] = is_act;
        if (!is_act) continue;

        uint32_t tis = (nd >> 3u) & 7u;
        double ang = ((double)((nd >> 6u) & 63u) - 32.0) * 0.098175;
        double len = 0.18 + (double)((nd >> 12u) & 31u) * 0.024;
        double rad = 0.09 + (double)((nd >> 17u) & 31u) * 0.011;
        int sym = (k > 0) ? (int)((nd >> 22u) & 1u) : 0;
        uint32_t jch = (nd >> 23u) & 1u;

        double raw_j = (jch == 0u) ? j0 : j1;
        double flex = (tis == 0u) ? 0.82 : ((tis == 2u) ? 0.14 : 0.32);
        double bend = raw_j * flex;

        if (k == 0) {
            out->rest_x[0] = 0.0; out->rest_y[0] = 0.0; out->rest_a[0] = 0.0;
            out->nx[0] = 0.0; out->ny[0] = 0.0;
            out->na[0] = (phase != 0.0f) ? (j0 * 0.08) : 0.0;
            if (-len * 0.5 - rad < out->min_x) out->min_x = -len * 0.5 - rad;
            if ( len * 0.5 + rad > out->max_x) out->max_x =  len * 0.5 + rad;
            if (-rad < out->min_y) out->min_y = -rad;
            if ( rad > out->max_y) out->max_y =  rad;
        } else {
            out->rest_a[k] = out->rest_a[par] + ang;
            out->rest_x[k] = out->rest_x[par] + cos(out->rest_a[k]) * len;
            out->rest_y[k] = out->rest_y[par] + sin(out->rest_a[k]) * len;
            if (out->rest_x[k] - rad < out->min_x) out->min_x = out->rest_x[k] - rad;
            if (out->rest_x[k] + rad > out->max_x) out->max_x = out->rest_x[k] + rad;
            if (out->rest_y[k] - rad < out->min_y) out->min_y = out->rest_y[k] - rad;
            if (out->rest_y[k] + rad > out->max_y) out->max_y = out->rest_y[k] + rad;

            out->na[k] = out->na[par] + ang + bend;
            out->nx[k] = out->nx[par] + cos(out->na[k]) * len;
            out->ny[k] = out->ny[par] + sin(out->na[k]) * len;

            if (sym) {
                double r_ar  = -(out->rest_a[par] + ang);
                double r_txr = out->rest_x[par] + cos(r_ar) * len;
                double r_tyr = -out->rest_y[par] + sin(r_ar) * len;
                if (r_txr - rad < out->min_x) out->min_x = r_txr - rad;
                if (r_txr + rad > out->max_x) out->max_x = r_txr + rad;
                if (r_tyr - rad < out->min_y) out->min_y = r_tyr - rad;
                if (r_tyr + rad > out->max_y) out->max_y = r_tyr + rad;

                double n_ar = -(out->na[par] + ang) + bend * 0.65;
                out->sa[k]  = n_ar;
                out->sx0[k] = out->nx[par];
                out->sy0[k] = -out->ny[par];
                out->sx1[k] = out->nx[par] + cos(n_ar) * len;
                out->sy1[k] = -out->ny[par] + sin(n_ar) * len;
            }
        }
    }
}

static void trace_capsule_contour(cairo_t* cr, double x0, double y0, double x1, double y1, double rad) {
    double dx = x1 - x0;
    double dy = y1 - y0;
    double d = hypot(dx, dy);
    if (rad < 1.0) rad = 1.0;
    cairo_new_sub_path(cr);
    if (d < 0.25) {
        cairo_arc(cr, x0, y0, rad, 0.0, 2.0 * M_PI);
    } else {
        double ang = atan2(dy, dx);
        cairo_arc(cr, x1, y1, rad, ang - M_PI * 0.5, ang + M_PI * 0.5);
        cairo_arc(cr, x0, y0, rad, ang + M_PI * 0.5, ang + M_PI * 1.5);
    }
    cairo_close_path(cr);
}

static void draw_diff_ghost_capsule(
    cairo_t* cr, double x0, double y0, double x1, double y1, double rad, double alpha
) {
    static const double dashes[2] = { 3.5, 2.5 };
    cairo_save(cr);
    trace_capsule_contour(cr, x0, y0, x1, y1, rad);
    cairo_set_source_rgba(cr, 1.0, 0.36, 0.44, 0.14 * alpha);
    cairo_fill_preserve(cr);
    cairo_set_dash(cr, dashes, 2, 0.0);
    cairo_set_line_width(cr, 1.35);
    cairo_set_source_rgba(cr, 1.0, 0.36, 0.44, 0.45 * alpha);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void draw_diff_halo_capsule(
    cairo_t* cr, double x0, double y0, double x1, double y1, double rad,
    double r, double g, double b, double alpha
) {
    cairo_save(cr);
    trace_capsule_contour(cr, x0, y0, x1, y1, rad + 1.4);
    cairo_set_line_width(cr, 3.6);
    cairo_set_source_rgba(cr, r, g, b, 0.24 * alpha);
    cairo_stroke_preserve(cr);
    cairo_set_line_width(cr, 1.55);
    cairo_set_source_rgba(cr, r, g, b, alpha);
    cairo_stroke(cr);
    cairo_restore(cr);
}

void draw_modular_body_diff(
    cairo_t* cr, double cx, double cy, double scale_px,
    const uint32_t ref_body[8], const uint32_t cur_body[8],
    float diet, const float rgb[3], double alpha, float phase
) {
    if (!cr || !cur_body || scale_px <= 0.5 || alpha <= 0.001) return;
    if (!ref_body) {
        draw_modular_body_animated(cr, cx, cy, scale_px, cur_body, diet, rgb, alpha, phase);
        return;
    }

    BodyFkPose ref_p, cur_p;
    compute_body_fk_pose(ref_body, phase, &ref_p);
    compute_body_fk_pose(cur_body, phase, &cur_p);

    // Union bounding box so ghost lost limbs and evolved limbs share an exact frame!
    double min_x = fmin(ref_p.min_x, cur_p.min_x);
    double max_x = fmax(ref_p.max_x, cur_p.max_x);
    double min_y = fmin(ref_p.min_y, cur_p.min_y);
    double max_y = fmax(ref_p.max_y, cur_p.max_y);

    double pad_mult = (phase != 0.0f) ? 1.08 : 1.00;
    double span = fmax(0.85, fmax(max_x - min_x, max_y - min_y) * pad_mult);
    double sc = scale_px / span;
    double ox = cx - (min_x + max_x) * 0.5 * sc;
    double oy = cy - (min_y + max_y) * 0.5 * sc;

    // Pass 1: Lost ancestral segments (active in ref_body, inactive in cur_body) as dashed crimson-rose ghosts
    for (int k = 0; k < 8; k++) {
        if (!ref_p.active[k]) continue;
        uint32_t nd = ref_body[k];
        uint32_t par = nd & 7u;
        double len = 0.18 + (double)((nd >> 12u) & 31u) * 0.024;
        double rad = 0.09 + (double)((nd >> 17u) & 31u) * 0.011;
        int ref_sym = (k > 0) ? (int)((nd >> 22u) & 1u) : 0;
        int cur_sym = (k > 0 && cur_p.active[k]) ? (int)((cur_body[k] >> 22u) & 1u) : 0;

        if (!cur_p.active[k]) {
            double x0, y0, x1, y1;
            if (k == 0) {
                double c0 = cos(ref_p.na[0]), s0 = sin(ref_p.na[0]);
                double hl = len * 0.45 * sc;
                x0 = ox - c0 * hl; y0 = oy - s0 * hl;
                x1 = ox + c0 * hl; y1 = oy + s0 * hl;
            } else {
                x0 = ox + ref_p.nx[par] * sc; y0 = oy + ref_p.ny[par] * sc;
                x1 = ox + ref_p.nx[k] * sc;   y1 = oy + ref_p.ny[k] * sc;
            }
            draw_diff_ghost_capsule(cr, x0, y0, x1, y1, rad * sc, alpha);
            if (ref_sym) {
                draw_diff_ghost_capsule(cr, ox + ref_p.sx0[k] * sc, oy + ref_p.sy0[k] * sc,
                                        ox + ref_p.sx1[k] * sc, oy + ref_p.sy1[k] * sc,
                                        rad * sc, alpha);
            }
        } else if (ref_sym && !cur_sym) {
            // Bilateral mirror branch was lost while primary limb remained
            draw_diff_ghost_capsule(cr, ox + ref_p.sx0[k] * sc, oy + ref_p.sy0[k] * sc,
                                    ox + ref_p.sx1[k] * sc, oy + ref_p.sy1[k] * sc,
                                    rad * sc, alpha);
        }
    }

    // Pass 2: Translucent webbed muscle fin membranes underneath cur_body
    for (int k = 1; k < 8; k++) {
        if (!cur_p.active[k]) continue;
        uint32_t nd = cur_body[k];
        uint32_t tis = (nd >> 3u) & 7u;
        if (tis != 0u) continue;
        uint32_t par = nd & 7u;
        double rad = (0.09 + (double)((nd >> 17u) & 31u) * 0.011) * 1.48;
        int sym = (int)((nd >> 22u) & 1u);
        double tr, tg, tb;
        tissue_color_rgb(0u, diet, rgb, &tr, &tg, &tb);
        draw_capsule_cairo(cr, ox + cur_p.nx[par] * sc, oy + cur_p.ny[par] * sc,
                           ox + cur_p.nx[k] * sc, oy + cur_p.ny[k] * sc,
                           rad * sc, tr, tg, tb, alpha * 0.34, 0);
        if (sym) {
            draw_capsule_cairo(cr, ox + cur_p.sx0[k] * sc, oy + cur_p.sy0[k] * sc,
                               ox + cur_p.sx1[k] * sc, oy + cur_p.sy1[k] * sc,
                               rad * sc, tr, tg, tb, alpha * 0.34, 0);
        }
    }

    // Pass 3: Solid tissue capsules + venom aura + armor ridge + storage core + sensor eyes
    for (int k = 0; k < 8; k++) {
        if (!cur_p.active[k]) continue;
        uint32_t nd = cur_body[k];
        uint32_t par = nd & 7u;
        uint32_t tis = (nd >> 3u) & 7u;
        double len = 0.18 + (double)((nd >> 12u) & 31u) * 0.024;
        double rad = 0.09 + (double)((nd >> 17u) & 31u) * 0.011;
        int sym = (k > 0) ? (int)((nd >> 22u) & 1u) : 0;
        double tr, tg, tb;
        tissue_color_rgb(tis, diet, rgb, &tr, &tg, &tb);

        double x0, y0, x1, y1;
        if (k == 0) {
            double c0 = cos(cur_p.na[0]), s0 = sin(cur_p.na[0]);
            double hl = len * 0.45 * sc;
            x0 = ox - c0 * hl; y0 = oy - s0 * hl;
            x1 = ox + c0 * hl; y1 = oy + s0 * hl;
        } else {
            x0 = ox + cur_p.nx[par] * sc; y0 = oy + cur_p.ny[par] * sc;
            x1 = ox + cur_p.nx[k] * sc;   y1 = oy + cur_p.ny[k] * sc;
        }

        if (tis == 5u) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 1.58,
                               0.78, 0.24, 1.0, alpha * 0.30, 0);
        }
        draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc, tr, tg, tb, alpha * 0.96, scale_px > 26.0);
        if (tis == 2u && scale_px > 24.0) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 0.45,
                               0.96, 0.98, 1.0, alpha * 0.56, 0);
        } else if (tis == 4u && scale_px > 24.0) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 0.46,
                               1.0, 0.92, 0.56, alpha * 0.48, 0);
        } else if (tis == 6u && scale_px > 24.0) {
            draw_capsule_cairo(cr, x0, y0, x1, y1, rad * sc * 0.48,
                               1.0, 0.86, 0.92, alpha * 0.58, 0);
        }
        if (tis == 3u) {
            draw_sensor_eye_cairo(cr, x1, y1, cur_p.na[k], rad * sc, alpha);
        }

        if (sym) {
            double rx0 = ox + cur_p.sx0[k] * sc;
            double ry0 = oy + cur_p.sy0[k] * sc;
            double rx1 = ox + cur_p.sx1[k] * sc;
            double ry1 = oy + cur_p.sy1[k] * sc;
            if (tis == 5u) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 1.58,
                                   0.78, 0.24, 1.0, alpha * 0.30, 0);
            }
            draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc, tr, tg, tb, alpha * 0.96, scale_px > 26.0);
            if (tis == 2u && scale_px > 24.0) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 0.45,
                                   0.96, 0.98, 1.0, alpha * 0.56, 0);
            } else if (tis == 4u && scale_px > 24.0) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 0.46,
                                   1.0, 0.92, 0.56, alpha * 0.48, 0);
            } else if (tis == 6u && scale_px > 24.0) {
                draw_capsule_cairo(cr, rx0, ry0, rx1, ry1, rad * sc * 0.48,
                                   1.0, 0.86, 0.92, alpha * 0.58, 0);
            }
            if (tis == 3u) {
                draw_sensor_eye_cairo(cr, rx1, ry1, cur_p.sa[k], rad * sc, alpha);
            }
        }
    }

    // Pass 4: Diff glow halos on newly evolved (emerald-cyan) and tissue/symmetry swapped (amber-gold) nodes
    for (int k = 0; k < 8; k++) {
        if (!cur_p.active[k]) continue;
        uint32_t nd = cur_body[k];
        uint32_t par = nd & 7u;
        uint32_t cur_tis = (nd >> 3u) & 7u;
        uint32_t ref_tis = (ref_body[k] >> 3u) & 7u;
        int cur_sym = (k > 0) ? (int)((nd >> 22u) & 1u) : 0;
        int ref_sym = (k > 0 && ref_p.active[k]) ? (int)((ref_body[k] >> 22u) & 1u) : 0;

        int is_new  = !ref_p.active[k];
        int is_swap = (!is_new) && (cur_tis != ref_tis || cur_sym != ref_sym);
        if (!is_new && !is_swap) continue;

        double hr = is_new ? 0.24 : 1.00;
        double hg = is_new ? 1.00 : 0.84;
        double hb = is_new ? 0.64 : 0.28;
        double ha = (is_new ? 0.92 : 0.90) * alpha;

        double len = 0.18 + (double)((nd >> 12u) & 31u) * 0.024;
        double rad = 0.09 + (double)((nd >> 17u) & 31u) * 0.011;
        double x0, y0, x1, y1;
        if (k == 0) {
            double c0 = cos(cur_p.na[0]), s0 = sin(cur_p.na[0]);
            double hl = len * 0.45 * sc;
            x0 = ox - c0 * hl; y0 = oy - s0 * hl;
            x1 = ox + c0 * hl; y1 = oy + s0 * hl;
        } else {
            x0 = ox + cur_p.nx[par] * sc; y0 = oy + cur_p.ny[par] * sc;
            x1 = ox + cur_p.nx[k] * sc;   y1 = oy + cur_p.ny[k] * sc;
        }

        draw_diff_halo_capsule(cr, x0, y0, x1, y1, rad * sc, hr, hg, hb, ha);
        if (cur_sym) {
            double mhr = (is_new || (!ref_sym && cur_sym)) ? 0.24 : 1.00;
            double mhg = (is_new || (!ref_sym && cur_sym)) ? 1.00 : 0.84;
            double mhb = (is_new || (!ref_sym && cur_sym)) ? 0.64 : 0.28;
            double mha = ((is_new || (!ref_sym && cur_sym)) ? 0.92 : 0.90) * alpha;
            draw_diff_halo_capsule(cr, ox + cur_p.sx0[k] * sc, oy + cur_p.sy0[k] * sc,
                                   ox + cur_p.sx1[k] * sc, oy + cur_p.sy1[k] * sc,
                                   rad * sc, mhr, mhg, mhb, mha);
        }
    }
}

// =========================================================================
// PHYSIOLOGICAL ENERGY LEDGER ESTIMATOR (Exact Match to GPU Physics!)
// =========================================================================

typedef struct EnergyLedger {
    float max_e;
    float cur_e;
    float stor_cap;
    float sens_gain;
    float vis_mult;
    float fin_size;
    float upkeep_mult;
} EnergyLedger;

static EnergyLedger compute_energy_ledger(const uint32_t body8[8]) {
    EnergyLedger el;
    memset(&el, 0, sizeof(el));

    float v_sens = 0.0f, v_stor = 0.0f, v_mus = 0.0f;
    uint32_t act_mask = 1u;
    for (int k = 0; k < 8; k++) {
        uint32_t nd = body8[k];
        uint32_t par = nd & 7u;
        int is_act = (k == 0) ? 1 : ((int)par < k && ((act_mask >> par) & 1u) != 0u);
        if (!is_act) continue;
        act_mask |= (1u << (unsigned)k);
        uint32_t tis = (nd >> 3u) & 7u;
        float len = 0.18f + (float)((nd >> 12u) & 31u) * 0.024f;
        float rad = 0.09f + (float)((nd >> 17u) & 31u) * 0.011f;
        float sym = (k > 0 && ((nd >> 22u) & 1u) != 0u) ? 2.0f : 1.0f;
        float vol = len * rad * (rad + 0.12f) * sym;
        float ang_rel = ((float)((nd >> 6u) & 63u) - 32.0f) * 0.098175f;
        float ca = cosf(ang_rel);
        float sa = fabsf(sinf(ang_rel));

        if (tis == 0u) {
            float rear_w = fmaxf(0.0f, -ca) * 0.65f + 0.70f;
            float lat_w  = sa * 0.35f;
            v_mus += vol * (rear_w + lat_w);
        } else if (tis == 3u) {
            float eye_w = fmaxf(0.0f, ca) * 0.45f + 0.75f;
            v_sens += vol * eye_w;
        } else if (tis == 4u) {
            v_stor += vol;
        }
    }

    el.sens_gain = clampf_ui(v_sens * 9.50f, 0.0f, 1.0f);
    el.stor_cap  = clampf_ui(v_stor * 7.50f, 0.0f, 1.0f);
    el.fin_size  = clampf_ui(v_mus * 3.45f + 0.18f, 0.18f, 1.55f);

    float body_scale = (g_ui.sel_size > 0.05f) ? g_ui.sel_size : 0.80f;
    el.max_e = body_scale * (1.75f + el.stor_cap * 1.85f);
    el.cur_e = el.max_e * clampf_ui(g_ui.sel_energy_frac, 0.0f, 1.0f);
    el.vis_mult = 1.0f + el.sens_gain * 0.85f;

    float trait_cost = 1.0f
        + g_ui.sel_arm * 0.48f
        + g_ui.sel_jaw * 0.18f
        + g_ui.sel_tox * 0.42f
        + el.fin_size  * 0.14f;
    float upk_scale = (g_ui.lab_val[LAB_UPKEEP] > 0.01f) ? g_ui.lab_val[LAB_UPKEEP] : 1.0f;
    el.upkeep_mult = body_scale * sqrtf(body_scale) * trait_cost * upk_scale;
    return el;
}

// =========================================================================
// REAL 16-NEURON INT8 CTRNN INTERACTIVE BRAIN PROBE & CONNECTOME
// =========================================================================

static float    s_brain_hist[16][48];
static int      s_brain_hist_head   = 0;
static int      s_brain_hist_count  = 0;
static uint32_t s_brain_hist_uid    = 0u;
static int32_t  s_brain_hist_gid    = -1;
static float    s_brain_hist_last_t = -1.0f;
static int      s_pinned_neuron     = -1;
static int      s_pinned_sensor     = -1;

// Cached neuron & sensor coordinates + label hit rects for exact click pinning in handle_inspector_mouse()
static double   s_neuron_x[16];
static double   s_neuron_y[16];
static double   s_sensor_x[16];
static double   s_sensor_y[16];
static Rect     s_motor_row_r[9];
static Rect     s_sensor_row_r[16];
static int      s_connectome_valid  = 0;

static void reset_brain_probe_if_switched(void) {
    int switched = (g_ui.sel_uid != s_brain_hist_uid)
                || (g_ui.sel_uid == 0u && g_ui.sel_global_id != s_brain_hist_gid);
    if (switched) {
        memset(s_brain_hist, 0, sizeof(s_brain_hist));
        s_brain_hist_head   = 0;
        s_brain_hist_count  = 0;
        s_brain_hist_uid    = g_ui.sel_uid;
        s_brain_hist_gid    = g_ui.sel_global_id;
        s_brain_hist_last_t = -1.0f;
        s_pinned_neuron     = -1;
        s_pinned_sensor     = -1;
    }
}

static void update_brain_probe_history(void) {
    reset_brain_probe_if_switched();
    float dt = g_ui.anim_time_s - s_brain_hist_last_t;
    if (s_brain_hist_count == 0 || s_brain_hist_last_t < 0.0f || dt < 0.0f || dt >= 0.04f) {
        for (int i = 0; i < 16; i++) {
            s_brain_hist[i][s_brain_hist_head] = clampf_ui(g_ui.sel_brain[i], -1.0f, 1.0f);
        }
        s_brain_hist_head = (s_brain_hist_head + 1) % 48;
        if (s_brain_hist_count < 48) s_brain_hist_count++;
        s_brain_hist_last_t = g_ui.anim_time_s;
    }
}

static int find_hit_node(const double* nx, const double* ny, int count, double mx, double my, double hit_r) {
    int best = -1;
    double best_d2 = hit_r * hit_r;
    for (int i = 0; i < count; i++) {
        double dx = mx - nx[i];
        double dy = my - ny[i];
        double d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

static void draw_synapse_bezier(
    cairo_t* cr, double x0, double y0, double cp1x, double cp1y,
    double cp2x, double cp2y, double x1, double y1,
    double lw, double r, double g, double b, double alpha,
    int glow, int with_arrow, double dst_rad
) {
    if (glow) {
        cairo_move_to(cr, x0, y0);
        cairo_curve_to(cr, cp1x, cp1y, cp2x, cp2y, x1, y1);
        cairo_set_line_width(cr, lw + 2.2);
        cairo_set_source_rgba(cr, r, g, b, alpha * 0.22);
        cairo_stroke(cr);
    }

    cairo_move_to(cr, x0, y0);
    cairo_curve_to(cr, cp1x, cp1y, cp2x, cp2y, x1, y1);
    cairo_set_line_width(cr, lw);
    cairo_set_source_rgba(cr, r, g, b, alpha);
    cairo_stroke(cr);

    if (with_arrow) {
        double chord = hypot(x1 - x0, y1 - y0);
        double back = dst_rad + 4.2;
        double t = (chord > 1.0) ? (1.0 - back / chord) : 0.74;
        if (t > 0.88) t = 0.88;
        if (t < 0.56) t = 0.56;
        double u = 1.0 - t;
        double ax = u * u * u * x0 + 3.0 * u * u * t * cp1x + 3.0 * u * t * t * cp2x + t * t * t * x1;
        double ay = u * u * u * y0 + 3.0 * u * u * t * cp1y + 3.0 * u * t * t * cp2y + t * t * t * y1;
        double tx = 3.0 * u * u * (cp1x - x0) + 6.0 * u * t * (cp2x - cp1x) + 3.0 * t * t * (x1 - cp2x);
        double ty = 3.0 * u * u * (cp1y - y0) + 6.0 * u * t * (cp2y - cp1y) + 3.0 * t * t * (y1 - cp2y);
        double ang = atan2(ty, tx);

        double ah = 5.0;
        double spread = 0.48;
        cairo_move_to(cr, ax, ay);
        cairo_line_to(cr, ax - cos(ang - spread) * ah, ay - sin(ang - spread) * ah);
        cairo_line_to(cr, ax - cos(ang + spread) * ah, ay - sin(ang + spread) * ah);
        cairo_close_path(cr);
        cairo_set_source_rgba(cr, r, g, b, fmin(1.0, alpha + 0.14));
        cairo_fill(cr);
    }
}

static void draw_directed_synapse(
    cairo_t* cr, double x0, double y0, double x1, double y1,
    int same_col, double col_bow_dir,
    double lw, double r, double g, double b, double alpha,
    int glow, int with_arrow, double dst_rad
) {
    double cp1x, cp1y, cp2x, cp2y;
    if (same_col) {
        double span = fabs(y1 - y0);
        double bow = (18.0 + span * 0.24) * col_bow_dir;
        cp1x = x0 + bow;
        cp1y = y0 + (y1 - y0) * 0.26;
        cp2x = x1 + bow;
        cp2y = y0 + (y1 - y0) * 0.74;
    } else {
        double dx = x1 - x0;
        cp1x = x0 + dx * 0.46;
        cp1y = y0;
        cp2x = x1 - dx * 0.46;
        cp2y = y1;
    }
    draw_synapse_bezier(cr, x0, y0, cp1x, cp1y, cp2x, cp2y, x1, y1,
                        lw, r, g, b, alpha, glow, with_arrow, dst_rad);
}

static void draw_probe_sparkline(cairo_t* cr, double sp_x, double sp_y, double sp_w, double sp_h, int p) {
    // Dark glass sparkline well
    rounded_rect(cr, sp_x, sp_y, sp_w, sp_h, 3.5);
    cairo_set_source_rgba(cr, 0.008, 0.025, 0.055, 0.88);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.75);
    cairo_set_source_rgba(cr, 0.34, 0.84, 1.00, 0.28);
    cairo_stroke(cr);

    // Faint 0.0 baseline
    double mid_y = sp_y + sp_h * 0.5;
    cairo_move_to(cr, sp_x + 2.0, mid_y);
    cairo_line_to(cr, sp_x + sp_w - 2.0, mid_y);
    cairo_set_line_width(cr, 0.7);
    cairo_set_source_rgba(cr, 0.68, 0.86, 0.98, 0.24);
    cairo_stroke(cr);

    int cnt = s_brain_hist_count;
    if (cnt <= 0) return;

    int start = (cnt < 48) ? 0 : s_brain_hist_head;
    double x_pad = 2.0;
    double usable_w = sp_w - x_pad * 2.0;
    double amp_y = sp_h * 0.5 - 2.0;

    cairo_save(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(cr, 1.35);

    double prev_x = 0.0, prev_y = 0.0;
    float prev_v = 0.0f;
    for (int k = 0; k < cnt; k++) {
        int idx = (start + k) % 48;
        int slot = (48 - cnt) + k; // Right-aligned so newest sample always enters on right edge
        float v = clampf_ui(s_brain_hist[p][idx], -1.0f, 1.0f);
        double px = sp_x + x_pad + ((double)slot / 47.0) * usable_w;
        double py = mid_y - (double)v * amp_y;
        if (k > 0) {
            float mv = 0.5f * (prev_v + v);
            if (mv >= 0.0f) cairo_set_source_rgba(cr, 0.24, 0.94, 1.00, 0.94);
            else            cairo_set_source_rgba(cr, 1.00, 0.36, 0.44, 0.94);
            cairo_move_to(cr, prev_x, prev_y);
            cairo_line_to(cr, px, py);
            cairo_stroke(cr);
        }
        prev_x = px;
        prev_y = py;
        prev_v = v;
    }

    // Live head dot on newest sample
    cairo_arc(cr, prev_x, prev_y, 2.0, 0.0, 2.0 * M_PI);
    if (prev_v >= 0.0f) cairo_set_source_rgba(cr, 0.62, 0.98, 1.00, 1.00);
    else                cairo_set_source_rgba(cr, 1.00, 0.58, 0.62, 1.00);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void draw_ctrnn_connectome(cairo_t* cr, double x, double y, double w, double h) {
    if (h < 84.0) return;

    update_brain_probe_history();

    static const char* const k_sens_short[16] = {
        "VisR", "VisG", "VisB", "Prox",
        "FlwF", "FlwL", "Enrg", "Bld",
        "Wear", "Mat",  "Age",  "Sun",
        "Phr",  "Gut",  "Chk",  "Kin"
    };
    static const char* const k_sens_desc[16] = {
        "Red Vision / Predators / Blood",
        "Green Vision / Algae",
        "Blue Vision / Kin / Prey",
        "Visual Size / Proximity",
        "Forward Fluid Current",
        "Lateral Fluid Current",
        "Size-Normalized Energy Reserve",
        "Blood & Carrion Scent (decoupled from Pheromone)",
        "Somatic Wear / Pain",
        "Body Growth Maturity",
        "Asymptotic Absolute Age",
        "Ambient Sunlight / Circadian Phase",
        "Pheromone / Social Signal (decoupled from Blood)",
        "Stomach Fullness (0..100%)",
        "Stomach Bite Chunk Coarseness (0=Fine..1=Giant Gulp)",
        "Visual Kin / Species Color Match"
    };
    static const double k_sens_col[16][3] = {
        {1.00, 0.38, 0.42}, // S0 VisR
        {0.26, 0.94, 0.56}, // S1 VisG
        {0.34, 0.78, 1.00}, // S2 VisB
        {0.76, 0.86, 0.96}, // S3 Prox
        {0.24, 0.92, 0.98}, // S4 FlwF
        {0.26, 0.80, 0.88}, // S5 FlwL
        {0.98, 0.80, 0.28}, // S6 Enrg
        {1.00, 0.32, 0.44}, // S7 Bld  (blood & carrion scent)
        {1.00, 0.46, 0.32}, // S8 Wear (interoceptive)
        {0.58, 0.96, 0.42}, // S9 Mat  (interoceptive)
        {0.96, 0.68, 0.34}, // S10 Age (interoceptive)
        {1.00, 0.92, 0.42}, // S11 Sun (interoceptive)
        {0.84, 0.44, 1.00}, // S12 Phr (pheromone / social)
        {0.34, 0.94, 0.60}, // S13 Gut (stomach fullness)
        {0.98, 0.72, 0.28}, // S14 Chk (bite chunk coarseness)
        {0.46, 0.94, 1.00}  // S15 Kin (visual kin match)
    };

    static const char* const k_motor_short[9] = {
        "Swim", "Turn", "Fin", "Jaw", "Repro", "Heal", "Grow", "Sig", "Acid"
    };
    static const char* const k_motor_role[9] = {
        "N0: Swim (Tail Propulsion)",
        "N1: Turn (Steering Torque)",
        "N2: Fin (Burst Sprint / Brake)",
        "N3: Jaw (Bite / Continuous Graze)",
        "N4: Repro (Egg-Laying Drive)",
        "N5: Heal (Active Cellular Repair)",
        "N6: Grow (Juvenile Growth Drive)",
        "N7: Sig (Pheromone / Biolum Signal)",
        "N8: Acid (Stomach Acid Throttle)"
    };
    static const char* const k_motor_tip[9] = {
        "N0 Swim: Tail propulsion thrust along body axis",
        "N1 Turn: Lateral steering torque",
        "N2 Fin: Burst sprint acceleration or hydrodynamic braking",
        "N3 Jaw: Bite actuation & continuous algae grazing",
        "N4 Repro: Egg-laying / reproduction drive (gated by Maturity >= Puberty)",
        "N5 Heal: Active cellular repair — pays flat activation tax + energy to reduce somatic wear",
        "N6 Grow: Juvenile growth drive — burns energy into body maturity (25% -> 100%)",
        "N7 Sig: Pheromone & bioluminescent signal emission (decoupled from jaw)",
        "N8 Acid: Stomach acid throttle — speeds digestion at lower nutrient efficiency; high acid on empty gut risks ulcer wear"
    };
    static const double k_motor_col[9][3] = {
        {0.24, 0.92, 1.00}, // N0 Swim
        {0.42, 0.74, 1.00}, // N1 Turn
        {0.26, 0.96, 0.78}, // N2 Fin
        {1.00, 0.38, 0.40}, // N3 Jaw
        {0.98, 0.56, 0.76}, // N4 Repro
        {0.28, 0.96, 0.54}, // N5 Heal
        {1.00, 0.80, 0.28}, // N6 Grow
        {0.82, 0.46, 1.00}, // N7 Sig
        {0.82, 0.96, 0.24}  // N8 Acid (amber-lime)
    };

    int is_wide = (w >= 400.0);
    int has_w = (g_ui.sel_has_weights != 0);

    // Header row
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgba(cr, 0.68, 0.88, 0.98, 0.95);
    cairo_move_to(cr, x, y + 10.0);
    cairo_show_text(cr, is_wide ? "16-SENSE / 9-MOTOR CTRNN BRAIN PROBE" : "CTRNN BRAIN PROBE");

    const char* badge = has_w ? "16S · 7H · 9M · INT8" : "16S · 7H · 9M · LIVE";
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 8.4);
    cairo_text_extents_t bext;
    cairo_text_extents(cr, badge, &bext);
    cairo_set_source_rgba(cr, has_w ? 0.30 : 0.64, has_w ? 0.94 : 0.78, has_w ? 0.98 : 0.88, 0.90);
    cairo_move_to(cr, x + w - bext.width, y + 10.0);
    cairo_show_text(cr, badge);

    // Reserve fixed 34px bottom probe telemetry / evolved reflexes strip so layout never jumps on hover/pin
    double bottom_h = (h >= 122.0) ? 34.0 : 0.0;
    double graph_top = y + 14.0;
    double graph_h = h - 14.0 - bottom_h - (bottom_h > 0.0 ? 4.0 : 0.0);
    if (graph_h < 56.0) return;

    Rect gbox = { x, graph_top, w, graph_h };
    rounded_rect(cr, gbox.x, gbox.y, gbox.w, gbox.h, 8.0);
    cairo_set_source_rgba(cr, 0.010, 0.028, 0.060, 0.72);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.85);
    cairo_set_source_rgba(cr, 0.30, 0.80, 1.00, 0.22);
    cairo_stroke(cr);

    // Optional column mini-headers when vertical budget is generous
    int show_col_hdrs = (graph_h >= 198.0);
    double pad_top = show_col_hdrs ? 18.0 : 9.0;
    double pad_bot = 8.0;
    double inner_top = graph_top + pad_top;
    double inner_h = fmax(36.0, graph_h - pad_top - pad_bot);

    // Use crisp staggered 2x8 sensor bank (S0..S7 External + S8..S15 Interoceptive) whenever
    // single-column vertical pitch would be < 14px (guarantees >= 14px single or >= 20px staggered pitch!)
    int sens_stagger = (inner_h < 210.0);

    // Column X coordinates (balanced for both 316px normal & 532px expanded widths with zero label overlap)
    double sx_col0 = is_wide ? (sens_stagger ? (x + 58.0) : (x + 64.0))
                             : (sens_stagger ? (x + 31.0) : (x + 35.0));
    double sx_col1 = sx_col0 + (is_wide ? 60.0 : 37.0);
    double mx_col  = is_wide ? (x + w - 118.0) : (x + w - 76.0);
    double hx_base = sens_stagger
                     ? (sx_col1 + (mx_col - sx_col1) * 0.48)
                     : (sx_col0 + (mx_col - sx_col0) * 0.47);
    double h_bow   = is_wide ? 18.0 : 9.0;

    if (show_col_hdrs) {
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 7.4);
        cairo_set_source_rgba(cr, 0.56, 0.78, 0.92, 0.62);
        cairo_move_to(cr, x + 7.0, graph_top + 11.0);
        cairo_show_text(cr, "16 SENSES");
        cairo_move_to(cr, hx_base - 18.0, graph_top + 11.0);
        cairo_show_text(cr, "7 HIDDEN");
        cairo_move_to(cr, mx_col - 4.0, graph_top + 11.0);
        cairo_show_text(cr, "9 MOTORS");
    }

    // Compute exact positions for 16 Sensory Inputs (S0..S7 External, S8..S15 Interoceptive & Social)
    double sx[16], sy[16];
    double s_pitch = 0.0;
    if (sens_stagger) {
        s_pitch = inner_h / 7.45;
        for (int s = 0; s < 16; s++) {
            int col = s / 8;
            int row = s % 8;
            sx[s] = (col == 0) ? sx_col0 : sx_col1;
            sy[s] = inner_top + ((double)row + (col ? 0.45 : 0.0)) * s_pitch;
            s_sensor_x[s] = sx[s];
            s_sensor_y[s] = sy[s];
        }
    } else {
        s_pitch = inner_h / 15.0;
        for (int s = 0; s < 16; s++) {
            sx[s] = sx_col0;
            sy[s] = inner_top + (double)s * s_pitch;
            s_sensor_x[s] = sx[s];
            s_sensor_y[s] = sy[s];
        }
    }

    // Compute exact positions for 9 Motors (N0..N8 on Right) & 7 Hidden (H9..H15 in Center Arc)
    double nx[16], ny[16], nr[16];
    double m_step = inner_h / 8.0;
    for (int i = 0; i < 9; i++) {
        nx[i] = mx_col;
        ny[i] = inner_top + (double)i * m_step;
        double mmag = fmin(1.0, fabs((double)g_ui.sel_brain[i]));
        nr[i] = (is_wide ? 5.2 : 3.9) + mmag * (is_wide ? 2.2 : 1.5);
    }
    double h_pad  = inner_h * 0.06;
    double h_step = (inner_h - h_pad * 2.0) / 6.0;
    for (int j = 0; j < 7; j++) {
        int hi = 9 + j;
        double t = (double)j / 6.0;
        nx[hi] = hx_base - sin(t * M_PI) * h_bow;
        ny[hi] = inner_top + h_pad + (double)j * h_step;
        double hmag = fmin(1.0, fabs((double)g_ui.sel_brain[hi]));
        nr[hi] = (is_wide ? 4.8 : 3.6) + hmag * (is_wide ? 2.1 : 1.5);
    }
    for (int i = 0; i < 16; i++) {
        s_neuron_x[i] = nx[i];
        s_neuron_y[i] = ny[i];
    }
    s_connectome_valid = 1;

    // Subtle separator between External (S0..S7) and Interoceptive/Social (S8..S15) senses
    if (sens_stagger) {
        double div_x = sx_col0 + (is_wide ? 8.5 : 6.0);
        cairo_set_line_width(cr, 0.7);
        cairo_set_source_rgba(cr, 0.96, 0.72, 0.36, 0.16);
        cairo_move_to(cr, div_x, inner_top - 2.0);
        cairo_line_to(cr, div_x, inner_top + inner_h + 2.0);
        cairo_stroke(cr);
    } else {
        double div_y = (sy[7] + sy[8]) * 0.5;
        cairo_set_line_width(cr, 0.7);
        cairo_set_source_rgba(cr, 0.96, 0.72, 0.36, 0.22);
        cairo_move_to(cr, x + 5.0, div_y);
        cairo_line_to(cr, sx_col0 + 6.0, div_y);
        cairo_stroke(cr);
    }

    // Hit-testing: cache label row hit rects & hover over neuron OR sensor (labels included!)
    double m_row_h = fmax(11.0, fmin(22.0, m_step * 0.90));
    for (int i = 0; i < 9; i++) {
        s_motor_row_r[i] = (Rect){ mx_col - 6.0, ny[i] - m_row_h * 0.5, (x + w - 4.0) - (mx_col - 6.0), m_row_h };
    }
    double s_row_h = fmax(9.5, fmin(19.0, s_pitch * 0.90));
    for (int s = 0; s < 16; s++) {
        double lx0, lx1;
        if (sens_stagger) {
            if (s < 8) {
                lx0 = x + 3.0;
                lx1 = sx_col0 + (is_wide ? 7.5 : 5.5);
            } else {
                lx0 = sx_col0 + (is_wide ? 9.0 : 6.5);
                lx1 = sx_col1 + (is_wide ? 8.0 : 6.0);
            }
        } else {
            lx0 = x + 4.0;
            lx1 = sx_col0 + 8.0;
        }
        s_sensor_row_r[s] = (Rect){ lx0, sy[s] - s_row_h * 0.5, fmax(12.0, lx1 - lx0), s_row_h };
    }

    int hov_n = find_hit_node(nx, ny, 16, (double)g_ui.mouse_x, (double)g_ui.mouse_y, is_wide ? 13.5 : 9.8);
    int hov_s = -1;
    if (hov_n < 0) {
        // Check motor label + bar hit strip so hovering "Acid", "Heal", or "Repro" also probes N0..N8!
        for (int i = 0; i < 9; i++) {
            if (pt_in(s_motor_row_r[i], (double)g_ui.mouse_x, (double)g_ui.mouse_y)) {
                hov_n = i;
                break;
            }
        }
    }
    if (hov_n < 0) {
        for (int s = 0; s < 16; s++) {
            if (pt_in(s_sensor_row_r[s], (double)g_ui.mouse_x, (double)g_ui.mouse_y)) {
                hov_s = s;
                break;
            }
        }
    }

    int p = (hov_n >= 0) ? hov_n : ((hov_s >= 0) ? -1 : s_pinned_neuron);
    int ps = (hov_s >= 0) ? hov_s : ((hov_n >= 0) ? -1 : ((p < 0) ? s_pinned_sensor : -1));
    if (p < -1 || p >= 16) p = -1;
    if (ps < -1 || ps >= 16) ps = -1;
    int probing = (p >= 0 || ps >= 0);

    // Unpack Power-of-2 128 uint32_t INT8 weights (16 recurrent + 16 sensory per neuron = 512 synapses)
    float  rec_w[16][16];
    float  self_w[16];
    float  sens_w[16][16];
    int8_t sens_i8[16][16];
    float  sens_mag[16];
    memset(rec_w, 0, sizeof(rec_w));
    memset(self_w, 0, sizeof(self_w));
    memset(sens_w, 0, sizeof(sens_w));
    memset(sens_i8, 0, sizeof(sens_i8));
    memset(sens_mag, 0, sizeof(sens_mag));

    int strong_syns = 0;
    if (has_w) {
        for (int dst = 0; dst < 16; dst++) {
            int sub = dst / 4;
            int local_row = dst % 4;
            int row_base = sub * 32 + local_row * 8;

            // Words row_base + 0..3: 16 recurrent INT8 weights from N0..N15
            for (int word_i = 0; word_i < 4; word_i++) {
                uint32_t wd = g_ui.sel_weights[row_base + word_i];
                for (int b = 0; b < 4; b++) {
                    int src = word_i * 4 + b;
                    float wv = unpack_i8_w(wd, b);
                    rec_w[dst][src] = wv;
                    if (src == dst) self_w[dst] = wv;
                    if (fabsf(wv) > 0.42f) strong_syns++;
                }
            }
            // Words row_base + 4..7: 16 sensory INT8 weights from S0..S15
            for (int word_i = 4; word_i < 8; word_i++) {
                uint32_t wd = g_ui.sel_weights[row_base + word_i];
                for (int b = 0; b < 4; b++) {
                    int inp = (word_i - 4) * 4 + b;
                    int8_t raw = (int8_t)((wd >> (unsigned)(b * 8)) & 0xFFu);
                    sens_i8[dst][inp] = raw;
                    float wv = (float)raw * (1.0f / 64.0f);
                    sens_w[dst][inp] = wv;
                    float aw = fabsf(wv);
                    sens_mag[inp] += aw;
                    if (aw > 0.42f) strong_syns++;
                }
            }
        }
    }

    int conn_n[16];
    int conn_s[16];
    memset(conn_n, 0, sizeof(conn_n));
    memset(conn_s, 0, sizeof(conn_s));
    if (p >= 0) conn_n[p] = 1;
    if (ps >= 0) conn_s[ps] = 1;

    int probe_in_cnt = 0;
    int probe_out_cnt = 0;

    // ---------------------------------------------------------------------
    // SYNAPSE RENDERING PASSES (Idle Overview OR Spotlighted Probe)
    // ---------------------------------------------------------------------
    cairo_save(cr);
    rounded_rect(cr, gbox.x + 1.0, gbox.y + 1.0, gbox.w - 2.0, gbox.h - 2.0, 7.5);
    cairo_clip(cr);

    if (has_w) {
        // Pass 1: Background / Idle synapses
        for (int dst = 0; dst < 16; dst++) {
            // Sensory -> Neuron (S0..S15 -> N0..N15)
            for (int s = 0; s < 16; s++) {
                if (p == dst || ps == s) continue;
                float wv = sens_w[dst][s];
                float aw = fabsf(wv);
                if (aw <= (probing ? 0.62f : 0.58f)) continue;
                double sr = (wv >= 0.0f) ? 0.20 : 1.00;
                double sg = (wv >= 0.0f) ? 0.88 : 0.36;
                double sb = (wv >= 0.0f) ? 1.00 : 0.42;
                double lw = probing ? 0.55 : (0.48 + fmin(1.20, (double)(aw - 0.58f) * 0.88));
                double al = probing ? 0.045 : (0.075 + fmin(0.26, (double)(aw - 0.58f) * 0.22));
                draw_directed_synapse(cr, sx[s], sy[s], nx[dst], ny[dst], 0, 0.0,
                                      lw, sr, sg, sb, al, 0, 0, nr[dst]);
            }
            // Recurrent Neuron -> Neuron
            for (int src = 0; src < 16; src++) {
                if (src == dst) continue;
                if (p >= 0 && (src == p || dst == p)) continue;
                float wv = rec_w[dst][src];
                float aw = fabsf(wv);
                if (aw <= (probing ? 0.56f : 0.48f)) continue;
                float sig = fabsf(wv * g_ui.sel_brain[src]);
                double sr = (wv >= 0.0f) ? 0.22 : 1.00;
                double sg = (wv >= 0.0f) ? 0.90 : 0.36;
                double sb = (wv >= 0.0f) ? 1.00 : 0.42;
                double lw = probing ? 0.55 : (0.52 + fmin(1.65, (double)sig * 1.15 + (double)(aw - 0.48f) * 0.40));
                double al = probing ? 0.05 : (0.10 + fmin(0.46, (double)sig * 0.38 + (double)(aw - 0.48f) * 0.14));
                int same_col = ((src < 9 && dst < 9) || (src >= 9 && dst >= 9));
                double bow_dir = (src < 9) ? -1.0 : ((src < dst) ? -1.0 : 1.0);
                draw_directed_synapse(cr, nx[src], ny[src], nx[dst], ny[dst], same_col, bow_dir,
                                      lw, sr, sg, sb, al, 0, 0, nr[dst]);
            }
        }

        // Pass 2: Spotlighted synapses for probed Neuron p
        if (p >= 0) {
            // Outgoing recurrent synapses (p -> dst) in amber-gold
            for (int dst = 0; dst < 16; dst++) {
                if (dst == p) continue;
                float wv = rec_w[dst][p];
                float aw = fabsf(wv);
                if (aw <= 0.26f) continue;
                probe_out_cnt++;
                conn_n[dst] = 1;
                float sig = fabsf(wv * g_ui.sel_brain[p]);
                double lw = 1.05 + fmin(1.35, (double)sig * 0.85 + (double)(aw - 0.26f) * 0.45);
                double al = 0.56 + fmin(0.36, (double)sig * 0.24 + (double)(aw - 0.26f) * 0.16);
                int same_col = ((p < 9 && dst < 9) || (p >= 9 && dst >= 9));
                double bow_dir = (p < 9) ? -1.0 : ((p < dst) ? -1.0 : 1.0);
                draw_directed_synapse(cr, nx[p], ny[p], nx[dst], ny[dst], same_col, bow_dir,
                                      lw, 1.00, 0.78, 0.22, al, 1, 0, nr[dst]);
            }
            // Incoming sensory synapses (S0..S15 -> p) in cyan (+) / crimson (-) + arrow
            for (int s = 0; s < 16; s++) {
                float wv = sens_w[p][s];
                float aw = fabsf(wv);
                if (aw <= 0.26f) continue;
                probe_in_cnt++;
                conn_s[s] = 1;
                double lw = 1.05 + fmin(1.40, (double)(aw - 0.26f) * 0.75);
                double al = 0.62 + fmin(0.34, (double)(aw - 0.26f) * 0.24);
                double sr = (wv >= 0.0f) ? 0.18 : 1.00;
                double sg = (wv >= 0.0f) ? 0.96 : 0.28;
                double sb = (wv >= 0.0f) ? 1.00 : 0.40;
                draw_directed_synapse(cr, sx[s], sy[s], nx[p], ny[p], 0, 0.0,
                                      lw, sr, sg, sb, al, 1, 1, nr[p]);
            }
            // Incoming recurrent synapses (src -> p) in cyan (+) / crimson (-) + arrow
            for (int src = 0; src < 16; src++) {
                if (src == p) continue;
                float wv = rec_w[p][src];
                float aw = fabsf(wv);
                if (aw <= 0.26f) continue;
                probe_in_cnt++;
                conn_n[src] = 1;
                float sig = fabsf(wv * g_ui.sel_brain[src]);
                double lw = 1.10 + fmin(1.45, (double)sig * 0.85 + (double)(aw - 0.26f) * 0.48);
                double al = 0.64 + fmin(0.34, (double)sig * 0.24 + (double)(aw - 0.26f) * 0.16);
                double sr = (wv >= 0.0f) ? 0.18 : 1.00;
                double sg = (wv >= 0.0f) ? 0.96 : 0.28;
                double sb = (wv >= 0.0f) ? 1.00 : 0.40;
                int same_col = ((src < 9 && p < 9) || (src >= 9 && p >= 9));
                double bow_dir = (src < 9) ? -1.0 : ((src < p) ? -1.0 : 1.0);
                draw_directed_synapse(cr, nx[src], ny[src], nx[p], ny[p], same_col, bow_dir,
                                      lw, sr, sg, sb, al, 1, 1, nr[p]);
            }
        } else if (ps >= 0) {
            // Spotlighted outgoing sensory synapses (ps -> N0..N15)
            for (int dst = 0; dst < 16; dst++) {
                float wv = sens_w[dst][ps];
                float aw = fabsf(wv);
                if (aw <= 0.26f) continue;
                probe_out_cnt++;
                conn_n[dst] = 1;
                double lw = 1.10 + fmin(1.45, (double)(aw - 0.26f) * 0.78);
                double al = 0.64 + fmin(0.34, (double)(aw - 0.26f) * 0.24);
                double sr = (wv >= 0.0f) ? 0.18 : 1.00;
                double sg = (wv >= 0.0f) ? 0.96 : 0.28;
                double sb = (wv >= 0.0f) ? 1.00 : 0.40;
                draw_directed_synapse(cr, sx[ps], sy[ps], nx[dst], ny[dst], 0, 0.0,
                                      lw, sr, sg, sb, al, 1, 1, nr[dst]);
            }
        }
    } else {
        // Fallback live activity arcs when weight buffer isn't loaded
        for (int i = 0; i < 9; i++) {
            int hi = 9 + (i % 7);
            float vh = g_ui.sel_brain[hi];
            float vm = g_ui.sel_brain[i];
            double st = fabs((double)(vh * vm));
            if (st <= 0.08) continue;
            double sr = (vh * vm >= 0.0f) ? 0.24 : 1.00;
            double sg = (vh * vm >= 0.0f) ? 0.88 : 0.36;
            double sb = (vh * vm >= 0.0f) ? 1.00 : 0.42;
            draw_directed_synapse(cr, nx[hi], ny[hi], nx[i], ny[i], 0, 0.0,
                                  0.8 + st * 1.2, sr, sg, sb, 0.18 + st * 0.42, 0, 0, nr[i]);
        }
    }

    // ---------------------------------------------------------------------
    // DRAW 16 SENSORY INPUT NODES + LABELS (Left Column / 2x8 Staggered Bank)
    // ---------------------------------------------------------------------
    double s_font = is_wide ? (sens_stagger ? 7.8 : 8.4) : (sens_stagger ? 7.1 : 7.4);
    double s_rad_base = is_wide ? 3.4 : 2.5;
    for (int s = 0; s < 16; s++) {
        double strength = has_w ? fmin(1.0, (double)sens_mag[s] / 7.5) : 0.50;
        double dim = (probing && !conn_s[s]) ? 0.36 : 1.00;
        double r_s = k_sens_col[s][0], g_s = k_sens_col[s][1], b_s = k_sens_col[s][2];
        double rad = s_rad_base + strength * (is_wide ? 1.4 : 1.0);

        // Diamond sensory glyph (visually distinguishes inputs from circular neurons!)
        cairo_move_to(cr, sx[s], sy[s] - rad);
        cairo_line_to(cr, sx[s] + rad, sy[s]);
        cairo_line_to(cr, sx[s], sy[s] + rad);
        cairo_line_to(cr, sx[s] - rad, sy[s]);
        cairo_close_path(cr);
        cairo_set_source_rgba(cr, r_s, g_s, b_s, (0.35 + strength * 0.65) * dim);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, (s == ps) ? 1.4 : 0.75);
        cairo_set_source_rgba(cr, 0.94, 0.98, 1.00, (s == ps ? 0.98 : 0.55) * dim);
        cairo_stroke(cr);

        if (s == ps) {
            double pulse = 0.5 + 0.5 * sin((double)g_ui.anim_time_s * 6.5);
            cairo_arc(cr, sx[s], sy[s], rad + 3.0 + pulse * 1.8, 0.0, 2.0 * M_PI);
            cairo_set_line_width(cr, 1.35);
            if (s_pinned_sensor == s) cairo_set_source_rgba(cr, 1.00, 0.86, 0.28, 0.55 + pulse * 0.40);
            else                      cairo_set_source_rgba(cr, 0.34, 0.96, 1.00, 0.55 + pulse * 0.40);
            cairo_stroke(cr);
        }

        // Right-aligned sensory label cleanly to the left of the diamond
        char slbl[16];
        if (is_wide) snprintf(slbl, sizeof(slbl), "S%d %s", s, k_sens_short[s]);
        else         snprintf(slbl, sizeof(slbl), "%s", k_sens_short[s]);

        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL,
                               (s == ps || conn_s[s]) ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, s_font);
        cairo_text_extents_t sext;
        cairo_text_extents(cr, slbl, &sext);
        double min_lx = (sens_stagger && s >= 8) ? (sx_col0 + (is_wide ? 10.0 : 7.5)) : (x + 3.0);
        double lx = sx[s] - rad - 3.5 - sext.width - sext.x_bearing;
        if (lx < min_lx) lx = min_lx;
        double ly = sy[s] + sext.height * 0.5;
        if (s == ps)      cairo_set_source_rgba(cr, 1.00, 0.98, 0.78, 1.00);
        else if (s >= 8)  cairo_set_source_rgba(cr, r_s * 0.45 + 0.55, g_s * 0.45 + 0.55, b_s * 0.45 + 0.55, (0.58 + strength * 0.40) * dim);
        else              cairo_set_source_rgba(cr, 0.76, 0.88, 0.96, (0.52 + strength * 0.46) * dim);
        cairo_move_to(cr, lx, ly);
        cairo_show_text(cr, slbl);

        // Rich tooltip when hovered
        if (hov_s == s) {
            char stip[156];
            snprintf(stip, sizeof(stip), "S%d %s: %s (Total |w| = %.2f)",
                     s, k_sens_short[s], k_sens_desc[s], (double)sens_mag[s]);
            snprintf(g_ui.tooltip, sizeof(g_ui.tooltip), "%s", stip);
        }
    }

    // ---------------------------------------------------------------------
    // DRAW 7 HIDDEN INTERNEURONS (H9..H15, Center Column) + 9 MOTORS (N0..N8, Right Column)
    // ---------------------------------------------------------------------
    for (int i = 0; i < 16; i++) {
        float val = g_ui.sel_brain[i];
        double mag = fmin(1.0, fabs((double)val));
        double dim = (probing && !conn_n[i]) ? 0.38 : 1.00;
        int is_motor = (i < 9);

        double r_c = (val >= 0.0f) ? 0.22 : 1.00;
        double g_c = (val >= 0.0f) ? 0.90 : 0.34;
        double b_c = (val >= 0.0f) ? 1.00 : 0.40;

        // Self-recurrent ring when strong
        if (has_w && fabsf(self_w[i]) > 0.45f) {
            cairo_arc(cr, nx[i], ny[i], nr[i] + 3.2, 0.0, 2.0 * M_PI);
            cairo_set_line_width(cr, (i == p) ? 1.5 : 0.95);
            if (self_w[i] > 0.0f) cairo_set_source_rgba(cr, 0.26, 0.94, 1.0, (i == p ? 0.88 : 0.42) * dim);
            else                  cairo_set_source_rgba(cr, 1.00, 0.38, 0.44, (i == p ? 0.88 : 0.42) * dim);
            cairo_stroke(cr);
        }

        // Glow halo
        cairo_arc(cr, nx[i], ny[i], nr[i] + 2.2, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, r_c, g_c, b_c, (0.14 + mag * 0.20) * dim);
        cairo_fill(cr);

        // Neuron body
        cairo_arc(cr, nx[i], ny[i], nr[i], 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, r_c, g_c, b_c, (0.46 + mag * 0.54) * dim);
        cairo_fill_preserve(cr);
        if (is_motor) {
            cairo_set_line_width(cr, (i == p) ? 2.0 : 1.50);
            cairo_set_source_rgba(cr, k_motor_col[i][0], k_motor_col[i][1], k_motor_col[i][2], 0.96 * dim);
        } else {
            cairo_set_line_width(cr, (i == p) ? 1.5 : 0.85);
            cairo_set_source_rgba(cr, 0.82, 0.94, 1.00, 0.72 * dim);
        }
        cairo_stroke(cr);

        // Crisp H9..H15 label right beside hidden nodes
        if (!is_motor) {
            char hlbl[8];
            snprintf(hlbl, sizeof(hlbl), "H%d", i);
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL,
                                   (i == p) ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, is_wide ? 8.2 : 7.0);
            cairo_text_extents_t hext;
            cairo_text_extents(cr, hlbl, &hext);
            double hlx = nx[i] + nr[i] + 3.5;
            double hly = ny[i] + hext.height * 0.5;
            cairo_set_source_rgba(cr, i == p ? 1.00 : 0.68, i == p ? 0.96 : 0.86, i == p ? 0.70 : 0.98,
                                  (i == p ? 1.00 : 0.72) * dim);
            cairo_move_to(cr, hlx, hly);
            cairo_show_text(cr, hlbl);
        }

        // Motor Output Labels + Live Bipolar Mini-Bars (N0..N8)
        if (is_motor) {
            double mr = k_motor_col[i][0], mg = k_motor_col[i][1], mb = k_motor_col[i][2];
            int repro_gated = (i == 4 && g_ui.sel_has_life && g_ui.sel_cur_mat < g_ui.sel_repro_mat_min);

            char mlbl[16];
            if (is_wide) snprintf(mlbl, sizeof(mlbl), "N%d %s", i, k_motor_short[i]);
            else         snprintf(mlbl, sizeof(mlbl), "%s", k_motor_short[i]);

            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, is_wide ? 8.6 : 7.5);
            cairo_text_extents_t mext;
            cairo_text_extents(cr, mlbl, &mext);
            double lx = nx[i] + nr[i] + 4.0;
            double ly = ny[i] + mext.height * 0.5;

            if (i == p)           cairo_set_source_rgba(cr, 1.00, 0.98, 0.76, 1.00);
            else if (repro_gated) cairo_set_source_rgba(cr, mr * 0.65, mg * 0.65, mb * 0.65, 0.62 * dim);
            else                  cairo_set_source_rgba(cr, mr, mg, mb, 0.96 * dim);
            cairo_move_to(cr, lx, ly);
            cairo_show_text(cr, mlbl);

            // Live bipolar activation mini-bar to the right of motor label
            double bar_x = is_wide ? (nx[i] + 62.0) : (nx[i] + 38.0);
            double bar_w = (x + w - 5.0) - bar_x;
            if (bar_w >= 14.0) {
                double bar_h = is_wide ? 5.6 : 4.2;
                double bar_y = ny[i] - bar_h * 0.5;
                rounded_rect(cr, bar_x, bar_y, bar_w, bar_h, bar_h * 0.5);
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.08 * dim);
                cairo_fill(cr);

                double mid = bar_x + bar_w * 0.5;
                double half = bar_w * 0.5;
                double fv = (double)clampf_ui(val, -1.0f, 1.0f);
                if (fabs(fv) > 0.02) {
                    double fw = fmax(2.0, fabs(fv) * half);
                    double fx = (fv >= 0.0) ? mid : (mid - fw);
                    rounded_rect(cr, fx, bar_y, fw, bar_h, bar_h * 0.5);
                    if (fv >= 0.0) cairo_set_source_rgba(cr, mr, mg, mb, (repro_gated ? 0.45 : 0.88) * dim);
                    else           cairo_set_source_rgba(cr, 1.00, 0.36, 0.42, 0.80 * dim);
                    cairo_fill(cr);
                }
                // Center zero tick
                cairo_set_line_width(cr, 0.7);
                cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.28 * dim);
                cairo_move_to(cr, mid, bar_y - 0.5);
                cairo_line_to(cr, mid, bar_y + bar_h + 0.5);
                cairo_stroke(cr);
            }
        }

        // Hover tooltip for neurons
        if (hov_n == i) {
            char ntip[160];
            if (i == 4 && g_ui.sel_has_life) {
                int mature = (g_ui.sel_cur_mat >= g_ui.sel_repro_mat_min);
                snprintf(ntip, sizeof(ntip), "%s | act=%+.2f | %s (Mat %d%% / Pub %d%%)",
                         k_motor_tip[4], (double)val,
                         mature ? "MATURE - Ready" : "JUVENILE - Gated",
                         (int)(g_ui.sel_cur_mat * 100.0f + 0.5f),
                         (int)(g_ui.sel_repro_mat_min * 100.0f + 0.5f));
            } else if (is_motor) {
                snprintf(ntip, sizeof(ntip), "%s | live act = %+.2f", k_motor_tip[i], (double)val);
            } else {
                snprintf(ntip, sizeof(ntip), "H%d Hidden Recurrent Interneuron | live act = %+.2f (Click to pin)",
                         i, (double)val);
            }
            snprintf(g_ui.tooltip, sizeof(g_ui.tooltip), "%s", ntip);
        }
    }

    // Pulsing target halo around probed neuron p
    if (p >= 0) {
        double pulse = 0.5 + 0.5 * sin((double)g_ui.anim_time_s * 6.5);
        int is_pinned = (s_pinned_neuron == p);
        cairo_arc(cr, nx[p], ny[p], nr[p] + 3.6 + pulse * 2.5, 0.0, 2.0 * M_PI);
        cairo_set_line_width(cr, 1.65);
        if (is_pinned) cairo_set_source_rgba(cr, 1.00, 0.86, 0.28, 0.50 + pulse * 0.44);
        else           cairo_set_source_rgba(cr, 0.34, 0.96, 1.00, 0.50 + pulse * 0.44);
        cairo_stroke(cr);

        cairo_arc(cr, nx[p], ny[p], nr[p] + 1.8, 0.0, 2.0 * M_PI);
        cairo_set_line_width(cr, 1.2);
        cairo_set_source_rgba(cr, 1.00, 1.00, 1.00, 0.94);
        cairo_stroke(cr);
    }

    cairo_restore(cr);

    if (hov_n < 0 && hov_s < 0) {
        set_tooltip_if_hovered(gbox, "Hover or click any of the 16 sensors, 7 hidden, or 9 motor neurons to probe live INT8 synapses");
    }

    // ---------------------------------------------------------------------
    // BOTTOM PROBE TELEMETRY / AUTO-TRANSLATED EVOLVED REFLEXES STRIP (Fixed 34px — zero jump!)
    // ---------------------------------------------------------------------
    if (bottom_h <= 0.0 && !probing) return;
    double pr_h = 34.0;
    Rect pr = { x, y + h - pr_h, w, pr_h };

    if (p >= 0) {
        int is_pinned = (s_pinned_neuron == p);
        rounded_rect(cr, pr.x, pr.y, pr.w, pr.h, 6.0);
        cairo_set_source_rgba(cr, 0.012, 0.038, 0.080, 0.88);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        if (is_pinned) cairo_set_source_rgba(cr, 1.00, 0.84, 0.28, 0.65);
        else           cairo_set_source_rgba(cr, 0.30, 0.92, 1.00, 0.52);
        cairo_stroke(cr);

        // Right side: crisp 64x18 live 3-second firing sparkline
        double sp_w = 64.0;
        double sp_h = 18.0;
        double sp_x = pr.x + pr.w - sp_w - 6.0;
        double sp_y = pr.y + (pr.h - sp_h) * 0.5;
        draw_probe_sparkline(cr, sp_x, sp_y, sp_w, sp_h, p);

        double text_right = sp_x - 6.0;
        if (w >= 390.0) {
            double kx = sp_x - 66.0;
            text_right = kx - 8.0;
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 7.6);
            cairo_arc(cr, kx + 3.0, pr.y + 10.5, 2.2, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 0.18, 0.96, 1.00, 0.95);
            cairo_fill(cr);
            cairo_arc(cr, kx + 9.0, pr.y + 10.5, 2.2, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 1.00, 0.28, 0.40, 0.95);
            cairo_fill(cr);
            cairo_set_source_rgba(cr, 0.76, 0.90, 0.98, 0.86);
            cairo_move_to(cr, kx + 15.0, pr.y + 13.0);
            cairo_show_text(cr, "IN +/-");

            cairo_arc(cr, kx + 6.0, pr.y + 23.5, 2.2, 0.0, 2.0 * M_PI);
            cairo_set_source_rgba(cr, 1.00, 0.78, 0.22, 0.96);
            cairo_fill(cr);
            cairo_set_source_rgba(cr, 1.00, 0.86, 0.44, 0.90);
            cairo_move_to(cr, kx + 15.0, pr.y + 26.0);
            cairo_show_text(cr, "OUT");
        }

        // Top Sensory Driver across ALL 16 sensory inputs (S0..S15)
        int top_inp = 0;
        float top_w = 0.0f;
        if (has_w) {
            float best_abs = -1.0f;
            for (int inp = 0; inp < 16; inp++) {
                float aw = fabsf(sens_w[p][inp]);
                if (aw > best_abs) {
                    best_abs = aw;
                    top_inp = inp;
                    top_w = sens_w[p][inp];
                }
            }
        }

        char role_buf[48];
        if (p < 9) snprintf(role_buf, sizeof(role_buf), "%s", k_motor_role[p]);
        else       snprintf(role_buf, sizeof(role_buf), "H%d: Hidden Interneuron (%d IN / %d OUT)", p, probe_in_cnt, probe_out_cnt);

        double tx = pr.x + 7.0;
        double left_w = fmax(24.0, text_right - tx);

        cairo_save(cr);
        cairo_rectangle(cr, tx - 1.0, pr.y + 1.0, left_w + 2.0, pr.h - 2.0);
        cairo_clip(cr);

        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.3);
        cairo_text_extents_t rext;
        cairo_text_extents(cr, role_buf, &rext);
        if (p < 9) cairo_set_source_rgba(cr, k_motor_col[p][0], k_motor_col[p][1], k_motor_col[p][2], 0.98);
        else       cairo_set_source_rgba(cr, 0.62, 0.95, 1.00, 0.98);
        cairo_move_to(cr, tx, pr.y + 13.0);
        cairo_show_text(cr, role_buf);

        if (is_pinned) {
            double px_pin = tx + rext.width + 6.0;
            if (px_pin + 24.0 <= tx + left_w) {
                rounded_rect(cr, px_pin, pr.y + 4.0, 23.0, 11.5, 3.0);
                cairo_set_source_rgba(cr, 1.00, 0.84, 0.28, 0.24);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.7);
                cairo_set_source_rgba(cr, 1.00, 0.84, 0.28, 0.85);
                cairo_stroke(cr);
                cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                cairo_set_font_size(cr, 7.2);
                cairo_set_source_rgba(cr, 1.00, 0.92, 0.56, 0.98);
                cairo_move_to(cr, px_pin + 4.0, pr.y + 12.2);
                cairo_show_text(cr, "PIN");
            }
        }

        char act_buf[24];
        snprintf(act_buf, sizeof(act_buf), "act=%+.2f", (double)g_ui.sel_brain[p]);
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.2);
        cairo_text_extents_t aext;
        cairo_text_extents(cr, act_buf, &aext);
        if (g_ui.sel_brain[p] >= 0.0f) cairo_set_source_rgba(cr, 0.28, 0.95, 1.00, 0.96);
        else                           cairo_set_source_rgba(cr, 1.00, 0.42, 0.48, 0.96);
        cairo_move_to(cr, tx, pr.y + 27.0);
        cairo_show_text(cr, act_buf);

        char top_buf[48];
        if (has_w) snprintf(top_buf, sizeof(top_buf), "TopIn:%s(%+.2f)", k_sens_short[top_inp], (double)top_w);
        else       snprintf(top_buf, sizeof(top_buf), "TopIn: N/A");

        double sep_x = tx + aext.x_advance + 4.0;
        cairo_set_source_rgba(cr, 0.56, 0.74, 0.88, 0.65);
        cairo_move_to(cr, sep_x, pr.y + 27.0);
        cairo_show_text(cr, "·");

        if (!has_w)             cairo_set_source_rgba(cr, 0.62, 0.78, 0.90, 0.75);
        else if (top_w >= 0.0f) cairo_set_source_rgba(cr, 0.74, 0.96, 0.88, 0.94);
        else                    cairo_set_source_rgba(cr, 1.00, 0.68, 0.70, 0.94);
        cairo_move_to(cr, sep_x + 7.0, pr.y + 27.0);
        cairo_show_text(cr, top_buf);

        cairo_restore(cr);
    } else if (ps >= 0) {
        int is_pinned = (s_pinned_sensor == ps);
        rounded_rect(cr, pr.x, pr.y, pr.w, pr.h, 6.0);
        cairo_set_source_rgba(cr, 0.012, 0.038, 0.080, 0.88);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        if (is_pinned) cairo_set_source_rgba(cr, 1.00, 0.84, 0.28, 0.65);
        else           cairo_set_source_rgba(cr, k_sens_col[ps][0], k_sens_col[ps][1], k_sens_col[ps][2], 0.62);
        cairo_stroke(cr);

        int top_dst = 0;
        float top_w = 0.0f;
        if (has_w) {
            float best_abs = -1.0f;
            for (int dst = 0; dst < 16; dst++) {
                float aw = fabsf(sens_w[dst][ps]);
                if (aw > best_abs) {
                    best_abs = aw;
                    top_dst = dst;
                    top_w = sens_w[dst][ps];
                }
            }
        }

        double tx = pr.x + 8.0;
        cairo_save(cr);
        cairo_rectangle(cr, tx - 1.0, pr.y + 1.0, pr.w - 14.0, pr.h - 2.0);
        cairo_clip(cr);

        char s_title[80];
        snprintf(s_title, sizeof(s_title), "S%d %s — %s", ps, k_sens_short[ps], k_sens_desc[ps]);
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.2);
        cairo_set_source_rgba(cr, k_sens_col[ps][0], k_sens_col[ps][1], k_sens_col[ps][2], 0.98);
        cairo_move_to(cr, tx, pr.y + 13.0);
        cairo_show_text(cr, s_title);

        char s_sub[80];
        if (has_w) {
            char dname[16];
            if (top_dst < 9) snprintf(dname, sizeof(dname), "N%d %s", top_dst, k_motor_short[top_dst]);
            else             snprintf(dname, sizeof(dname), "H%d", top_dst);
            snprintf(s_sub, sizeof(s_sub), "%d links · gain %.2f · Top -> %s (%+.2f)",
                     probe_out_cnt, (double)sens_mag[ps], dname, (double)top_w);
        } else {
            snprintf(s_sub, sizeof(s_sub), "Sensory input channel S%d (%s)", ps, ps >= 8 ? "Interoceptive/Social" : "External");
        }
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 8.2);
        cairo_set_source_rgba(cr, 0.78, 0.90, 0.98, 0.92);
        cairo_move_to(cr, tx, pr.y + 27.0);
        cairo_show_text(cr, s_sub);
        cairo_restore(cr);
    } else if (bottom_h > 0.0) {
        // Idle Footer: Auto-Translated "EVOLVED REFLEXES" Summary Strip (Top 3 direct S0..S15 -> N0..N8 circuits)
        rounded_rect(cr, pr.x, pr.y, pr.w, pr.h, 6.0);
        cairo_set_source_rgba(cr, 0.014, 0.036, 0.072, 0.68);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.75);
        cairo_set_source_rgba(cr, 0.30, 0.80, 1.00, 0.22);
        cairo_stroke(cr);

        // Line 1: EVOLVED REFLEXES title (left) + strong/512 syn summary + +/- key (right)
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 7.8);
        cairo_set_source_rgba(cr, 0.56, 0.90, 0.98, 0.92);
        cairo_move_to(cr, pr.x + 7.0, pr.y + 10.6);
        cairo_show_text(cr, "EVOLVED REFLEXES");

        char sum_buf[64];
        if (has_w) {
            if (is_wide) snprintf(sum_buf, sizeof(sum_buf), "%d strong / 512 INT8 syn", strong_syns);
            else         snprintf(sum_buf, sizeof(sum_buf), "%d/512 syn", strong_syns);
        } else {
            snprintf(sum_buf, sizeof(sum_buf), "512 INT8 syn (live)");
        }
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 7.4);
        cairo_text_extents_t s_ext;
        cairo_text_extents(cr, sum_buf, &s_ext);

        double key_w = is_wide ? 82.0 : 42.0;
        double sum_x = pr.x + pr.w - key_w - s_ext.width - 8.0;
        cairo_set_source_rgba(cr, 0.68, 0.86, 0.96, 0.84);
        cairo_move_to(cr, sum_x, pr.y + 10.6);
        cairo_show_text(cr, sum_buf);

        double kx = pr.x + pr.w - key_w;
        cairo_arc(cr, kx + 2.0, pr.y + 8.0, 2.0, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 0.20, 0.94, 1.00, 0.95);
        cairo_fill(cr);
        cairo_set_font_size(cr, 7.2);
        cairo_set_source_rgba(cr, 0.74, 0.94, 1.00, 0.86);
        cairo_move_to(cr, kx + 6.0, pr.y + 10.4);
        cairo_show_text(cr, is_wide ? "+Exc" : "+");

        double inh_off = is_wide ? 40.0 : 20.0;
        cairo_arc(cr, kx + inh_off + 2.0, pr.y + 8.0, 2.0, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 1.00, 0.34, 0.44, 0.95);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, 1.00, 0.72, 0.76, 0.86);
        cairo_move_to(cr, kx + inh_off + 6.0, pr.y + 10.4);
        cairo_show_text(cr, is_wide ? "-Inh" : "-");

        // Line 2: Scan all 16 x 9 = 144 direct sensory -> motor circuits and pick top 3 distinct (|w| >= 22)
        int top_s[3]   = { -1, -1, -1 };
        int top_m[3]   = { -1, -1, -1 };
        int top_raw[3] = {  0,  0,  0 };
        int top_abs[3] = {  0,  0,  0 };
        int rcnt = 0;

        if (has_w) {
            for (int m = 0; m < 9; m++) {
                for (int s = 0; s < 16; s++) {
                    int raw = (int)sens_i8[m][s];
                    int aw  = (raw < 0) ? -raw : raw;
                    if (aw < 22) continue;
                    // Insert into sorted top-3 list
                    int pos = -1;
                    for (int k = 0; k < 3; k++) {
                        if (aw > top_abs[k]) { pos = k; break; }
                    }
                    if (pos >= 0) {
                        for (int k = 2; k > pos; k--) {
                            top_s[k]   = top_s[k - 1];
                            top_m[k]   = top_m[k - 1];
                            top_raw[k] = top_raw[k - 1];
                            top_abs[k] = top_abs[k - 1];
                        }
                        top_s[pos]   = s;
                        top_m[pos]   = m;
                        top_raw[pos] = raw;
                        top_abs[pos] = aw;
                        if (rcnt < 3) rcnt++;
                    }
                }
            }
        }

        if (rcnt > 0) {
            double pad_x = 6.0;
            double gap_x = 5.0;
            double pill_w = (pr.w - pad_x * 2.0 - gap_x * (double)(rcnt - 1)) / (double)rcnt;
            double pill_y = pr.y + 15.0;
            double pill_h = 15.0;

            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, is_wide ? 8.2 : 7.5);
            for (int k = 0; k < rcnt; k++) {
                double px_p = pr.x + pad_x + (double)k * (pill_w + gap_x);
                Rect rp = { px_p, pill_y, pill_w, pill_h };
                int excit = (top_raw[k] > 0);
                double rr = excit ? 0.18 : 1.00;
                double rg = excit ? 0.92 : 0.34;
                double rb = excit ? 1.00 : 0.46;

                rounded_rect(cr, rp.x, rp.y, rp.w, rp.h, 4.0);
                cairo_set_source_rgba(cr, rr, rg, rb, 0.16);
                cairo_fill_preserve(cr);
                cairo_set_line_width(cr, 0.8);
                cairo_set_source_rgba(cr, rr, rg, rb, 0.72);
                cairo_stroke(cr);

                char rlbl[36];
                if (is_wide) {
                    snprintf(rlbl, sizeof(rlbl), "%s\xe2\x86\x92%c%s (%+.2f)",
                             k_sens_short[top_s[k]], excit ? '+' : '-', k_motor_short[top_m[k]],
                             (double)top_raw[k] / 64.0);
                } else {
                    snprintf(rlbl, sizeof(rlbl), "%s\xe2\x86\x92%c%s",
                             k_sens_short[top_s[k]], excit ? '+' : '-', k_motor_short[top_m[k]]);
                }
                cairo_text_extents_t rext;
                cairo_text_extents(cr, rlbl, &rext);
                cairo_save(cr);
                rounded_rect(cr, rp.x + 1.0, rp.y + 1.0, rp.w - 2.0, rp.h - 2.0, 3.5);
                cairo_clip(cr);
                if (excit) cairo_set_source_rgba(cr, 0.78, 0.98, 1.00, 0.98);
                else       cairo_set_source_rgba(cr, 1.00, 0.76, 0.80, 0.98);
                cairo_move_to(cr, rp.x + (rp.w - rext.width) * 0.5 - rext.x_bearing,
                                  rp.y + (rp.h - rext.height) * 0.5 - rext.y_bearing);
                cairo_show_text(cr, rlbl);
                cairo_restore(cr);

                if (pt_in(rp, g_ui.mouse_x, g_ui.mouse_y)) {
                    char rtip[160];
                    snprintf(rtip, sizeof(rtip),
                             "Evolved Reflex #%d: S%d %s -> %cN%d %s (INT8=%+d / w=%+.2f) — Hover/click nodes to probe",
                             k + 1, top_s[k], k_sens_short[top_s[k]],
                             excit ? '+' : '-', top_m[k], k_motor_short[top_m[k]],
                             top_raw[k], (double)top_raw[k] / 64.0);
                    set_tooltip_if_hovered(rp, rtip);
                }
            }
        } else {
            const char* hint = has_w
                ? "No strong direct reflexes (|w| >= 22) — hover/click nodes to probe"
                : "Hover or click any sensor or neuron to probe synapses & trace";
            cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 8.1);
            cairo_text_extents_t hext;
            cairo_text_extents(cr, hint, &hext);
            cairo_set_source_rgba(cr, 0.58, 0.78, 0.92, 0.74);
            cairo_move_to(cr, pr.x + fmax(6.0, (pr.w - hext.width) * 0.5), pr.y + 26.2);
            cairo_show_text(cr, hint);
        }
    }
}

// =========================================================================
// COMPACT 2-COL METER & LIFE-HISTORY / EVOLVABILITY CARD
// =========================================================================

static void draw_compact_meter(
    cairo_t* cr, double x, double y, double w, double lbl_w,
    const char* label, float frac, double r, double g, double b
) {
    frac = clampf_ui(frac, 0.0f, 1.0f);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.2);
    cairo_set_source_rgba(cr, 0.78, 0.88, 0.96, 0.92);
    cairo_move_to(cr, x, y + 9.2);
    cairo_show_text(cr, label);

    double pct_w = 30.0;
    double bx = x + lbl_w;
    double bw = fmax(18.0, w - lbl_w - pct_w - 4.0);
    rounded_rect(cr, bx, y + 2.0, bw, 7.5, 3.75);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
    cairo_fill(cr);

    if (frac > 0.01f) {
        rounded_rect(cr, bx, y + 2.0, fmax(4.5, bw * (double)frac), 7.5, 3.75);
        cairo_set_source_rgba(cr, r, g, b, 0.92);
        cairo_fill(cr);
    }

    char pct[16];
    snprintf(pct, sizeof(pct), "%d%%", (int)(frac * 100.0f + 0.5f));
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9.2);
    cairo_text_extents_t pext;
    cairo_text_extents(cr, pct, &pext);
    cairo_set_source_rgba(cr, 0.74, 0.86, 0.95, 0.90);
    cairo_move_to(cr, x + w - pext.width - 1.0, y + 9.0);
    cairo_show_text(cr, pct);
}

static void mut_gene_color(float val, double* out_r, double* out_g, double* out_b) {
    if (val < 0.80f) {
        // Cool cyan: conservative
        *out_r = 0.26; *out_g = 0.88; *out_b = 1.00;
    } else if (val <= 1.60f) {
        // Neutral slate-teal: balanced
        *out_r = 0.42; *out_g = 0.86; *out_b = 0.82;
    } else if (val <= 2.30f) {
        // Warm amber: elevated mutability
        *out_r = 1.00; *out_g = 0.74; *out_b = 0.26;
    } else {
        // Hyper-mutative magenta
        *out_r = 0.96; *out_g = 0.36; *out_b = 0.92;
    }
}

static void draw_life_history_card(cairo_t* cr, double x, double y, double w, double h) {
    Rect card = { x, y, w, h };
    rounded_rect(cr, card.x, card.y, card.w, card.h, 8.0);
    cairo_set_source_rgba(cr, 0.014, 0.040, 0.082, 0.74);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.85);
    cairo_set_source_rgba(cr, 0.34, 0.86, 0.94, 0.26);
    cairo_stroke(cr);

    float wear      = clampf_ui(g_ui.sel_wear, 0.0f, 1.0f);
    float integrity = 1.0f - wear;
    float cur_mat   = clampf_ui(g_ui.sel_cur_mat, 0.0f, 1.0f);
    float pub_min   = clampf_ui(g_ui.sel_repro_mat_min, 0.35f, 0.95f);
    float longevity = clampf_ui(g_ui.sel_longevity, 0.50f, 5.00f);
    int   is_mature = (cur_mat >= pub_min);

    double px = x + 8.0;
    double pw = w - 16.0;
    int tight = (w < 276.0);

    // ---- Row 1: Title + Repair/Longevity & Puberty Chips ----
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, tight ? 8.3 : 8.8);
    cairo_set_source_rgba(cr, 0.56, 0.92, 0.96, 0.96);
    cairo_move_to(cr, px, y + 12.0);
    cairo_show_text(cr, tight ? "LIFE & EVOLVABILITY" : "LIFE-HISTORY & EVOLVABILITY");

    // Right-aligned chips: [Repair 2.15x] [Puberty 62%]
    char pub_txt[24], rep_txt[24];
    snprintf(pub_txt, sizeof(pub_txt), tight ? "Pub %d%%" : "Puberty %d%%", (int)(pub_min * 100.0f + 0.5f));
    snprintf(rep_txt, sizeof(rep_txt), tight ? "Rep %.2fx" : "Repair %.2fx", (double)longevity);

    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, tight ? 7.6 : 8.0);
    cairo_text_extents_t pext, rext;
    cairo_text_extents(cr, pub_txt, &pext);
    cairo_text_extents(cr, rep_txt, &rext);

    double chip_h = 13.0;
    double chip_y = y + 3.0;
    double pub_w  = pext.width + 8.0;
    double rep_w  = rext.width + 8.0;
    Rect r_pub = { x + w - 7.0 - pub_w, chip_y, pub_w, chip_h };
    Rect r_rep = { r_pub.x - 4.0 - rep_w, chip_y, rep_w, chip_h };

    // Repair / Longevity chip
    double rep_t = clampf_ui((longevity - 1.10f) / (4.50f - 1.10f), 0.0f, 1.0f);
    double rr = 0.28 + rep_t * 0.14;
    double rg = 0.84 + rep_t * 0.14;
    double rb = 0.94 - rep_t * 0.24;
    rounded_rect(cr, r_rep.x, r_rep.y, r_rep.w, r_rep.h, 3.8);
    cairo_set_source_rgba(cr, rr, rg, rb, 0.16);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.75);
    cairo_set_source_rgba(cr, rr, rg, rb, 0.65);
    cairo_stroke(cr);
    cairo_set_source_rgba(cr, rr, rg, rb, 0.98);
    cairo_move_to(cr, r_rep.x + 4.0, chip_y + 9.4);
    cairo_show_text(cr, rep_txt);

    // Puberty chip
    double pr_r = is_mature ? 0.30 : 1.00;
    double pr_g = is_mature ? 0.96 : 0.78;
    double pr_b = is_mature ? 0.62 : 0.28;
    rounded_rect(cr, r_pub.x, r_pub.y, r_pub.w, r_pub.h, 3.8);
    cairo_set_source_rgba(cr, pr_r, pr_g, pr_b, 0.16);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.75);
    cairo_set_source_rgba(cr, pr_r, pr_g, pr_b, 0.68);
    cairo_stroke(cr);
    cairo_set_source_rgba(cr, pr_r, pr_g, pr_b, 0.98);
    cairo_move_to(cr, r_pub.x + 4.0, chip_y + 9.4);
    cairo_show_text(cr, pub_txt);

    if (pt_in(r_rep, g_ui.mouse_x, g_ui.mouse_y)) {
        char tip[144];
        snprintf(tip, sizeof(tip), "Repair / Longevity Gene: %.2fx (1.1x-4.5x) — slows age entropy & boosts N5 Heal efficiency",
                 (double)longevity);
        set_tooltip_if_hovered(r_rep, tip);
    }
    if (pt_in(r_pub, g_ui.mouse_x, g_ui.mouse_y)) {
        char tip[144];
        snprintf(tip, sizeof(tip), "Genetic Puberty Gate: %d%% Maturity required for N4 Repro (%s)",
                 (int)(pub_min * 100.0f + 0.5f), is_mature ? "CROSSED - Mature" : "Juvenile");
        set_tooltip_if_hovered(r_pub, tip);
    }

    // ---- Row 2: Integrity Bar (1 - wear: emerald >70% -> amber 35..70% -> crimson <35%) ----
    // When N5 Heal is actively repairing wear (g_ui.sel_is_healing != 0), show a subtle glowing cyan HEALING badge!
    double row_h = (h < 78.0) ? 13.5 : 15.0;
    double ry1 = y + 18.5;
    double ir, ig, ib;
    if (integrity > 0.70f)      { ir = 0.22; ig = 0.94; ib = 0.56; }
    else if (integrity >= 0.35f){ ir = 1.00; ig = 0.76; ib = 0.24; }
    else                        { ir = 1.00; ig = 0.34; ib = 0.38; }

    double lbl_w = tight ? 48.0 : 54.0;
    if (g_ui.sel_is_healing != 0) {
        double heal_pulse = 0.5 + 0.5 * sin((double)g_ui.anim_time_s * 5.2);
        double badge_x = px + (tight ? 44.0 : 45.0);
        double badge_w = 38.0;
        double badge_h = 10.5;
        double badge_y = ry1 + 0.5;
        double int_lbl_w = (badge_x - px) + badge_w + 5.0;
        draw_compact_meter(cr, px, ry1, pw, int_lbl_w, "Integrity", integrity, ir, ig, ib);

        // Soft glowing cyan HEALING pill directly beside Integrity label
        rounded_rect(cr, badge_x - 1.0, badge_y - 1.0, badge_w + 2.0, badge_h + 2.0, 4.0);
        cairo_set_source_rgba(cr, 0.16, 0.94, 1.00, 0.12 + heal_pulse * 0.12);
        cairo_fill(cr);

        rounded_rect(cr, badge_x, badge_y, badge_w, badge_h, 3.2);
        cairo_set_source_rgba(cr, 0.14, 0.92, 1.00, 0.22 + heal_pulse * 0.10);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.8);
        cairo_set_source_rgba(cr, 0.32, 0.98, 1.00, 0.72 + heal_pulse * 0.24);
        cairo_stroke(cr);

        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 6.8);
        cairo_text_extents_t hext;
        cairo_text_extents(cr, "HEALING", &hext);
        cairo_set_source_rgba(cr, 0.76, 1.00, 1.00, 0.98);
        cairo_move_to(cr, badge_x + (badge_w - hext.width) * 0.5 - hext.x_bearing,
                          badge_y + (badge_h - hext.height) * 0.5 - hext.y_bearing);
        cairo_show_text(cr, "HEALING");
    } else {
        draw_compact_meter(cr, px, ry1, pw, lbl_w, "Integrity", integrity, ir, ig, ib);
    }
    Rect r_int = { px, ry1, pw, row_h };
    if (pt_in(r_int, g_ui.mouse_x, g_ui.mouse_y)) {
        char tip[160];
        snprintf(tip, sizeof(tip),
                 g_ui.sel_is_healing
                     ? "Somatic Integrity: %d%% (ACTIVE N5 HEAL REPAIRING, Wear %d%%) — spending energy to restore body"
                     : "Somatic Integrity: %d%% (Wear %d%%) — bites, exertion & entropy add wear; N5 Heal repairs",
                 (int)(integrity * 100.0f + 0.5f), (int)(wear * 100.0f + 0.5f));
        set_tooltip_if_hovered(r_int, tip);
    }

    // ---- Row 3: Growth / Maturity Bar (cur_mat) with crisp Puberty Tick at repro_mat_min ----
    double ry2 = ry1 + row_h;
    double mr = is_mature ? 0.34 : 0.36;
    double mg = is_mature ? 0.94 : 0.82;
    double mb = is_mature ? 0.68 : 1.00;
    draw_compact_meter(cr, px, ry2, pw, lbl_w, "Maturity", cur_mat, mr, mg, mb);

    // Draw crisp vertical puberty threshold tick on top of Maturity bar track
    double pct_w = 30.0;
    double bx = px + lbl_w;
    double bw = fmax(18.0, pw - lbl_w - pct_w - 4.0);
    double tick_x = bx + bw * (double)pub_min;
    double bar_top = ry2 + 2.0;
    double bar_bot = bar_top + 7.5;
    cairo_set_line_width(cr, 1.7);
    cairo_set_source_rgba(cr, 1.00, 0.86, 0.30, 0.98);
    cairo_move_to(cr, tick_x, bar_top - 1.8);
    cairo_line_to(cr, tick_x, bar_bot + 1.8);
    cairo_stroke(cr);
    // Tiny top caret pip on puberty gate
    cairo_move_to(cr, tick_x, bar_top - 0.8);
    cairo_line_to(cr, tick_x - 2.6, bar_top - 3.6);
    cairo_line_to(cr, tick_x + 2.6, bar_top - 3.6);
    cairo_close_path(cr);
    cairo_set_source_rgba(cr, 1.00, 0.88, 0.34, 0.98);
    cairo_fill(cr);

    Rect r_mat = { px, ry2, pw, row_h };
    if (pt_in(r_mat, g_ui.mouse_x, g_ui.mouse_y)) {
        char tip[160];
        snprintf(tip, sizeof(tip), "Growth Maturity: %d%% (25%%->100%% via N6 Grow) | Puberty Gate: %d%% (%s)",
                 (int)(cur_mat * 100.0f + 0.5f), (int)(pub_min * 100.0f + 0.5f),
                 is_mature ? "Mature - Can Lay Eggs" : "Juvenile - Growing");
        set_tooltip_if_hovered(r_mat, tip);
    }

    // ---- Row 4: 5-Mini-Bar Evolvability / Mutability Strip ----
    double sy = ry2 + row_h + 2.0;
    double sh = fmax(18.0, (y + h - 5.0) - sy);
    static const char* const k_mut_lbl[5] = { "Glob", "BrnW", "BrnC", "BdyG", "BdyS" };
    static const char* const k_mut_tip[5] = {
        "Global Mutability Gene (0.15x-3.50x): scales overall genome mutation tempo",
        "Brain Weight Mutability (0.15x-3.00x): synaptic weight drift rate",
        "Brain Connection Mutability (0.15x-3.00x): synapse rewiring & topology rate",
        "Body Geometry Mutability (0.15x-3.00x): limb angle, length, radius & trait drift",
        "Body Structure Mutability (0.15x-3.00x): organ tissue swap, bud & prune rate"
    };
    float mut_vals[5] = {
        g_ui.sel_mut_global, g_ui.sel_mut_bw, g_ui.sel_mut_bc, g_ui.sel_mut_bg, g_ui.sel_mut_bs
    };
    float mut_max[5] = { 3.50f, 3.00f, 3.00f, 3.00f, 3.00f };

    double gap = 5.0;
    double col_w = (pw - gap * 4.0) / 5.0;
    for (int i = 0; i < 5; i++) {
        double cx0 = px + (double)i * (col_w + gap);
        float mv = clampf_ui(mut_vals[i], 0.15f, mut_max[i]);
        double norm = (double)((mv - 0.15f) / (mut_max[i] - 0.15f));
        double ref1 = (double)((1.00f - 0.15f) / (mut_max[i] - 0.15f));
        double cr_r, cr_g, cr_b;
        mut_gene_color(mv, &cr_r, &cr_g, &cr_b);

        // Label (left) + numeric value (right)
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, tight ? 7.0 : 7.6);
        cairo_set_source_rgba(cr, 0.68, 0.84, 0.94, 0.84);
        cairo_move_to(cr, cx0, sy + 8.5);
        cairo_show_text(cr, k_mut_lbl[i]);

        char vbuf[12];
        snprintf(vbuf, sizeof(vbuf), "%.1fx", (double)mv);
        cairo_text_extents_t vext;
        cairo_text_extents(cr, vbuf, &vext);
        cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 0.98);
        cairo_move_to(cr, cx0 + col_w - vext.width, sy + 8.5);
        cairo_show_text(cr, vbuf);

        // Mini bar track + fill + 1.0x reference tick
        double mb_y = sy + fmin(sh - 5.5, 12.0);
        double mb_h = 5.0;
        rounded_rect(cr, cx0, mb_y, col_w, mb_h, 2.5);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
        cairo_fill(cr);

        rounded_rect(cr, cx0, mb_y, fmax(3.5, col_w * norm), mb_h, 2.5);
        cairo_set_source_rgba(cr, cr_r, cr_g, cr_b, 0.92);
        cairo_fill(cr);

        double x1 = cx0 + col_w * ref1;
        cairo_set_line_width(cr, 0.85);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.45);
        cairo_move_to(cr, x1, mb_y - 0.8);
        cairo_line_to(cr, x1, mb_y + mb_h + 0.8);
        cairo_stroke(cr);

        Rect mr = { cx0, sy, col_w, sh };
        if (pt_in(mr, g_ui.mouse_x, g_ui.mouse_y)) {
            char tip[160];
            snprintf(tip, sizeof(tip), "%s | Value: %.2fx", k_mut_tip[i], (double)mv);
            set_tooltip_if_hovered(mr, tip);
        }
    }
}

// =========================================================================
// INSPECTOR 2.0 CARD RENDERER
// =========================================================================

static void draw_btn_if_valid(cairo_t* cr, Rect r, const char* label, int active,
                              double cr_r, double cr_g, double cr_b, double font_sz,
                              const char* tooltip) {
    if (r.w <= 1.0 || r.h <= 1.0) return;
    int hov = pt_in(r, g_ui.mouse_x, g_ui.mouse_y);
    draw_pill_btn(cr, r, label, active, hov, cr_r, cr_g, cr_b, font_sz);
    if (tooltip) set_tooltip_if_hovered(r, tooltip);
}

static void draw_max_btn_if_valid(cairo_t* cr, Rect r, int is_max, const char* tooltip) {
    if (r.w <= 1.0 || r.h <= 1.0) return;
    int hov = pt_in(r, g_ui.mouse_x, g_ui.mouse_y);
    draw_pill_btn(cr, r, "", is_max, hov, 0.34, 0.88, 1.00, 10.0);

    // Crisp vector diagonal expand (⤢) / restore (⤡) icon (guaranteed glyph-safe across all fonts!)
    double cx = r.x + r.w * 0.5;
    double cy = r.y + r.h * 0.5;
    double d  = fmin(r.w, r.h) * 0.24;
    if (d < 3.2) d = 3.2;
    if (d > 5.0) d = 5.0;
    double ah = d * 0.62;

    cairo_save(cr);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(cr, 1.25);
    if (is_max)   cairo_set_source_rgba(cr, 0.96, 0.99, 1.00, 0.98);
    else if (hov) cairo_set_source_rgba(cr, 0.92, 0.98, 1.00, 0.98);
    else          cairo_set_source_rgba(cr, 0.78, 0.88, 0.96, 0.88);

    // Diagonal shaft (bottom-left to top-right)
    cairo_move_to(cr, cx - d, cy + d);
    cairo_line_to(cr, cx + d, cy - d);
    if (!is_max) {
        // Outward arrowheads at top-right and bottom-left
        cairo_move_to(cr, cx + d - ah, cy - d);
        cairo_line_to(cr, cx + d,      cy - d);
        cairo_line_to(cr, cx + d,      cy - d + ah);

        cairo_move_to(cr, cx - d + ah, cy + d);
        cairo_line_to(cr, cx - d,      cy + d);
        cairo_line_to(cr, cx - d,      cy + d - ah);
    } else {
        // Inward arrowheads toward center
        double m = d * 0.22;
        cairo_move_to(cr, cx + m + ah, cy - m);
        cairo_line_to(cr, cx + m,      cy - m);
        cairo_line_to(cr, cx + m,      cy - m - ah);

        cairo_move_to(cr, cx - m - ah, cy + m);
        cairo_line_to(cr, cx - m,      cy + m);
        cairo_line_to(cr, cx - m,      cy + m + ah);
    }
    cairo_stroke(cr);
    cairo_restore(cr);

    if (tooltip) set_tooltip_if_hovered(r, tooltip);
}

void draw_inspector_card(cairo_t* cr, const UiLayout* L) {
    s_connectome_valid = 0;
    if (!g_ui.has_selected) {
        s_pinned_neuron = -1;
        s_pinned_sensor = -1;
        return;
    }
    reset_brain_probe_if_switched();
    draw_glass_panel(cr, L->inspect_card, 12.0, 0.84);

    const PelagicClade* clade = (g_ui.sel_lineage > 0)
                                ? pelagic_tree_find_by_id(g_ui.sel_lineage)
                                : NULL;

    // Collapsed 1-line glass pill mode (Ocean-First UX!)
    if (g_ui.min_inspect == 1) {
        double px = L->inspect_card.x + 11.0;
        double py = L->inspect_card.y + L->inspect_card.h * 0.5;
        double right_lim = L->inspect_card.x + L->inspect_card.w - 10.0;

        if (L->btn_close_ins.w > 1.0 && L->btn_close_ins.h > 1.0 &&
            pt_in(L->inspect_card, L->btn_close_ins.x + 1.0, L->btn_close_ins.y + 1.0)) {
            draw_btn_if_valid(cr, L->btn_close_ins, "x", 0,
                              1.0, 0.40, 0.42, 10.5, "Close Inspector [Esc]");
            if (L->btn_close_ins.x - 6.0 < right_lim) right_lim = L->btn_close_ins.x - 6.0;
        }
        if (L->btn_ins_min.w > 1.0 && L->btn_ins_min.h > 1.0 &&
            pt_in(L->inspect_card, L->btn_ins_min.x + 1.0, L->btn_ins_min.y + 1.0)) {
            draw_btn_if_valid(cr, L->btn_ins_min, "+", 0,
                              0.34, 0.88, 1.00, 11.0, "Expand Creature Inspector");
            if (L->btn_ins_min.x - 6.0 < right_lim) right_lim = L->btn_ins_min.x - 6.0;
        }

        char nm[48];
        if (clade && clade->sci_name[0] != '\0') snprintf(nm, sizeof(nm), "%s", clade->sci_name);
        else                                     snprintf(nm, sizeof(nm), "Swimmer #%d", g_ui.sel_global_id);

        char pill[96];
        double tr = 0.42, tg = 0.94, tb = 1.00;
        if (g_ui.sel_alive == 0) {
            snprintf(pill, sizeof(pill), "▸ %s · Dissolved", nm);
            tr = 0.72; tg = 0.82; tb = 0.92;
        } else if (g_ui.sel_alive < 0) {
            int bpct = (int)(clampf_ui(g_ui.sel_energy_frac, 0.0f, 1.0f) * 100.0f + 0.5f);
            snprintf(pill, sizeof(pill), "▸ Corpse #%d · %d%% Bio", g_ui.sel_global_id, bpct);
            tr = 0.90; tg = 0.86; tb = 0.70;
        } else if (g_ui.sel_age_s < 0.0f) {
            snprintf(pill, sizeof(pill), "▸ Egg · %s · %.1fs", nm, (double)(-g_ui.sel_age_s));
            tr = 0.98; tg = 0.64; tb = 0.78;
        } else {
            int epct = (int)(clampf_ui(g_ui.sel_energy_frac, 0.0f, 1.0f) * 100.0f + 0.5f);
            snprintf(pill, sizeof(pill), "▸ %s · G%d · %d%% E", nm, g_ui.sel_gen, epct);
        }

        cairo_save(cr);
        cairo_rectangle(cr, px - 2.0, L->inspect_card.y + 2.0,
                        fmax(32.0, right_lim - px + 2.0), L->inspect_card.h - 4.0);
        cairo_clip(cr);
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 11.2);
        cairo_set_source_rgba(cr, tr, tg, tb, 0.98);
        cairo_move_to(cr, px, py + 4.0);
        cairo_show_text(cr, pill);
        cairo_restore(cr);

        if (!(L->btn_close_ins.w > 1.0 && pt_in(L->btn_close_ins, g_ui.mouse_x, g_ui.mouse_y))) {
            set_tooltip_if_hovered(L->inspect_card, "Click to expand Creature Inspector");
        }
        return;
    }

    double x = L->inspect_card.x + 14.0;
    double y = L->inspect_card.y + 12.0;
    double w = L->inspect_card.w - 28.0;

    // Determine rightmost safe edge for row-1 title (avoiding all header buttons)
    double row1_right = x + w;
    double hdr_bottom = y + 20.0;
    Rect hdr_btns[5] = {
        L->btn_follow, L->btn_autochild, L->btn_ins_min, L->btn_ins_max, L->btn_close_ins
    };
    for (int i = 0; i < 5; i++) {
        if (hdr_btns[i].w > 1.0 && hdr_btns[i].h > 1.0) {
            if (hdr_btns[i].y < y + 20.0 && hdr_btns[i].x - 6.0 < row1_right) {
                row1_right = hdr_btns[i].x - 6.0;
            }
            if (hdr_btns[i].y < y + 48.0 && hdr_btns[i].y + hdr_btns[i].h > hdr_bottom) {
                hdr_bottom = hdr_btns[i].y + hdr_btns[i].h;
            }
        }
    }

    // Header Title: Species Latin sci_name (or fallback Swimmer #ID)
    char hdr[64];
    if (clade && clade->sci_name[0] != '\0') {
        snprintf(hdr, sizeof(hdr), "%s", clade->sci_name);
    } else {
        snprintf(hdr, sizeof(hdr), "SWIMMER #%d", g_ui.sel_global_id);
    }

    cairo_save(cr);
    cairo_rectangle(cr, x - 2.0, y - 4.0, fmax(36.0, row1_right - x + 2.0), 24.0);
    cairo_clip(cr);
    cairo_select_font_face(cr, "Fira Sans",
                           (clade && clade->sci_name[0] != '\0') ? CAIRO_FONT_SLANT_ITALIC : CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 13.0);
    cairo_set_source_rgba(cr, 0.38, 0.92, 1.0, 0.98);
    cairo_move_to(cr, x, y + 13.0);
    cairo_show_text(cr, hdr);
    cairo_restore(cr);

    // Header buttons: Follow [F], AutoChild, Collapse (—), Expand (⤢), Close (x)
    const char* follow_lbl = g_ui.follow_cam ? "Following" : "Follow [F]";
    if (L->btn_follow.w > 1.0 && L->btn_follow.w < 68.0) {
        follow_lbl = g_ui.follow_cam ? "Follow*" : "Follow";
    }
    const char* child_lbl = "AutoChild";
    if (L->btn_autochild.w > 1.0 && L->btn_autochild.w < 60.0) {
        child_lbl = g_ui.auto_follow_child ? "Child*" : "Child";
    }
    draw_btn_if_valid(cr, L->btn_follow, follow_lbl, g_ui.follow_cam,
                      0.24, 0.92, 0.62, 9.8, "Lock smooth Follow-Cam on this swimmer [F]");
    draw_btn_if_valid(cr, L->btn_autochild, child_lbl, g_ui.auto_follow_child,
                      0.34, 0.84, 1.00, 9.5, "Auto-follow offspring on death");
    draw_btn_if_valid(cr, L->btn_ins_min, "—", 0,
                      0.68, 0.86, 0.98, 10.4, "Collapse Inspector to 1-line pill");
    draw_max_btn_if_valid(cr, L->btn_ins_max, g_ui.max_pane == 2,
                          g_ui.max_pane == 2 ? "Restore Inspector size" : "Expand Inspector pane");
    draw_btn_if_valid(cr, L->btn_close_ins, "x", 0,
                      1.0, 0.40, 0.42, 11.0, "Close Inspector [Esc]");

    // Dissolved / vanished creature state
    if (g_ui.sel_alive == 0) {
        double sy = hdr_bottom + 14.0;
        if (g_ui.sel_uid != 0u) {
            char ubuf[48];
            snprintf(ubuf, sizeof(ubuf), "UID #%u · Clade #%d", g_ui.sel_uid, g_ui.sel_lineage);
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 10.0);
            cairo_set_source_rgba(cr, 0.64, 0.82, 0.94, 0.85);
            cairo_move_to(cr, x, sy);
            cairo_show_text(cr, ubuf);
            sy += 22.0;
        }
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_ITALIC, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 12.0);
        cairo_set_source_rgba(cr, 0.72, 0.82, 0.92, 0.88);
        cairo_move_to(cr, x, sy);
        cairo_show_text(cr, "Dissolved into algae or migrated.");
        cairo_move_to(cr, x, sy + 20.0);
        cairo_show_text(cr, g_ui.auto_follow_child
                            ? "AutoChild active: watching for offspring..."
                            : "Click any swimmer or corpse to inspect.");
        if (g_ui.sel_lineage > 0) {
            draw_btn_if_valid(cr, L->btn_ins_tree, "Tree [Y]", 0,
                              0.34, 0.88, 1.00, 10.0, "Open Tree of Life on this species [Y]");
        }
        return;
    }

    // Drifting corpse state
    if (g_ui.sel_alive < 0) {
        double sy = hdr_bottom + 8.0;
        rounded_rect(cr, x, sy, 122.0, 20.0, 6.0);
        cairo_set_source_rgba(cr, 0.80, 0.76, 0.62, 0.24);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1.0);
        cairo_set_source_rgba(cr, 0.82, 0.78, 0.64, 0.82);
        cairo_stroke(cr);
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 10.2);
        cairo_set_source_rgba(cr, 0.92, 0.88, 0.74, 1.0);
        cairo_move_to(cr, x + 10.0, sy + 14.0);
        cairo_show_text(cr, "DRIFTING CORPSE");

        if (g_ui.sel_uid != 0u) {
            char ubuf[48];
            snprintf(ubuf, sizeof(ubuf), "UID #%u", g_ui.sel_uid);
            cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
            cairo_set_font_size(cr, 9.8);
            cairo_set_source_rgba(cr, 0.72, 0.82, 0.90, 0.84);
            cairo_move_to(cr, x + 130.0, sy + 14.0);
            cairo_show_text(cr, ubuf);
        }

        double my = sy + 30.0;
        draw_meter(cr, x, my, w, "Biomass", g_ui.sel_energy_frac, 0.84, 0.78, 0.60);
        my += 24.0;
        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 11.2);
        cairo_set_source_rgba(cr, 0.74, 0.88, 0.82, 0.92);
        cairo_move_to(cr, x, my + 12.0);
        cairo_show_text(cr, "Edible by scavengers with jaw-snap.");
        cairo_move_to(cr, x, my + 30.0);
        cairo_show_text(cr, "Slowly decaying into detritus -> algae.");
        if (g_ui.sel_lineage > 0) {
            draw_btn_if_valid(cr, L->btn_ins_tree, "Tree [Y]", 0,
                              0.34, 0.88, 1.00, 10.0, "Open Tree of Life on this species [Y]");
        }
        return;
    }

    // Living creature sub-header: Incubating Egg Badge OR Diet Pill + UID / Gen / Age
    int is_egg = (g_ui.sel_age_s < 0.0f);
    const char* gname = "MIXED DIET";
    double gr = 1.0, gg = 0.78, gb = 0.24;
    if (g_ui.sel_diet < 0.35f)      { gname = "PLANT-LEAN"; gr = 0.24; gg = 0.94; gb = 0.56; }
    else if (g_ui.sel_diet > 0.65f) { gname = "MEAT-LEAN";  gr = 1.00; gg = 0.36; gb = 0.38; }

    double row2_y = y + 23.0;
    double row2_right = x + w;
    for (int i = 0; i < 5; i++) {
        if (hdr_btns[i].w > 1.0 && hdr_btns[i].h > 1.0 &&
            hdr_btns[i].y >= y + 18.0 && hdr_btns[i].y < y + 48.0) {
            if (hdr_btns[i].x - 6.0 < row2_right) row2_right = hdr_btns[i].x - 6.0;
        }
    }

    if (is_egg) {
        double pill_w = 104.0;
        rounded_rect(cr, x, row2_y, pill_w, 18.0, 5.5);
        cairo_set_source_rgba(cr, 0.98, 0.56, 0.74, 0.24);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.95);
        cairo_set_source_rgba(cr, 0.98, 0.56, 0.74, 0.88);
        cairo_stroke(cr);

        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.2);
        cairo_set_source_rgba(cr, 1.00, 0.72, 0.84, 1.0);
        cairo_move_to(cr, x + 7.5, row2_y + 12.5);
        cairo_show_text(cr, "INCUBATING EGG");

        char hbuf[64];
        snprintf(hbuf, sizeof(hbuf), "Hatches in %.1fs · G%d",
                 (double)(-g_ui.sel_age_s), g_ui.sel_gen);
        cairo_save(cr);
        cairo_rectangle(cr, x + pill_w + 4.0, row2_y - 2.0,
                        fmax(24.0, row2_right - (x + pill_w + 4.0)), 22.0);
        cairo_clip(cr);
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.4);
        cairo_set_source_rgba(cr, 1.00, 0.82, 0.90, 0.96);
        cairo_move_to(cr, x + pill_w + 6.0, row2_y + 12.5);
        cairo_show_text(cr, hbuf);
        cairo_restore(cr);
    } else {
        rounded_rect(cr, x, row2_y, 76.0, 18.0, 5.5);
        cairo_set_source_rgba(cr, gr, gg, gb, 0.24);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.9);
        cairo_set_source_rgba(cr, gr, gg, gb, 0.82);
        cairo_stroke(cr);

        cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        cairo_set_font_size(cr, 9.4);
        cairo_set_source_rgba(cr, gr, gg, gb, 1.0);
        cairo_move_to(cr, x + 7.0, row2_y + 12.5);
        cairo_show_text(cr, gname);

        char sub[96];
        if (g_ui.sel_uid != 0u) {
            snprintf(sub, sizeof(sub), "UID #%u · G%d · %ds",
                     g_ui.sel_uid, g_ui.sel_gen, (int)g_ui.sel_age_s);
        } else {
            snprintf(sub, sizeof(sub), "#%d · G%d · C%d · %ds",
                     g_ui.sel_global_id, g_ui.sel_gen, g_ui.sel_lineage, (int)g_ui.sel_age_s);
        }
        cairo_save(cr);
        cairo_rectangle(cr, x + 80.0, row2_y - 2.0, fmax(24.0, row2_right - (x + 80.0)), 22.0);
        cairo_clip(cr);
        cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 9.6);
        cairo_set_source_rgba(cr, 0.76, 0.88, 0.96, 0.90);
        cairo_move_to(cr, x + 82.0, row2_y + 12.5);
        cairo_show_text(cr, sub);
        cairo_restore(cr);
    }

    double my = fmax(row2_y + 23.0, hdr_bottom + 6.0);

    // ---------------------------------------------------------------------
    // Modular Anatomy Box (Animated Blueprint + 7-Tissue Breakdown)
    // ---------------------------------------------------------------------
    double anat_h = (g_ui.max_pane == 2 && L->inspect_card.h > 620.0) ? 78.0 : 64.0;
    rounded_rect(cr, x, my, w, anat_h, 8.0);
    cairo_set_source_rgba(cr, 0.015, 0.04, 0.08, 0.68);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.8);
    if (is_egg) cairo_set_source_rgba(cr, 0.98, 0.56, 0.74, 0.42);
    else        cairo_set_source_rgba(cr, 0.32, 0.80, 1.0, 0.24);
    cairo_stroke(cr);

    float sel_rgb[3] = { (float)gr, (float)gg, (float)gb };
    if (clade && (clade->cur_rgb[0] + clade->cur_rgb[1] + clade->cur_rgb[2]) > 0.08f) {
        sel_rgb[0] = clade->cur_rgb[0];
        sel_rgb[1] = clade->cur_rgb[1];
        sel_rgb[2] = clade->cur_rgb[2];
    }
    double bp_scale = (anat_h > 70.0) ? 60.0 : 50.0;
    if (is_egg) {
        double epulse = 0.5 + 0.5 * sin((double)g_ui.anim_time_s * 4.5);
        cairo_arc(cr, x + 48.0, my + anat_h * 0.5, bp_scale * 0.50 + epulse * 1.8, 0.0, 2.0 * M_PI);
        cairo_set_source_rgba(cr, 0.98, 0.56, 0.74, 0.14 + epulse * 0.08);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 1.2);
        cairo_set_source_rgba(cr, 0.98, 0.62, 0.78, 0.62 + epulse * 0.22);
        cairo_stroke(cr);
    }
    draw_modular_body_animated(cr, x + 48.0, my + anat_h * 0.5, is_egg ? bp_scale * 0.78 : bp_scale,
                               g_ui.sel_body, g_ui.sel_diet, sel_rgb, is_egg ? 0.90 : 0.98,
                               is_egg ? (g_ui.anim_time_s * 2.2f) : (g_ui.anim_time_s * 5.0f));

    int32_t stis[TREE_TISSUE_COUNT], ssegs = 0;
    pelagic_analyze_body(g_ui.sel_body, stis, &ssegs);
    char bsum[80];
    snprintf(bsum, sizeof(bsum), is_egg ? "EMBRYO ANATOMY (%d segs)" : "MODULAR ANATOMY (%d segs)", ssegs);
    cairo_select_font_face(cr, "Fira Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9.8);
    if (is_egg) cairo_set_source_rgba(cr, 1.00, 0.74, 0.86, 0.96);
    else        cairo_set_source_rgba(cr, 0.74, 0.92, 1.00, 0.95);
    cairo_move_to(cr, x + 98.0, my + 16.0);
    cairo_show_text(cr, bsum);

    static const char* const t_sh[TREE_TISSUE_COUNT] = {
        "Mus", "Dig", "Arm", "Sen", "Sto", "Ven", "Brd"
    };
    static const double t_col[TREE_TISSUE_COUNT][3] = {
        {0.34, 0.88, 0.98}, {0.36, 0.92, 0.56}, {0.78, 0.86, 0.96},
        {0.44, 0.94, 1.00}, {0.98, 0.78, 0.28}, {0.82, 0.36, 1.00},
        {0.98, 0.56, 0.74}
    };
    double col_step = (w - 100.0) / 4.0;
    double row_gap  = (anat_h > 70.0) ? 20.0 : 17.0;
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9.0);
    for (int t = 0; t < TREE_TISSUE_COUNT; t++) {
        double tx = x + 98.0 + (double)(t % 4) * col_step;
        double ty = my + 34.0 + (double)(t / 4) * row_gap;
        cairo_set_source_rgba(cr, t_col[t][0], t_col[t][1], t_col[t][2], stis[t] > 0 ? 0.96 : 0.34);
        snprintf(bsum, sizeof(bsum), "%s:%d", t_sh[t], stis[t]);
        cairo_move_to(cr, tx, ty);
        cairo_show_text(cr, bsum);
    }
    my += anat_h + 7.0;

    // ---------------------------------------------------------------------
    // Compact Physiology Grid + Energy Ledger + Life-History & Evolvability
    // (Side-by-side in Expanded mode for massive Brain Probe canvas!)
    // ---------------------------------------------------------------------
    EnergyLedger el = compute_energy_ledger(g_ui.sel_body);
    int side_by_side = (g_ui.max_pane == 2 && w >= 460.0 && g_ui.sel_has_life != 0);
    double phys_x = x;
    double phys_w = side_by_side ? ((w - 10.0) * 0.5) : w;
    double py = my;
    double bar_step = 13.8;
    double c_gap = 8.0;
    double cw2 = (phys_w - c_gap) * 0.5;
    double clbl = side_by_side ? 36.0 : 40.0;

    draw_compact_meter(cr, phys_x, py, phys_w, clbl, "Energy", g_ui.sel_energy_frac, 0.26, 0.88, 1.00);
    py += bar_step;
    draw_compact_meter(cr, phys_x,             py, cw2, clbl, "PlantG", g_ui.sel_plant_gut, 0.24, 0.94, 0.56);
    draw_compact_meter(cr, phys_x + cw2 + c_gap, py, cw2, clbl, "MeatG", g_ui.sel_meat_gut,  1.00, 0.36, 0.38);
    py += bar_step;
    draw_compact_meter(cr, phys_x,             py, cw2, clbl, "Diet",   g_ui.sel_diet,      1.00, 0.78, 0.24);
    draw_compact_meter(cr, phys_x + cw2 + c_gap, py, cw2, clbl, "Armor", g_ui.sel_arm,       0.74, 0.86, 0.98);
    py += bar_step;
    draw_compact_meter(cr, phys_x,             py, cw2, clbl, "Jaws",   g_ui.sel_jaw,       1.00, 0.38, 0.42);
    draw_compact_meter(cr, phys_x + cw2 + c_gap, py, cw2, clbl, "Toxin", g_ui.sel_tox,       0.76, 0.44, 1.00);
    py += bar_step + 3.0;

    // Live Energy & Digestion Ledger Strip (MaxE / Vision / Upkeep / Stomach Chunk Size)
    double ledger_h = 20.0;
    Rect ledger_r = { phys_x, py, phys_w, ledger_h };
    rounded_rect(cr, ledger_r.x, ledger_r.y, ledger_r.w, ledger_r.h, 6.0);
    cairo_set_source_rgba(cr, 0.015, 0.045, 0.09, 0.72);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 0.75);
    cairo_set_source_rgba(cr, 0.36, 0.82, 1.0, 0.22);
    cairo_stroke(cr);

    float gut_total = g_ui.sel_plant_gut + g_ui.sel_meat_gut;
    float chk = clampf_ui(g_ui.sel_chunk_sz, 0.0f, 1.0f);
    const char* chk_cls = (chk < 0.33f) ? "Fine" : ((chk < 0.67f) ? "Med" : "Coarse");

    double lc_w = phys_w * 0.25;
    char lbuf[36];
    cairo_select_font_face(cr, "Fira Mono", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, side_by_side ? 7.8 : 8.4);

    // Col 1: MaxE (boosted by Storage)
    snprintf(lbuf, sizeof(lbuf), "MaxE %.2f", el.max_e);
    cairo_set_source_rgba(cr, 0.98, 0.80, 0.32, el.stor_cap > 0.01f ? 0.98 : 0.78);
    cairo_move_to(cr, phys_x + 5.0, py + 13.3);
    cairo_show_text(cr, lbuf);

    // Col 2: Vision (boosted by Sensor)
    snprintf(lbuf, sizeof(lbuf), "Vis %.2fx", el.vis_mult);
    cairo_set_source_rgba(cr, 0.40, 0.94, 1.00, el.sens_gain > 0.01f ? 0.98 : 0.78);
    cairo_move_to(cr, phys_x + lc_w + 4.0, py + 13.3);
    cairo_show_text(cr, lbuf);

    // Col 3: Upkeep multiplier
    snprintf(lbuf, sizeof(lbuf), "Upk %.2fx", el.upkeep_mult);
    cairo_set_source_rgba(cr, 1.00, 0.56, 0.46, 0.94);
    cairo_move_to(cr, phys_x + lc_w * 2.0 + 4.0, py + 13.3);
    cairo_show_text(cr, lbuf);

    // Col 4: Live Stomach Bite Chunk Coarseness (Fine / Med / Coarse when stomach has food)
    if (gut_total > 0.005f) {
        snprintf(lbuf, sizeof(lbuf), "Chk %s", chk_cls);
        if (chk < 0.33f)      cairo_set_source_rgba(cr, 0.30, 0.96, 0.72, 0.98);
        else if (chk < 0.67f) cairo_set_source_rgba(cr, 1.00, 0.80, 0.30, 0.98);
        else                  cairo_set_source_rgba(cr, 1.00, 0.48, 0.34, 0.98);
    } else {
        snprintf(lbuf, sizeof(lbuf), "Chk --");
        cairo_set_source_rgba(cr, 0.58, 0.74, 0.86, 0.56);
    }
    cairo_move_to(cr, phys_x + lc_w * 3.0 + 4.0, py + 13.3);
    cairo_show_text(cr, lbuf);

    // Subtle column dividers
    cairo_set_line_width(cr, 0.65);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.10);
    for (int c = 1; c <= 3; c++) {
        cairo_move_to(cr, phys_x + lc_w * (double)c, py + 3.5);
        cairo_line_to(cr, phys_x + lc_w * (double)c, py + ledger_h - 3.5);
    }
    cairo_stroke(cr);

    if (pt_in(ledger_r, g_ui.mouse_x, g_ui.mouse_y)) {
        char ltip[160];
        if (gut_total > 0.005f) {
            snprintf(ltip, sizeof(ltip),
                     "Energy %.2f/%.2f | Vis %.2fx | Upk %.2fx | Gut Chunk: %s (%d%% — Fine digests fast, Coarse needs N8 Acid)",
                     el.cur_e, el.max_e, el.vis_mult, el.upkeep_mult,
                     chk_cls, (int)(chk * 100.0f + 0.5f));
        } else {
            snprintf(ltip, sizeof(ltip),
                     "Energy %.2f/%.2f (Stor +%d%%) | Vis %.2fx (Sens +%d%%) | Upk %.2fx | Stomach empty (Chunk --)",
                     el.cur_e, el.max_e, (int)(el.stor_cap * 105.7f + 0.5f),
                     el.vis_mult, (int)(el.sens_gain * 85.0f + 0.5f), el.upkeep_mult);
        }
        set_tooltip_if_hovered(ledger_r, ltip);
    }

    double phys_end = py + ledger_h;
    if (g_ui.sel_has_life) {
        if (side_by_side) {
            double life_x = phys_x + phys_w + 10.0;
            double life_w = w - phys_w - 10.0;
            double life_h = fmax(78.0, phys_end - my);
            draw_life_history_card(cr, life_x, my, life_w, life_h);
            my = fmax(phys_end, my + life_h) + 6.0;
        } else {
            double life_y = phys_end + 5.0;
            double life_h = (L->inspect_card.h >= 600.0) ? 78.0 : 73.0;
            draw_life_history_card(cr, x, life_y, w, life_h);
            my = life_y + life_h + 6.0;
        }
    } else {
        my = phys_end + 6.0;
    }

    // ---------------------------------------------------------------------
    // Real 16-Neuron INT8 CTRNN Interactive Brain Probe & Connectome
    // ---------------------------------------------------------------------
    double brain_bot = L->inspect_card.y + L->inspect_card.h - 66.0;
    if (L->btn_ins_tree.h > 1.0 && L->btn_ins_tree.y > my + 50.0) {
        brain_bot = L->btn_ins_tree.y - 7.0;
    }
    draw_ctrnn_connectome(cr, x, my, w, brain_bot - my);

    // ---------------------------------------------------------------------
    // Interactive Creature Action Buttons (2 rows x 3 pills)
    // ---------------------------------------------------------------------
    draw_btn_if_valid(cr, L->btn_ins_tree,  "Tree [Y]", 0,
                      0.34, 0.88, 1.00, 9.8, "Open Tree of Life focused on this species [Y]");
    draw_btn_if_valid(cr, L->btn_ins_zoo,   "Save Zoo", 0,
                      0.26, 0.92, 0.62, 9.8, "Save specimen DNA & brain to SQLite Specimen Zoo");
    draw_btn_if_valid(cr, L->btn_ins_clone, "Clone",    0,
                      0.42, 0.82, 1.00, 9.8, "Clone this swimmer beside its current position");

    draw_btn_if_valid(cr, L->btn_ins_mut,   "Mutate",   0,
                      0.82, 0.44, 1.00, 9.8, "Mutate body morphology & INT8 CTRNN synapses");
    draw_btn_if_valid(cr, L->btn_ins_feed,  "Feed",     0,
                      0.98, 0.78, 0.26, 9.8, "Restore energy & fill digestive gut");
    draw_btn_if_valid(cr, L->btn_ins_kill,  "Kill",     0,
                      1.00, 0.36, 0.40, 9.8, "Terminate swimmer into an edible drifting corpse");
}

// =========================================================================
// INSPECTOR 2.0 MOUSE HANDLER
// =========================================================================

int32_t handle_inspector_mouse(const UiLayout* L, double mx, double my, int left_click) {
    if (!g_ui.has_selected) return UI_ACT_NONE;
    if (!pt_in(L->inspect_card, mx, my)) return UI_ACT_NONE;

    if (left_click) {
        if (L->btn_close_ins.w > 1.0 && pt_in(L->btn_close_ins, mx, my)) {
            s_pinned_neuron = -1;
            s_pinned_sensor = -1;
            return UI_ACT_CLOSE_INSPECT;
        }

        if (g_ui.min_inspect == 1) {
            g_ui.min_inspect = 0;
            return UI_ACT_CONSUMED;
        }

        if (L->btn_ins_min.w > 1.0 && pt_in(L->btn_ins_min, mx, my)) {
            g_ui.min_inspect = 1;
            if (g_ui.max_pane == 2) g_ui.max_pane = 0;
            return UI_ACT_CONSUMED;
        }
        if (L->btn_ins_max.w > 1.0 && pt_in(L->btn_ins_max, mx, my)) {
            g_ui.max_pane = (g_ui.max_pane == 2) ? 0 : 2;
            return UI_ACT_CONSUMED;
        }
        if (L->btn_follow.w > 1.0 && pt_in(L->btn_follow, mx, my))       return UI_ACT_TOGGLE_FOLLOW;
        if (L->btn_autochild.w > 1.0 && pt_in(L->btn_autochild, mx, my)) return UI_ACT_TOGGLE_AUTOCHILD;

        if ((g_ui.sel_alive > 0 || g_ui.sel_lineage > 0) &&
            L->btn_ins_tree.w > 1.0 && pt_in(L->btn_ins_tree, mx, my)) {
            return UI_ACT_OPEN_TREE_CLADE;
        }
        if (g_ui.sel_alive > 0) {
            if (L->btn_ins_zoo.w > 1.0 && pt_in(L->btn_ins_zoo, mx, my))     return UI_ACT_INSPECT_SAVEZOO;
            if (L->btn_ins_clone.w > 1.0 && pt_in(L->btn_ins_clone, mx, my)) return UI_ACT_INSPECT_CLONE;
            if (L->btn_ins_mut.w > 1.0 && pt_in(L->btn_ins_mut, mx, my))     return UI_ACT_INSPECT_MUTATE;
            if (L->btn_ins_feed.w > 1.0 && pt_in(L->btn_ins_feed, mx, my))   return UI_ACT_INSPECT_FEED;
            if (L->btn_ins_kill.w > 1.0 && pt_in(L->btn_ins_kill, mx, my))   return UI_ACT_INSPECT_KILL;

            // Interactive CTRNN Brain Probe: click neuron or sensor (or its label) to pin/unpin
            if (s_connectome_valid) {
                int hit_n = find_hit_node(s_neuron_x, s_neuron_y, 16, mx, my, 13.5);
                if (hit_n < 0) {
                    for (int i = 0; i < 9; i++) {
                        if (pt_in(s_motor_row_r[i], mx, my)) { hit_n = i; break; }
                    }
                }
                int hit_s = -1;
                if (hit_n < 0) {
                    hit_s = find_hit_node(s_sensor_x, s_sensor_y, 16, mx, my, 11.0);
                    if (hit_s < 0) {
                        for (int s = 0; s < 16; s++) {
                            if (pt_in(s_sensor_row_r[s], mx, my)) { hit_s = s; break; }
                        }
                    }
                }
                if (hit_n >= 0) {
                    s_pinned_neuron = (s_pinned_neuron == hit_n) ? -1 : hit_n;
                    s_pinned_sensor = -1;
                } else if (hit_s >= 0) {
                    s_pinned_sensor = (s_pinned_sensor == hit_s) ? -1 : hit_s;
                    s_pinned_neuron = -1;
                } else {
                    s_pinned_neuron = -1;
                    s_pinned_sensor = -1;
                }
            }
        }
    }

    return UI_ACT_CONSUMED;
}
