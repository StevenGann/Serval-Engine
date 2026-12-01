#ifndef VOXEL_H
#define VOXEL_H

// The voxel example's parts: the terrain (made at build time), the view
// that draws it (view.c), the flight (game.c) and the numbers on screen
// (hud.c).

#include "serval/serval.h"

// --- The terrain (tools/make-voxel-terrain.py, from terrain/*.png) -------------

// The world: TERRAIN_SIZE x TERRAIN_SIZE cells on a torus.
#define TERRAIN_BITS 10
#define TERRAIN_SIZE (1 << TERRAIN_BITS)
// How many strengths of fog there are colors for, besides none.
#define TERRAIN_FOG_LEVELS 8

// A cell: its color number in the high byte, its height (0-255) in the low.
extern const u16 terrain_map[TERRAIN_SIZE * TERRAIN_SIZE];
// The same world at half and at a quarter of the size, for the distance: a
// cell of them is 2 x 2 and 4 x 4 cells of terrain_map, as high as the
// highest of those and of their average color.
extern const u16 terrain_map_half[(TERRAIN_SIZE / 2) * (TERRAIN_SIZE / 2)];
extern const u16 terrain_map_quarter[(TERRAIN_SIZE / 4) * (TERRAIN_SIZE / 4)];
// The surface's colors.
extern const Color terrain_colors[256];
// terrain_fog[level][color]: that color under `level` eighths of haze.
extern const u8 terrain_fog[TERRAIN_FOG_LEVELS + 1][256];
// The haze: the sky's color at the horizon.
extern const Color terrain_haze;

// The height of the sea in the map.
#define TERRAIN_SEA 12

// --- Places -------------------------------------------------------------------

// A place on the map along one axis: cells with 22 fraction bits, so that 32
// bits hold exactly one trip around the world and wrapping costs nothing.
typedef u32 Place;
#define PLACE_SHIFT (32 - TERRAIN_BITS)
#define PLACE_ONE (1u << PLACE_SHIFT)

// The height of the ground at a place.
static inline int terrain_height(Place x, Place y) {
    return terrain_map[(y >> PLACE_SHIFT) << TERRAIN_BITS | x >> PLACE_SHIFT] & 255;
}

// Sine and cosine with 16 fraction bits (65536 is 1.0), 4,096 steps a turn:
// finer than math.h's, for a view that turns less than a pixel at a time and
// looks 500 cells far. `angle` is in turns, as everywhere (0x10000 a turn).
int view_sin(u16 angle);
int view_cos(u16 angle);

// --- The view (view.c) --------------------------------------------------------

// The picture: VIEW_COLS columns of VIEW_ROWS pixels, each column shown two
// screen pixels wide.
#define VIEW_COLS 120
#define VIEW_ROWS 160

// How much of the world a picture shows, and at what cost.
enum { DETAIL_FAST, DETAIL_NORMAL, DETAIL_FINE, DETAIL_COUNT };

typedef struct {
    Place x, y;  // where the eye is
    u16 angle;   // where it looks: 0 is along +x, ANGLE_DEG(90) along +y
    int height;  // how high it is: the map's heights with 4 fraction bits
    int horizon; // the screen row of the horizon: lower to look up
} Eye;

// Once, before anything else of the view.
void view_init(void);
// Chooses a DETAIL_* and whether the distance fades into haze.
void view_set(int detail, bool fog);
// Draws the world as `eye` sees it into `page` (surface_pixels()).
void view_draw(const Eye* eye, u8* page);
#ifdef SERVAL_GBA
// The same picture by the C that other builds draw with, where the GBA's
// view_draw() walks its columns in assembly (column.s): for voxel_bench,
// which checks that the two agree. Slow: it runs from ROM.
void view_draw_plain(const Eye* eye, u8* page);
#endif
// Whether the word in front of the column's buffer is still untouched: a
// span drawn from above the top of the screen without being cut off there
// would have written to it. For voxel_bench.
bool view_guard(void);
// The sky for a horizon: 160 backdrop colors, one a screen line
// (raster_backdrop()).
const Color* view_sky(int horizon);

// The rows the horizon may be on.
#define HORIZON_MIN 8
#define HORIZON_MAX 120

// --- The flight (game.c) ------------------------------------------------------

void game_init(void);
// One picture: reads the buttons, flies for `ticks` sixtieths of a second,
// draws.
void game_frame(u32 ticks);

// --- The numbers (hud.c) ------------------------------------------------------

// After surface_begin(): loads the digits.
void hud_load(void);
// Draws `value` (0-999) with its last digit ending at screen column x.
void hud_number(int x, int y, u32 value);

#endif // VOXEL_H
