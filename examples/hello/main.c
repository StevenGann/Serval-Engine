// hello: the smallest complete Serval Engine game.
//
// Demonstrates:
//   - Defining sprites' data by hand (tiles, palette, SpriteAsset, sprite
//     table, SpriteGroup) in the same form Studio Advance's build generates
//   - Loading a sprite group and drawing sprites every frame, choosing a
//     sprite's frame (a walk cycle, a blink) and flipping it to face left
//   - Keeping a position on screen with int_clamp, and moving along a curve
//     with fx_sin
//   - The frame loop (frame_begin / frame_end) and reading buttons
//   - Setting the backdrop color and printing text
//
// What to expect when booting the ROM:
//   - A green meadow dotted with grass tufts and white, pink and blue flowers,
//     in two patches and scattered between. "HELLO!" at the top,
//     "D-PAD: WALK   A: RUN" at the bottom. A pink butterfly flutters over
//     the meadow in a slow figure of eight.
//   - A serval kitten with a shadow stands in the center and blinks now and
//     then. The D-pad walks it one pixel per frame, its legs stepping and its
//     body turning to face left or right; holding A runs at three pixels per
//     frame with quicker steps. It stops at the edges of the screen and walks
//     in front of the flowers.
//   - No sound.
//   (In mGBA's default keyboard mapping, the D-pad is the arrow keys and A is X.)
//
// Uses only Serval Engine's API; no third-party headers.

#include "serval/serval.h"

// --- Assets ------------------------------------------------------------------

enum { SPR_KITTEN, SPR_SHADOW, SPR_DECOR, SPR_BUTTERFLY, SPRITE_COUNT };

// Pixels are 4 bits each, an index into the palette below; 0 is transparent.
// A u32 holds one row of an 8x8 tile, its lowest hex digit the leftmost pixel,
// so the rows read mirrored. A 16x16 frame is four tiles: top left, top right,
// bottom left, bottom right. The kitten's frame 0, with 1 drawn as #:
//
//      ....##......##..       Frames: 0 standing, 1 blinking,
//      ...#44#....#44#.       2-7 walking, 8-13 running.
//      ...#564####465#.
//      ...#4662422464#.       1 outline    5 white
//      ....#32242223#..       2 fur        6 pink
//      ...#2#523325#2#.       3 light fur  7 nose
//      ...#2883223882#.       4 spots      8 eyes
//      ...#6325755236#.
//      .##.#23555532#..
//      #4#..#######....
//      #2#.##2324243#..
//      .#4#2422422422#.
//      ..##2432242233#.
//      ...#3333333333#.
//      ...#2#.#2#.#22#.
//      ...#5#.#5#.#55#.
static const u32 kitten_tiles[14 * 32] = {
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210110, 0x11100141, 0x32110121, 0x22421410, 0x23421100, 0x33331000, 0x10121000, 0x10151000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01221012, 0x01551015,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x22321000, 0x28821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01232233, 0x01288222, 0x01632557,
    0x53210110, 0x11100141, 0x32110121, 0x22421410, 0x23421100, 0x33331000, 0x10121000, 0x10151000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01221012, 0x01551015,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210111, 0x11100141, 0x32110121, 0x22421410, 0x23421210, 0x33331000, 0x12141000, 0x15100000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01211410, 0x01511310,
    0x00000000, 0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000,
    0x00000000, 0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322,
    0x52361000, 0x53210111, 0x11100141, 0x32110121, 0x22421410, 0x23421210, 0x11210000, 0x01510000,
    0x01632557, 0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x00121410, 0x00151000,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210000, 0x11100111, 0x32110121, 0x22421410, 0x23421210, 0x33331000, 0x41121000, 0x31151000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x00112101, 0x00015101,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210000, 0x11100111, 0x32110121, 0x22421410, 0x23421210, 0x33331000, 0x14151000, 0x13100000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01411210, 0x01311510,
    0x00000000, 0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000,
    0x00000000, 0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322,
    0x52361000, 0x53210000, 0x11100111, 0x32110121, 0x22421410, 0x23421210, 0x15110000, 0x01310000,
    0x01632557, 0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x00141510, 0x00131000,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210000, 0x11100000, 0x32110111, 0x22421410, 0x23421210, 0x33331000, 0x21141000, 0x51131000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x00151101, 0x00013101,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210000, 0x11100000, 0x32110111, 0x22421410, 0x23421210, 0x33331000, 0x41015100, 0x31000000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01210141, 0x01510001,
    0x00000000, 0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000,
    0x00000000, 0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322,
    0x52361000, 0x53210000, 0x11100000, 0x32110111, 0x22421410, 0x23421210, 0x01510000, 0x01310000,
    0x01632557, 0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x00012100, 0x00015100,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210000, 0x11100000, 0x32110111, 0x22421410, 0x23421210, 0x33331000, 0x51014100, 0x00000000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01410151, 0x00000000,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210000, 0x11100000, 0x32110111, 0x22421410, 0x23421210, 0x33331000, 0x21014100, 0x51000000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01410151, 0x01310001,
    0x00000000, 0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000,
    0x00000000, 0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322,
    0x52361000, 0x53210000, 0x11100000, 0x32110111, 0x22421410, 0x23421210, 0x01210000, 0x01510000,
    0x01632557, 0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x00015100, 0x00013100,
    0x00110000, 0x01441000, 0x14651000, 0x26641000, 0x22310000, 0x25121000, 0x38821000, 0x52361000,
    0x00110000, 0x01441000, 0x01564111, 0x01464224, 0x00132224, 0x01215233, 0x01288322, 0x01632557,
    0x53210000, 0x11100000, 0x32110111, 0x22421410, 0x23421210, 0x33331000, 0x41015100, 0x00000000,
    0x00123555, 0x00001111, 0x00134242, 0x01224224, 0x01332242, 0x01333333, 0x01510141, 0x00000000,
};

// 16x8: two tiles side by side, an oval in color 9.
static const u32 shadow_tiles[] = {
    0x00000000, 0x00000000, 0x00000000, 0x99990000, 0x99999900, 0x99999900, 0x99990000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00009999, 0x00999999, 0x00999999, 0x00009999, 0x00000000,
};

// 8x8, one tile per frame: a grass tuft and three flowers.
static const u32 decor_tiles[] = {
    0x00000000, 0x00000000, 0x00000000, 0x0000B000, 0x0B0AB0B0, 0x0ABABAB0, 0xAABABABA, 0x0AAAAAA0,
    0x00055000, 0x00555500, 0x055CC550, 0x00555500, 0x0B0550B0, 0x00BBAB00, 0x00AAB000, 0x0AAAAA00,
    0x00000000, 0x000DD000, 0x00DCCD00, 0x00DCCD00, 0x00BDD000, 0x000B0B00, 0x000BAB00, 0x0000A000,
    0x00000000, 0x00000000, 0x00E00E00, 0xECE0ECE0, 0x00EB0E00, 0x000B0B00, 0x000BB000, 0x0000A000,
};

enum { DECOR_GRASS, DECOR_DAISY, DECOR_ROSE, DECOR_BLUEBELL };

// 8x8, wings open (frame 0) and folded (frame 1).
static const u32 butterfly_tiles[] = {
    0x00000000, 0x0DD000DD, 0x0D5D0D5D, 0x0DDD1DDD, 0x00DD1DD0, 0x00DD0DD0, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x000DDD00, 0x000D1D00, 0x000D1D00, 0x00001000, 0x00000000, 0x00000000,
};

// One palette for every sprite. Color 0 is transparent.
static const u16 meadow_palette[16] = {
    0,
    COLOR_RGB(52, 30, 22),    // 1 outline
    COLOR_RGB(234, 166, 62),  // 2 fur
    COLOR_RGB(250, 222, 160), // 3 light fur
    COLOR_RGB(110, 58, 26),   // 4 spots
    COLOR_RGB(255, 250, 236), // 5 white
    COLOR_RGB(244, 158, 150), // 6 pink
    COLOR_RGB(214, 92, 112),  // 7 nose
    COLOR_RGB(28, 22, 30),    // 8 eyes
    COLOR_RGB(44, 118, 85),   // 9 shadow
    COLOR_RGB(30, 120, 81),   // 10 dark grass
    COLOR_RGB(166, 225, 101), // 11 light grass
    COLOR_RGB(255, 212, 64),  // 12 flower center
    COLOR_RGB(246, 120, 160), // 13 pink petals
    COLOR_RGB(130, 160, 252), // 14 blue petals
};

static const SpriteAsset kitten = {.size = SPRITE_16x16, .tiles = kitten_tiles, .frame_count = 14};
static const SpriteAsset shadow = {.size = SPRITE_16x8, .tiles = shadow_tiles};
static const SpriteAsset decor = {.size = SPRITE_8x8, .tiles = decor_tiles, .frame_count = 4};
static const SpriteAsset butterfly = {
    .size = SPRITE_8x8, .tiles = butterfly_tiles, .frame_count = 2};

static const SpriteAsset* const sprite_table[SPRITE_COUNT] = {
    [SPR_KITTEN] = &kitten,
    [SPR_SHADOW] = &shadow,
    [SPR_DECOR] = &decor,
    [SPR_BUTTERFLY] = &butterfly,
};

// Every sprite in the table (no sprite_ids), sharing one palette.
static const SpriteGroup hello_group = {
    .palettes = meadow_palette,
    .sprite_count = SPRITE_COUNT,
    .palette_count = 1,
};

// Where the meadow's grass and flowers grow (top-left corners, in pixels).
static const struct {
    u8 x, y, frame;
} meadow[] = {
    // A patch of flowers at the top left, another at the bottom right.
    {14, 28, DECOR_DAISY},
    {24, 34, DECOR_ROSE},
    {10, 40, DECOR_GRASS},
    {30, 26, DECOR_GRASS},
    {20, 46, DECOR_BLUEBELL},
    {196, 112, DECOR_ROSE},
    {208, 104, DECOR_DAISY},
    {218, 116, DECOR_BLUEBELL},
    {204, 124, DECOR_GRASS},
    {224, 98, DECOR_GRASS},
    {186, 122, DECOR_DAISY},
    // Little banks of clover framing the open walking space.
    {4, 30, DECOR_GRASS},
    {31, 41, DECOR_DAISY},
    {39, 36, DECOR_GRASS},
    {18, 52, DECOR_GRASS},
    {8, 48, DECOR_ROSE},
    {188, 110, DECOR_GRASS},
    {214, 128, DECOR_ROSE},
    {224, 124, DECOR_GRASS},
    {200, 132, DECOR_BLUEBELL},
    {18, 112, DECOR_GRASS},
    {26, 110, DECOR_DAISY},
    {32, 106, DECOR_GRASS},
    {182, 30, DECOR_GRASS},
    {176, 36, DECOR_ROSE},
    {160, 38, DECOR_GRASS},
    // Single plants scattered between (none on the text's rows).
    {62, 54, DECOR_GRASS},
    {96, 30, DECOR_DAISY},
    {128, 44, DECOR_GRASS},
    {166, 30, DECOR_BLUEBELL},
    {212, 40, DECOR_GRASS},
    {184, 62, DECOR_ROSE},
    {40, 84, DECOR_GRASS},
    {16, 104, DECOR_ROSE},
    {74, 110, DECOR_GRASS},
    {150, 92, DECOR_GRASS},
    {226, 70, DECOR_DAISY},
    {48, 128, DECOR_DAISY},
    {12, 152, DECOR_GRASS},
    {100, 130, DECOR_BLUEBELL},
    {140, 124, DECOR_GRASS},
    {228, 152, DECOR_GRASS},
    {164, 152, DECOR_GRASS},
    {84, 152, DECOR_GRASS},
};

// --- Game --------------------------------------------------------------------

#define KITTEN_SIZE 16

enum { BLINK = 1, WALK = 2, RUN = 8, POSES = 6 };

int main(void) {
    serval_init();
    sprite_table_set(sprite_table, SPRITE_COUNT);
    sprite_group_load(&hello_group);
    screen_set_backdrop(COLOR_RGB(76, 168, 105));

    text_set_color(COLOR_RGB(255, 250, 236), COLOR_RGB(15, 63, 62));
    text_set_shadow(true);
    text_print_centered(1, "HELLO!");
    text_print_centered(18, "D-PAD: WALK   A: RUN");

    int x = (screen_width() - KITTEN_SIZE) / 2;
    int y = (screen_height() - KITTEN_SIZE) / 2;
    u16 facing = 0; // 0 faces right, SPRITE_FLIP_H left
    int steps = 0;  // counts up while walking, to pick the walk frame

    for (;;) {
        frame_begin();

        int speed = button_down(BUTTON_A) ? 3 : 1;
        int old_x = x, old_y = y;
        if (button_down(BUTTON_LEFT)) {
            x -= speed;
            facing = SPRITE_FLIP_H;
        }
        if (button_down(BUTTON_RIGHT)) {
            x += speed;
            facing = 0;
        }
        if (button_down(BUTTON_UP))
            y -= speed;
        if (button_down(BUTTON_DOWN))
            y += speed;

        // Keep the whole kitten on screen.
        x = int_clamp(x, 0, screen_width() - KITTEN_SIZE);
        y = int_clamp(y, 0, screen_height() - KITTEN_SIZE);

        // Six poses per cycle. At a run the kitten covers twice as much ground per stride.
        // Standing still: blink for 8 frames every 3 seconds.
        int frame;
        if (x != old_x || y != old_y) {
            frame = (speed > 1 ? RUN : WALK) + steps / 4;
            steps = (steps + (speed > 1 ? 3 : 2)) % (POSES * 4);
        } else {
            steps = 0;
            frame = frame_count() % 180 < 8 ? BLINK : 0;
        }

        // A butterfly loops over the meadow in a lazy figure of eight, its
        // wings beating every 6 frames. An angle of 65,536 is a full turn, so
        // the loop takes 512 frames; fx_sin returns fixed point (FX(1) = 1.0).
        u16 t = (u16)(frame_count() * 128);
        int bx = 116 + fx_to_int(80 * fx_sin(t));
        int by = 76 + fx_to_int(30 * fx_sin((u16)(t * 2)));
        sprite_draw(SPR_BUTTERFLY, (frame_count() / 6) % 2, bx, by, 0);

        // Sprites drawn first are in front: the butterfly, the kitten, its
        // shadow, then the meadow.
        sprite_draw(SPR_KITTEN, frame, x, y, facing);
        sprite_draw(SPR_SHADOW, 0, x, y + 11, 0);
        for (int i = 0; i < (int)(sizeof meadow / sizeof meadow[0]); i++)
            sprite_draw(SPR_DECOR, meadow[i].frame, meadow[i].x, meadow[i].y, 0);

        frame_end();
    }
}
