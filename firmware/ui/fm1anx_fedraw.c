/* fm1anx_fedraw.c - Free EG drawing: points on a tempo grid -> the AN1x's 192 steps. plieuwski */
#include "fm1anx_fedraw.h"
#include "fm1anx_mem.h"

static const uint8_t k_per_bar[FM1ANX_FD_GRIDS] = { 2, 4, 8, 12, 16, 24, 32 };
static const char *const k_grid_bar[FM1ANX_FD_GRIDS] = { "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" };
static const uint8_t k_per_len[FM1ANX_FD_GRIDS] = { 4, 8, 12, 16, 24, 32, 64 };
static const char *const k_grid_sec[FM1ANX_FD_GRIDS] = { "4 pts", "8 pts", "12 pts", "16 pts", "24 pts", "32 pts", "64 pts" };
static const float k_bars[8] = { 0.5f, 1.f, 1.5f, 2.f, 3.f, 4.f, 6.f, 8.f };   /* Length 2..9 (as perf) */
static const char *const k_curve[FM1ANX_FD_CURVES] = { "step", "line", "smooth", "fast", "slow" };
static const char *const k_shape[FM1ANX_FD_SHAPES] = { "--", "flat", "ramp up", "ramp dn", "triangle", "sine", "square", "random" };

static inline int is_bars(int len) { return len >= 2 && len <= 9; }

void fm1anx_fd_init(fm1anx_fd_t *d)
{
    memset(d, 0, sizeof *d);
    d->grid = 4; d->track = -1; d->seed = 1;
    for (int k = 0; k < FM1ANX_FD_MAXSEG; k++) d->curve[k] = FM1ANX_FD_LINE;
}

int fm1anx_fd_segments(int grid, int len_raw)
{
    grid = grid < 0 ? 0 : grid >= FM1ANX_FD_GRIDS ? FM1ANX_FD_GRIDS - 1 : grid;
    int n = is_bars(len_raw) ? (int)(k_bars[len_raw - 2] * (float)k_per_bar[grid] + 0.5f) : k_per_len[grid];
    return n < 1 ? 1 : n > FM1ANX_FD_MAXSEG ? FM1ANX_FD_MAXSEG : n;
}

const char *fm1anx_fd_grid_name(int grid, int len_raw)
{
    grid = grid < 0 ? 0 : grid >= FM1ANX_FD_GRIDS ? FM1ANX_FD_GRIDS - 1 : grid;
    return is_bars(len_raw) ? k_grid_bar[grid] : k_grid_sec[grid];
}
const char *fm1anx_fd_curve_name(int c) { return c >= 0 && c < FM1ANX_FD_CURVES ? k_curve[c] : "?"; }
const char *fm1anx_fd_shape_name(int s) { return s >= 0 && s < FM1ANX_FD_SHAPES ? k_shape[s] : "?"; }

void fm1anx_fd_load(fm1anx_fd_t *d, const uint8_t *trk, int nseg)
{
    d->nseg = (uint8_t)nseg;
    for (int k = 0; k <= nseg; k++) {                /* the steps at the points */
        int s = (k * 192 + nseg / 2) / nseg; if (s > 191) s = 191;
        int v = (int)trk[s] - 128;
        d->val[k] = (int8_t)(v < -127 ? -127 : v > 127 ? 127 : v);
    }
    if (d->cur > nseg) d->cur = (uint8_t)nseg;
}

void fm1anx_fd_view(fm1anx_fd_t *d, const uint8_t *free_eg, int track, int len_raw)
{
    int n = fm1anx_fd_segments(d->grid, len_raw);
    if (d->track != track || d->nseg != n) {
        d->track = (int8_t)track; d->slew = 0;
        fm1anx_fd_load(d, free_eg + 192 * track, n);
    }
}

static float ease(int c, float f)
{
    switch (c) {
    case FM1ANX_FD_STEP:   return 0.f;
    case FM1ANX_FD_SMOOTH: return f * f * (3.f - 2.f * f);
    case FM1ANX_FD_FAST:   { float g = 1.f - f; return 1.f - g * g * g; }
    case FM1ANX_FD_SLOW:   return f * f * f;
    default:               return f;
    }
}

void fm1anx_fd_render(const fm1anx_fd_t *d, uint8_t *trk)
{
    int n = d->nseg ? d->nseg : 1;
    float y[192];
    for (int s = 0; s < 192; s++) {                  /* step s plays at s/192 of the length (as perf); the last one is the end point */
        float x = s < 191 ? (float)s * (float)n / 192.f : (float)n;
        int k = (int)x; if (k >= n) k = n - 1;
        float f = x - (float)k, a = (float)d->val[k], b = (float)d->val[k + 1];
        y[s] = a + (b - a) * ease(d->curve[k], f);
    }
    if (d->slew) {                                   /* slew: a lag of up to one grid step, run twice so a loop joins */
        float tau = (float)d->slew / 127.f * (192.f / (float)n), c = 1.f / (1.f + tau), z = y[191];
        for (int pass = 0; pass < 2; pass++)
            for (int s = 0; s < 192; s++) { z += (y[s] - z) * c; if (pass) y[s] = z; }
    }
    for (int s = 0; s < 192; s++) {
        int v = 128 + (int)(y[s] + (y[s] >= 0.f ? 0.5f : -0.5f));
        trk[s] = (uint8_t)(v < 1 ? 1 : v > 255 ? 255 : v);
    }
}

void fm1anx_fd_shape(fm1anx_fd_t *d, int shape)
{
    int n = d->nseg ? d->nseg : 1;
    d->shape = (uint8_t)shape;
    for (int k = 0; k <= n; k++) {
        float t = (float)k / (float)n, v;
        switch (shape) {
        case FM1ANX_FD_SH_FLAT:   v = 0.f; break;
        case FM1ANX_FD_SH_UP:     v = -64.f + 128.f * t; break;
        case FM1ANX_FD_SH_DOWN:   v = 64.f - 128.f * t; break;
        case FM1ANX_FD_SH_TRI:    v = t < 0.5f ? -64.f + 256.f * t : 192.f - 256.f * t; break;
        case FM1ANX_FD_SH_SINE:   v = 64.f * (t < 0.5f ? 16.f * t * (0.5f - t) : -16.f * (t - 0.5f) * (1.f - t)); break;   /* parabolic sine */
        case FM1ANX_FD_SH_SQUARE: v = (k & 1) ? -64.f : 64.f; break;
        case FM1ANX_FD_SH_RANDOM: d->seed = (uint8_t)(d->seed * 109u + 89u); v = (float)((int)d->seed - 128) * 0.75f; break;
        default: return;
        }
        d->val[k] = (int8_t)(v < -127.f ? -127 : v > 127.f ? 127 : (int)v);
        if (k < n) d->curve[k] = shape == FM1ANX_FD_SH_SQUARE || shape == FM1ANX_FD_SH_RANDOM ? FM1ANX_FD_STEP
                               : shape == FM1ANX_FD_SH_SINE ? FM1ANX_FD_SMOOTH : FM1ANX_FD_LINE;
    }
}
