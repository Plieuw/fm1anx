/* fm1anx_fedraw.h - Free EG drawing (as Yamaha's AN1x Edit, on the FM-1's 4 knobs).
 * A track is drawn as points on a tempo grid (1/2 .. 1/32 of a bar, triplets too, or 4..64 points for a length in
 * seconds); between the points a curve (step, line, smooth, fast, slow), over all of it a slew. The result is
 * rendered into the AN1x's own 192 steps (1..255, 128 = no move), so the voice stays AN1x data: SysEx, AN1x Edit,
 * the hardware. The points are only the editor's view: on a track they are read back from the 192 steps.
 * plieuwski */
#ifndef FM1ANX_FEDRAW_H
#define FM1ANX_FEDRAW_H

#include <stdint.h>

#define FM1ANX_FD_MAXSEG 128
enum { FM1ANX_FD_STEP, FM1ANX_FD_LINE, FM1ANX_FD_SMOOTH, FM1ANX_FD_FAST, FM1ANX_FD_SLOW, FM1ANX_FD_CURVES };
enum { FM1ANX_FD_SH_NONE, FM1ANX_FD_SH_FLAT, FM1ANX_FD_SH_UP, FM1ANX_FD_SH_DOWN, FM1ANX_FD_SH_TRI, FM1ANX_FD_SH_SINE,
       FM1ANX_FD_SH_SQUARE, FM1ANX_FD_SH_RANDOM, FM1ANX_FD_SHAPES };
#define FM1ANX_FD_GRIDS 7

typedef struct {
    int8_t  val[FM1ANX_FD_MAXSEG + 1];   /* point values, -127..+127 (the knob's move) */
    uint8_t curve[FM1ANX_FD_MAXSEG];     /* the curve from point k to k+1 */
    uint8_t grid, cur, slew, shape;      /* grid index, cursor point, slew 0..127, last shape applied */
    int8_t  track;                       /* the track loaded, -1 none */
    uint8_t nseg;                        /* segments (points - 1) of the loaded view */
    uint8_t seed;
} fm1anx_fd_t;

void fm1anx_fd_init(fm1anx_fd_t *d);
/* segments for a grid at a Free EG Length (common 0x5E, raw) */
int  fm1anx_fd_segments(int grid, int len_raw);
const char *fm1anx_fd_grid_name(int grid, int len_raw);
const char *fm1anx_fd_curve_name(int c);
const char *fm1anx_fd_shape_name(int s);
/* view track t of the 192-step data (free_eg = all 4 tracks); reloads when the track or segment count changed */
void fm1anx_fd_view(fm1anx_fd_t *d, const uint8_t *free_eg, int track, int len_raw);
void fm1anx_fd_load(fm1anx_fd_t *d, const uint8_t *trk192, int nseg);
/* the drawing into the track's 192 steps */
void fm1anx_fd_render(const fm1anx_fd_t *d, uint8_t *trk192);
void fm1anx_fd_shape(fm1anx_fd_t *d, int shape);

#endif
