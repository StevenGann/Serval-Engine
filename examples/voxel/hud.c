// Flight instruments. Opaque navy tiles keep the numbers legible over snow and water.
// (There is no text layer while the pixel surface is on: surface.h.)

#include "voxel.h"

static const u32 digit_tiles[10 * 8] = {
    0x22211122, 0x22122212, 0x22112212, 0x22121212,
    0x22122112, 0x22122212, 0x22211122, 0x22222222, // 0
    0x22221222, 0x22221122, 0x22221222, 0x22221222,
    0x22221222, 0x22221222, 0x22211122, 0x22222222, // 1
    0x22211122, 0x22122212, 0x22122222, 0x22211222,
    0x22222122, 0x22222212, 0x22111112, 0x22222222, // 2
    0x22211122, 0x22122212, 0x22122222, 0x22211222,
    0x22122222, 0x22122212, 0x22211122, 0x22222222, // 3
    0x22212222, 0x22211222, 0x22212122, 0x22212212,
    0x22111112, 0x22212222, 0x22212222, 0x22222222, // 4
    0x22111112, 0x22222212, 0x22211112, 0x22122222,
    0x22122222, 0x22122212, 0x22211122, 0x22222222, // 5
    0x22211222, 0x22222122, 0x22222212, 0x22211112,
    0x22122212, 0x22122212, 0x22211122, 0x22222222, // 6
    0x22111112, 0x22122222, 0x22212222, 0x22221222,
    0x22222122, 0x22222122, 0x22222122, 0x22222222, // 7
    0x22211122, 0x22122212, 0x22122212, 0x22211122,
    0x22122212, 0x22122212, 0x22211122, 0x22222222, // 8
    0x22211122, 0x22122212, 0x22122212, 0x22111122,
    0x22122222, 0x22212222, 0x22221122, 0x22222222, // 9
};

// Each label is two adjacent 8x8 tiles. Cyan marks telemetry, gold marks control mode.
enum { CPU, FPS, ALT, SPD, AUTO, MAN, LABEL_COUNT };
static const u32 label_tiles[LABEL_COUNT * 16] = {
    0x22222222, 0x33233222, 0x23222322, 0x33222322, 0x23222322, 0x23233222,
    0x22222222, 0x22222222, 0x22222222, 0x22232322, 0x22232323, 0x22232322,
    0x22232322, 0x22233322, 0x22222222, 0x22222222, // CPU
    0x22222222, 0x33233322, 0x23222322, 0x33223322, 0x23222322, 0x23222322,
    0x22222222, 0x22222222, 0x22222222, 0x22233222, 0x22222323, 0x22223222,
    0x22232222, 0x22223322, 0x22222222, 0x22222222, // FPS
    0x22222222, 0x23223222, 0x23232322, 0x23233322, 0x23232322, 0x33232322,
    0x22222222, 0x22222222, 0x22222222, 0x22233322, 0x22223222, 0x22223222,
    0x22223222, 0x22223223, 0x22222222, 0x22222222, // ALT
    0x22222222, 0x33233222, 0x23222322, 0x33223222, 0x23232222, 0x23223322,
    0x22222222, 0x22222222, 0x22222222, 0x22223322, 0x22232323, 0x22232322,
    0x22232322, 0x22223322, 0x22222222, 0x22222222, // SPD
    0x22222222, 0x24242242, 0x24242424, 0x24242444, 0x24242424, 0x24442424,
    0x22222222, 0x22222222, 0x22222222, 0x22422444, 0x24242242, 0x24242242,
    0x24242242, 0x22422242, 0x22222222, 0x22222222, // AUTO
    0x22222222, 0x42242422, 0x24244422, 0x44244422, 0x24242422, 0x24242422,
    0x22222222, 0x22222222, 0x22222222, 0x22242422, 0x22244424, 0x22244424,
    0x22244424, 0x22242424, 0x22222222, 0x22222222, // MAN
};

static const u16 palette[16] = {0, COLOR_RGB(255, 255, 255), COLOR_RGB(12, 26, 48),
                                COLOR_RGB(104, 232, 244), COLOR_RGB(255, 208, 88)};

enum { DIGITS, LABELS, SPRITE_COUNT };
static const SpriteAsset digits = {.size = SPRITE_8x8, .tiles = digit_tiles, .frame_count = 10};
static const SpriteAsset labels = {
    .size = SPRITE_16x8, .tiles = label_tiles, .frame_count = LABEL_COUNT};
static const SpriteAsset* const sprite_table[SPRITE_COUNT] = {&digits, &labels};
static const SpriteGroup group = {
    .palettes = palette, .sprite_count = SPRITE_COUNT, .palette_count = 1};

void hud_load(void) {
    sprite_table_set(sprite_table, SPRITE_COUNT);
    sprite_group_load(&group);
}

static void instrument(int x, int y, u8 label, u32 value) {
    sprite_draw(LABELS, label, x, y, SPRITE_ABOVE_HUD);
    for (int i = 2; i >= 0; i--) {
        sprite_draw(DIGITS, (u8)(value % 10), x + 16 + i * 7, y, SPRITE_ABOVE_HUD);
        value /= 10;
    }
}

void hud_draw(u32 fps, u32 altitude, u32 speed, bool autopilot) {
    instrument(4, 4, CPU, frame_cpu_permille() / 10);
    instrument(198, 4, FPS, fps);
    instrument(4, 148, ALT, altitude);
    instrument(198, 148, SPD, speed);
    sprite_draw(LABELS, autopilot ? AUTO : MAN, 112, 148, SPRITE_ABOVE_HUD);
}
