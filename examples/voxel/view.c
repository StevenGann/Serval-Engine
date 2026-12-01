// The view: a landscape from a height map and a color map, drawn the way
// the flight simulators of the early 1990s drew theirs. All of it is the
// game's own: the engine gives the pixels (surface.h) and the hardware
// stretches them.
//
// The method. For each column of the picture a ray leaves the eye along the
// ground, and stops at a row of places, near to far. At each place it reads
// the map, one cell: how high the ground is there and its color. The height
// is projected onto the screen (higher ground and nearer ground come out
// higher up); if that is above everything the column has drawn so far, the
// column gets that color from there down to what it had, and remembers its
// new top. Ground hidden behind nearer ground comes out lower than the top
// and draws nothing. So every pixel is written once, there is no sorting,
// and no geometry: just the map. When the top reaches row 0 the column is
// full and its ray stops.
//
// The places are a cell apart near the eye and further apart the further
// they are (two cells after some steps, then three, and so on), so 60 to
// 200 of them reach hundreds of cells: detail where it shows.
//
// How it is made to fit the GBA:
//   - 120 columns, each two screen pixels wide, and the surface on its side
//     (game.c: surface_set_transform(0, 0, 0, FX(1), FX(1) / 2, 0)), so that
//     a column of the view is the first 160 bytes of a surface row:
//     consecutive in memory. A column is drawn in a buffer in fast RAM and
//     copied to video memory a word at a time (video memory can't store
//     single bytes: surface.h). What is put in the buffer goes in a word at
//     a time too (fill()), but for spans of one to three pixels, which most
//     in the distance are: those are one to three stores and nothing else.
//   - A cell is 16 bits, height and color: one read from the cartridge per
//     place. A position is 32 bits for one trip around the world (voxel.h),
//     so the map's wrap-around is free and the cell's index is two shifts.
//   - Columns in pairs. Near the eye, where a cell is wider than two of
//     them, the right column of a pair keeps the near ground the left one
//     drew and walks only the rest of its ray (PAIR_UNTIL). In the distance
//     the two stop at different distances, each halfway between the
//     other's, and each needs half as many stops (STAGGER_FROM).
//   - No multiplication to walk the ray: its place moves by a step, two
//     additions, and the step grows by itself every so often. One
//     multiplication to project: the ground's height times a number from a
//     table with an entry per step (the scale over the distance), added to
//     another (the eye's height times the same, worked out once a picture).
//   - The sky is not drawn at all: its pixels are color 0, transparent, and
//     the backdrop behind them is a gradient, a color per screen line
//     (raster_backdrop(), view_sky()): 160 colors that cost none of the 256.
//   - Fog: the far steps look their colors up in a table that gives the
//     color under so much haze (terrain_fog, made with the map, copied to
//     fast RAM), only for the spans that are drawn. The last steps are all haze, the color of
//     the sky at the horizon, so the world ends without an edge.
//   - view_draw() runs in IWRAM as ARM code (SERVAL_IWRAM_CODE), and on the
//     GBA the walk of a column, where nearly all the time goes, is written
//     by hand in assembly (column.s, whose comment says what that buys):
//     view_draw() there sets a column up and column.s walks it. The same
//     walk in C is below (view_draw_plain() on the GBA, view_draw() itself
//     in other builds). Change one and the other must follow: voxel_bench
//     draws 48 pictures both ways and fails if a pixel differs (CTest
//     voxel_columns_agree).

#include "voxel.h"

// --- Sine ------------------------------------------------------------------------

#define SIN_STEPS 4096
static s32 sin_table[SIN_STEPS] SERVAL_EWRAM_BSS;

// The table by turning a vector of length 1 a step at a time: no sine is
// needed to make one but the first step's, and there is no floating point
// here.
static void sin_build(void) {
    const int64_t step_cos = 1073740561, step_sin = 1647099; // of a 4,096th turn, 2.30
    int64_t c = 1 << 30, s = 0;
    for (int i = 0; i < SIN_STEPS; i++) {
        sin_table[i] = (s32)((s + (1 << 13)) >> 14);
        int64_t next = (c * step_cos - s * step_sin) >> 30;
        s = (s * step_cos + c * step_sin) >> 30;
        c = next;
    }
}

int view_sin(u16 angle) {
    return sin_table[angle >> 4];
}

int view_cos(u16 angle) {
    return sin_table[((u32)angle + 0x4000) >> 4 & (SIN_STEPS - 1)];
}

// --- The steps -------------------------------------------------------------------

// The nearest place a ray stops at, in cells. From there its steps are 1
// cell long, then 2, then 3, a number of steps of each length.
#define NEAREST 3

// A height is this many screen pixels at distance 1: the picture is 240
// pixels wide for a view 90 degrees wide, so a cell at distance 1 is 120
// pixels, and three of the map's heights are a cell (the landscape is baked
// with that relief: terrain/bake.py).
#define SCALE 40

#define MAX_STEPS 200

// Near the eye two columns side by side look at the same cells: a cell
// PAIR_UNTIL away is two columns wide, and nearer ones are wider. So the
// columns go in pairs: the left one walks its whole ray, and the right one
// starts where the left one stood at `pair`, the run that begins PAIR_UNTIL
// cells out, with the ground the left one had drawn by then.
#define PAIR_UNTIL 30

// Far from the eye the two columns of a pair take turns instead: from
// STAGGER_FROM cells out, where the left one stops at distances z1, z2, z3,
// the right one stops halfway between them. Ground wider than two columns,
// as nearly all of it is out there, is then seen at twice as many distances
// as either column walks, so each walks half as many: from there the steps
// are twice as long as they would be. Not nearer than that: there a step is
// several rows on the screen, and columns that differ by half of one show
// as a comb.
#define STAGGER_FROM 96

// Further out than a column is two cells wide, and then four, a ray reads
// the coarser maps (terrain_map_half from HALF_FROM cells, terrain_map_quarter
// from QUARTER_FROM): one cell of them for all the cells a column covers
// there, which the full map would give one of, a different one every
// picture. Far ground then keeps its colors as the eye moves instead of
// sparkling, and a far ridge its height, because a coarse cell is as high as
// its highest part.
#define HALF_FROM 120
#define QUARTER_FROM 240

// Each detail was as much as fit in a whole number of sixtieths of a second
// on the GBA with the walk in C: 2, 3 and 4 of them a picture. With
// column.s FINE takes 3, like NORMAL: 30, 20 and 20 pictures a second
// (measured in main.c's comment).
static const struct {
    u16 far; // how far a ray goes, in cells
    u8 per;  // steps of each length, up to STAGGER_FROM
} details[DETAIL_COUNT] = {
    [DETAIL_FAST] = {380, 9},    // 59 steps, the last ones 18 cells long
    [DETAIL_NORMAL] = {560, 40}, // 138 steps, 10
    [DETAIL_FINE] = {640, 90},   // 194 steps, 8
};

// For each step, the scale over its distance with 12 fraction bits: times
// a height with 4 fraction bits, 16 bits right, is rows on screen. [0] for
// the left column of a pair and [1] for the right one.
static u32 step_scale[2][MAX_STEPS] SERVAL_EWRAM_BSS;
// And how long the step from it to the next is, in cells.
static u8 step_length[MAX_STEPS] SERVAL_EWRAM_BSS;

// The steps in runs that share a length of step and a strength of fog.
typedef struct {
    const u8* fog; // fog_colors[level], or NULL where there is no fog
    u8 steps;
    u8 longer; // the steps are this many cells longer from this run on
    u8 half;   // the half cells the right column of a pair moves out by
               // where this run starts, to be half a step beyond the left
    u8 map;    // 0: terrain_map, 1: terrain_map_half, 2: terrain_map_quarter;
               // plus BAND_PAIR on the run the right column of a pair starts at
} Band;
#define BAND_MAP 3
#define BAND_PAIR 0x80
#ifdef SERVAL_GBA
_Static_assert(sizeof(Band) == 8, "column.s reads a Band as two words");
#endif
// (One more than there are: a run of no steps ends them.)
#define MAX_BANDS (MAX_STEPS / 3 + TERRAIN_FOG_LEVELS + 6)
static Band bands[MAX_BANDS];
static u32 band_count;
static u32 step_count;

static struct {
    const Band* band; // the first run the right column walks itself
    u32 step;         // the number of that run's first step
    u32 distance;     // how far out that step is, in cells
    u32 length;       // how long the steps before that run are, in cells
} pair;

// terrain_fog's tables for the levels with fog, in fast RAM: they are read
// for every span drawn in the distance.
static u8 fog_colors[TERRAIN_FOG_LEVELS + 1][256];

void view_set(int detail, bool fog) {
    // The steps' lengths, and how far the last step is. A cell longer
    // every `per` steps; from STAGGER_FROM twice as long, growing twice as
    // fast.
    u32 steps = 0, far = NEAREST;
    for (u32 length = 1, grow = 1, run = 0; steps < MAX_STEPS; steps++) {
        if (grow == 1 && far >= STAGGER_FROM) {
            length *= 2;
            grow = 2;
            run = 0;
        }
        step_length[steps] = (u8)length;
        if (far + length >= details[detail].far)
            break;
        far += length;
        if (++run * grow >= details[detail].per) {
            length += grow;
            run = 0;
        }
    }
    steps++;

    // Fog from 45% of the way; the last step is all haze.
    u32 fog_from = far * 45 / 100;
    u32 z = NEAREST;
    u32 level = 0;
    u32 map = 0;
    bool staggered = false;
    band_count = 0;
    step_count = steps;
    pair.band = NULL;
    bands[0] = (Band){NULL, 0, 0, 0, 0};
    for (u32 i = 0; i < steps; i++) {
        u32 length = step_length[i];
        u32 longer = i > 0 ? length - step_length[i - 1] : 0;
        bool stagger_here = !staggered && z >= STAGGER_FROM;
        staggered |= stagger_here;
        step_scale[0][i] = ((u32)SCALE << 12) / z;
        step_scale[1][i] = staggered ? ((u32)SCALE << 13) / (2 * z + length) : step_scale[0][i];
        u32 map_now = z >= QUARTER_FROM ? 2 : z >= HALF_FROM ? 1 : 0;
        u32 now = 0;
        // (No fog on the full map: its loop has no lookup. It ends before any
        // detail's fog begins.)
        if (fog && z > fog_from && map_now) {
            now = 1 + (z - fog_from) * TERRAIN_FOG_LEVELS / (far - fog_from);
            if (now > TERRAIN_FOG_LEVELS || i == steps - 1)
                now = TERRAIN_FOG_LEVELS;
        }
        bool pair_here = !pair.band && z >= PAIR_UNTIL;
        if (now != level || longer || pair_here || stagger_here || map_now != map) {
            level = now;
            map = map_now;
            u32 half = stagger_here ? length : staggered ? longer : 0;
            bands[++band_count] =
                (Band){map ? fog_colors[level] : NULL, 0, (u8)longer, (u8)half, (u8)map};
        }
        if (pair_here) {
            pair = (typeof(pair)){&bands[band_count], i, z, length - longer};
            bands[band_count].map |= BAND_PAIR;
        }
        bands[band_count].steps++;
        z += length;
    }
    band_count++;
    bands[band_count] = (Band){NULL, 0, 0, 0, 0};
}

// --- The sky ---------------------------------------------------------------------

// The backdrop's colors from 160 rows above the highest horizon to 160 below
// the lowest: the zenith's blue, paler towards the horizon, haze below it.
#define SKY_ABOVE (HORIZON_MAX + 8)
static Color sky[SKY_ABOVE + SURFACE_H] SERVAL_EWRAM_BSS;

static void sky_build(void) {
    const Color zenith = COLOR_RGB(40, 96, 208);
    for (int i = 0; i < SKY_ABOVE + SURFACE_H; i++) {
        // i rows above the horizon: SKY_ABOVE - i.
        int above = SKY_ABOVE - i;
        if (above <= 0) {
            sky[i] = terrain_haze;
        } else {
            // Quick to leave the haze, slow to reach the zenith.
            u32 t = (u32)above * 256 / SKY_ABOVE;
            t = 256 - ((256 - t) * (256 - t) >> 8);
            sky[i] = color_mix(terrain_haze, zenith, t);
        }
    }
}

const Color* view_sky(int horizon) {
    return &sky[SKY_ABOVE - int_clamp(horizon, 0, SKY_ABOVE)];
}

void view_init(void) {
    for (u32 level = 0; level <= TERRAIN_FOG_LEVELS; level++)
        for (u32 i = 0; i < 256; i++)
            fog_colors[level][i] = terrain_fog[level][i];
    sin_build();
    sky_build();
    view_set(DETAIL_NORMAL, true);
}

// --- Drawing ---------------------------------------------------------------------

// For each step, what view_draw() projects with: the screen row of a height
// h is (project[c][2 * step] + h * project[c][2 * step + 1]) >> 16, c as for
// step_scale.
static s32 project[2][MAX_STEPS * 2];

// The column being drawn. Words, because it is copied as words. Before it a
// word that column.s's short spans may write to, and before that one that
// nothing may: view_guard().
typedef u32 __attribute__((may_alias)) Quad;
static u32 line_and_spare[2 + VIEW_ROWS / 4];
#define line (line_and_spare + 2)

bool view_guard(void) {
    return line_and_spare[0] == 0;
}

// The drawing is optimized in a Debug build too (GCC): unoptimized,
// view_draw() is 9 KB with its three loops (a map each), which does not fit
// in IWRAM beside the engine's own debug code.
#if !defined(__OPTIMIZE__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize("O2")
#endif

// The projection for an eye: a height h at a step is (eye - h) * scale rows
// below the horizon.
static inline __attribute__((always_inline)) void project_for(const Eye* eye) {
    for (int c = 0; c < 2; c++) {
        int eye_height = eye->height;
        int horizon = eye->horizon << 16;
        s32* out = project[c];
        for (const u32* scale = step_scale[c]; scale < step_scale[c] + step_count; scale++) {
            *out++ = horizon + eye_height * (int)*scale;
            *out++ = -(int)(*scale << 4);
        }
    }
}

// Gives the bytes from `to` back to `from` one color, and maybe up to 3
// bytes before `from` too: a column is drawn from the bottom up, so what
// lies above a span is not drawn yet, and whatever is put there is drawn
// over, by the ground that shows there or at last by the sky. That lets
// all but the first few bytes go a word at a time with nothing to finish:
// most spans are a pixel or two, and are one or two stores. (volatile: or
// the compiler calls memset(), which is in ROM and slow.)
static inline __attribute__((always_inline)) void fill(u8* from, u8* to, u32 color) {
    volatile u8* out = to;
    while ((uintptr_t)out & 3) {
        *--out = (u8)color;
        if (out <= (volatile u8*)from)
            return;
    }
    color |= color << 8;
    color |= color << 16;
    volatile Quad* words = (volatile Quad*)out;
    do
        *--words = color;
    while ((u8*)words > from);
}

#ifdef SERVAL_GBA
// column.s: the walk of a column's ray from `band` on, the sky above what it
// drew, and the copy of the column to `out`.
typedef struct {
    Place x, y;
    u32 step_x, step_y;
    const s32* step;
    int top;
    const Band* band;
    u32 cell_x, cell_y;
    u32 half_x, half_y;
    int pair_top;
    u8* out;
} Ray;
void voxel_column(Ray* ray, u8* rows);

// The picture on the GBA: each column set up here as in view_draw_plain()
// and walked by column.s.
SERVAL_IWRAM_CODE void view_draw(const Eye* eye, u8* page) {
    int ahead_x = view_cos(eye->angle), ahead_y = view_sin(eye->angle);
    int right_x = -ahead_y, right_y = ahead_x;
    int ray_x = ahead_x - right_x + right_x / VIEW_COLS;
    int ray_y = ahead_y - right_y + right_y / VIEW_COLS;
    int across_x = right_x * 2 / VIEW_COLS, across_y = right_y * 2 / VIEW_COLS;
    project_for(eye);

    Ray ray;
    ray.pair_top = 0;
    for (int col = 0; col < VIEW_COLS; col++, ray_x += across_x, ray_y += across_y) {
        u32 cell_x = (u32)ray_x << (PLACE_SHIFT - 16), cell_y = (u32)ray_y << (PLACE_SHIFT - 16);
        ray.cell_x = cell_x;
        ray.cell_y = cell_y;
        ray.out = page + col * SURFACE_W;
        if (col & 1) {
            ray.top = ray.pair_top;
            ray.step = project[1] + pair.step * 2;
            ray.band = pair.band;
            ray.half_x = (u32)((s32)cell_x >> 1);
            ray.half_y = (u32)((s32)cell_y >> 1);
            ray.x = eye->x + cell_x * pair.distance;
            ray.y = eye->y + cell_y * pair.distance;
            ray.step_x = cell_x * pair.length;
            ray.step_y = cell_y * pair.length;
        } else {
            ray.top = VIEW_ROWS;
            ray.half_x = ray.half_y = 0;
            ray.step = project[0];
            ray.band = bands;
            ray.x = eye->x + cell_x * NEAREST;
            ray.y = eye->y + cell_y * NEAREST;
            ray.step_x = cell_x;
            ray.step_y = cell_y;
            ray.pair_top = 0; // if the near ground fills the column
        }
        voxel_column(&ray, (u8*)line);
    }
}
#endif

// The picture in C: what web builds draw with, and what the GBA's (above,
// with column.s) must agree with to the pixel (voxel_bench compares them).
#ifdef SERVAL_GBA
void view_draw_plain(const Eye* eye, u8* page) {
#else
void view_draw(const Eye* eye, u8* page) {
#endif
    // Ahead and to the right, 16 fraction bits. The view is 90 degrees wide:
    // at distance 1 its edges are 1 to the sides.
    int ahead_x = view_cos(eye->angle), ahead_y = view_sin(eye->angle);
    int right_x = -ahead_y, right_y = ahead_x;
    // The leftmost column's ray (through the middle of the column) and what
    // a column adds to it.
    int ray_x = ahead_x - right_x + right_x / VIEW_COLS;
    int ray_y = ahead_y - right_y + right_y / VIEW_COLS;
    int across_x = right_x * 2 / VIEW_COLS, across_y = right_y * 2 / VIEW_COLS;

    project_for(eye);
    const u16* map = terrain_map;
    const u16* map_half = terrain_map_half;
    const u16* map_quarter = terrain_map_quarter;
    u8* rows = (u8*)line;
    int pair_top = 0;
    const Band* pair_band = pair.band;

    for (int col = 0; col < VIEW_COLS; col++, ray_x += across_x, ray_y += across_y) {
        // A ray's direction has 16 fraction bits, a Place 22. The step is a
        // cell of distance at first.
        u32 cell_x = (u32)ray_x << (PLACE_SHIFT - 16), cell_y = (u32)ray_y << (PLACE_SHIFT - 16);
        Place x, y;
        u32 step_x, step_y;
        u32 half_x, half_y; // half a cell along the ray, for the right column
        int top;            // the rows from here down are drawn
        const s32* step;
        const Band* band;
        const Band* bands_end = bands + band_count;
        if (col & 1) {
            // The right column of a pair: the buffer still holds the left
            // one, whose rows from `pair_top` down are the near ground, this
            // column's too (what the left one drew above them is drawn over,
            // as ever).
            top = pair_top;
            if (top == 0)
                goto full;
            step = project[1] + pair.step * 2;
            band = pair_band;
            half_x = (u32)((s32)cell_x >> 1); // signed: rays point both ways
            half_y = (u32)((s32)cell_y >> 1);
            x = eye->x + cell_x * pair.distance;
            y = eye->y + cell_y * pair.distance;
            step_x = cell_x * pair.length;
            step_y = cell_y * pair.length;
        } else {
            top = VIEW_ROWS;
            half_x = half_y = 0;
            step = project[0];
            band = bands;
            x = eye->x + cell_x * NEAREST;
            y = eye->y + cell_y * NEAREST;
            step_x = cell_x;
            step_y = cell_y;
            pair_top = 0; // if the near ground fills the column
        }
// One place: the cell there, its row, and the column down from that row if it
// shows above what is drawn. COLOR is the cell's color number, or what the
// fog makes of it; MAP is the map to read, whose cells are 1 << COARSER
// cells wide.
#define PLACE(COLOR, MAP, COARSER)                                                                 \
    do {                                                                                           \
        u32 cell = (MAP)[(y >> (PLACE_SHIFT + (COARSER))) << (TERRAIN_BITS - (COARSER)) |          \
                         x >> (PLACE_SHIFT + (COARSER))];                                          \
        int row = (step[0] + step[1] * (int)(cell & 255)) >> 16;                                   \
        step += 2;                                                                                 \
        x += step_x;                                                                               \
        y += step_y;                                                                               \
        if (row < top) {                                                                           \
            u32 color = COLOR;                                                                     \
            if (top - row <= 3 && row >= 0) {                                                      \
                /* One to three pixels, as most spans in the distance are. */                      \
                volatile u8* out = rows + row;                                                     \
                out[0] = (u8)color;                                                                \
                if (top - row > 1) {                                                               \
                    out[1] = (u8)color;                                                            \
                    if (top - row > 2)                                                             \
                        out[2] = (u8)color;                                                        \
                }                                                                                  \
            } else {                                                                               \
                if (row < 0)                                                                       \
                    row = 0;                                                                       \
                fill(rows + row, rows + top, color);                                               \
            }                                                                                      \
            top = row;                                                                             \
            if (row == 0)                                                                          \
                goto full;                                                                         \
        }                                                                                          \
    } while (0)
// A run of places, four to a turn of the loop, entered part of the way into
// its first turn when the run is not a multiple of four long.
#define PLACES(COLOR, MAP, COARSER)                                                                \
    switch (band->steps & 3) {                                                                     \
        do {                                                                                       \
        case 0:                                                                                    \
            PLACE(COLOR, MAP, COARSER);                                                            \
            /* fallthrough */                                                                      \
        case 3:                                                                                    \
            PLACE(COLOR, MAP, COARSER);                                                            \
            /* fallthrough */                                                                      \
        case 2:                                                                                    \
            PLACE(COLOR, MAP, COARSER);                                                            \
            /* fallthrough */                                                                      \
        case 1:                                                                                    \
            PLACE(COLOR, MAP, COARSER);                                                            \
        } while (step < end);                                                                      \
    }
        do {
            const u8* fog = band->fog;
            const s32* end = step + band->steps * 2;
            if (band == pair_band)
                pair_top = top;
            if (band->longer) {
                step_x += cell_x * band->longer;
                step_y += cell_y * band->longer;
            }
            if (band->half) {
                x += half_x * band->half;
                y += half_y * band->half;
            }
            // The near runs read the full map and have no fog, so no
            // lookup that would change nothing; the far ones read the
            // coarser maps through the fog's table (which changes nothing
            // either where the fog has not begun or is turned off).
            if ((band->map & BAND_MAP) == 0) {
                PLACES(cell >> 8, map, 0);
            } else if ((band->map & BAND_MAP) == 1) {
                PLACES(fog[cell >> 8], map_half, 1);
            } else {
                PLACES(fog[cell >> 8], map_quarter, 2);
            }
        } while (++band < bands_end);
        // The sky over it: color 0, through which the backdrop shows.
        fill(rows, rows + top, 0);
    full:;

        // To the page: this column is surface row `col`.
        {
            volatile Quad* out = (volatile Quad*)(page + col * SURFACE_W);
            const u32* in = line;
            for (int i = 0; i < VIEW_ROWS / 4; i += 8) {
                out[i] = in[i];
                out[i + 1] = in[i + 1];
                out[i + 2] = in[i + 2];
                out[i + 3] = in[i + 3];
                out[i + 4] = in[i + 4];
                out[i + 5] = in[i + 5];
                out[i + 6] = in[i + 6];
                out[i + 7] = in[i + 7];
            }
        }
    }
}

#if !defined(__OPTIMIZE__) && defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
