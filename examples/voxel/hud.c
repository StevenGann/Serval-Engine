// The numbers on screen: ten digits in one sprite, white with a dark edge.
// (There is no text layer while the pixel surface is on: surface.h.)

#include "voxel.h"

static const u32 digit_tiles[10 * 8] = {
    0x00011100, 0x00122010, 0x02110210, 0x02101210,
    0x02120110, 0x02102210, 0x02011100, 0x00222000, // 0
    0x00001000, 0x00021100, 0x00021000, 0x00021000,
    0x00021000, 0x00021000, 0x00011100, 0x00222000, // 1
    0x00011100, 0x00122010, 0x02100200, 0x02011000,
    0x00220100, 0x00002010, 0x00111110, 0x02222200, // 2
    0x00011100, 0x00122010, 0x02100200, 0x02011000,
    0x00120000, 0x02100010, 0x02011100, 0x00222000, // 3
    0x00010000, 0x00211000, 0x00210100, 0x00212010,
    0x00111110, 0x02212200, 0x00210000, 0x00200000, // 4
    0x00111110, 0x02222210, 0x00011110, 0x00122200,
    0x02100000, 0x02100010, 0x02011100, 0x00222000, // 5
    0x00011000, 0x00220100, 0x00002010, 0x00011110,
    0x00122210, 0x02100210, 0x02011100, 0x00222000, // 6
    0x00111110, 0x02122200, 0x02010000, 0x00201000,
    0x00020100, 0x00002100, 0x00002100, 0x00002000, // 7
    0x00011100, 0x00122010, 0x02100210, 0x02011100,
    0x00122010, 0x02100210, 0x02011100, 0x00222000, // 8
    0x00011100, 0x00122010, 0x02100210, 0x02111100,
    0x02122000, 0x02010000, 0x00201100, 0x00022000, // 9
};

static const u16 palette[16] = {0, COLOR_RGB(255, 255, 255), COLOR_RGB(16, 24, 48)};

static const SpriteAsset digits = {.size = SPRITE_8x8, .tiles = digit_tiles, .frame_count = 10};
static const SpriteAsset* const sprite_table[1] = {&digits};
static const SpriteGroup group = {.palettes = palette, .sprite_count = 1, .palette_count = 1};

void hud_load(void) {
    sprite_table_set(sprite_table, 1);
    sprite_group_load(&group);
}

void hud_number(int x, int y, u32 value) {
    do {
        x -= 6;
        sprite_draw(0, (u8)(value % 10), x, y, SPRITE_ABOVE_HUD);
        value /= 10;
    } while (value);
}
