// Shared declarations of Night Prowl's files: game.c (the screens, the night's
// flow, the HUD, the level-up menu), player.c (the serval), foes.c (the horde
// and the grid that says who stands where), weapons.c (the five weapons),
// drops.c (glimmers, pickups and puffs), art.c (graphics, drawn at boot),
// sound.c, and prowl_rules.c (every number: portable C, tested on the host).

#ifndef SURVIVORS_GAME_H
#define SURVIVORS_GAME_H

#include "serval/serval.h"

#include "prowl_rules.h"

// --- Entities ----------------------------------------------------------------

// Game components (C_GAME bits): what an entity is.
#define C_PLAYER C_GAME(0)
#define C_FOE C_GAME(1)
#define C_GLIMMER C_GAME(2) // experience left by a foe
#define C_THORN C_GAME(3)
#define C_FX C_GAME(4) // a puff where a foe was
#define C_PICKUP C_GAME(5)

// The budget. The engine has 128 entities and the hardware 128 sprites, and a
// horde wants all of them, so every kind has a cap and the caps add up:
//   the serval 1 + foes 60 + glimmers 24 + thorns 8 + puffs 10 + pickups 3
//   = 106 entities, a sprite each
// and the sprites drawn by hand, which are no entities (weapons.c, player.c):
//   fireflies 5 + claws 2 + moonbeams 6 + the pounce's ring 1 + the health
//   bar 1 = 15, and the level-up menu's 3 icons
// 124 of 128 at the very most. Past a cap nothing fails: a foe waits for
// room, a glimmer's worth goes into one already lying there, a thorn is not
// thrown, a puff is skipped.
#define MAX_FOES PROWL_MAX_FOES
#define MAX_GLIMMERS 24
#define MAX_THORNS 8
#define MAX_FX 10
#define MAX_PICKUPS 3

// Draw order (sys_render_by_depth: higher in front). Sprites drawn by hand
// come before the entities, so they are in front of them all.
enum { DEPTH_GLIMMER, DEPTH_PICKUP, DEPTH_FOE, DEPTH_GIANT, DEPTH_PLAYER, DEPTH_THORN, DEPTH_FX };

// Per-entity game data beside the engine's pools (foes.c).
extern u8 foe_kind[MAX_ENT];  // C_FOE: PROWL_MOUSE...; C_PICKUP: PICKUP_*; C_GLIMMER: 1 flying
extern s16 foe_hp[MAX_ENT];   // C_FOE; C_THORN: foes it can still go through
extern u8 foe_flash[MAX_ENT]; // C_FOE: frames left in the white "hit" palette
extern u8 foe_burn[MAX_ENT];  // C_FOE: frames until a firefly may burn it again
extern u16 timer[MAX_ENT];    // C_GLIMMER: its worth; C_THORN, C_FX, C_PICKUP: frames left

// Creates an entity with a sprite and a w x h body centered on (cx, cy), in
// world pixels. Returns its slot, or MAX_ENT if none is free.
u32 spawn(u32 components, u16 sprite, int w, int h, FIXED cx, FIXED cy, s16 depth);
static inline FIXED center_x(u32 i) {
    return pos_x[i] + FX(body_w[i]) / 2;
}
static inline FIXED center_y(u32 i) {
    return pos_y[i] + FX(body_h[i]) / 2;
}

// The slots of each kind, gathered once per frame (ecs_gather, game.c):
// entities created during the frame join next frame, and a slot may have been
// destroyed since (test ent_has() before use).
extern u8 foe_slots[MAX_ENT], glimmer_slots[MAX_ENT], thorn_slots[MAX_ENT];
extern u8 fx_slots[MAX_ENT], pickup_slots[MAX_ENT];
// How many of each are alive: the lists' counts at the start of the frame,
// raised by each spawn, so a frame's spawns respect the caps.
extern int foe_count, glimmer_count, thorn_count, fx_count, pickup_count;

// --- The night (game.c) --------------------------------------------------------

extern int night_frames;  // frames into the night
extern int night_seconds; // whole seconds into it
extern int kills;
extern int level, xp;
extern u8 upgrades[PROWL_UPGRADES]; // each upgrade's level, 0: not owned

extern bool demo; // the game plays itself (the title's attract mode)

void gain_xp(int amount);      // a level-up opens its menu at the end of the frame
void shake_screen(int frames); // the camera trembles
void game_init(void);
void game_frame(void);

// --- The serval (player.c) -----------------------------------------------------

extern u32 player;       // its slot
extern int hp;           // 0: the night has won
extern bool facing_left; // the side it last moved toward
void player_spawn(FIXED x, FIXED y);
void player_update(void);     // input (or, in the demo, its own mind): sets its velocity
void player_hurt(int damage); // a bite (ignored for a moment after one)
void player_heal(int amount);
void player_draw(void); // the health bar under it
static inline FIXED player_x(void) {
    return center_x(player);
}
static inline FIXED player_y(void) {
    return center_y(player);
}

// --- Foes (foes.c) -------------------------------------------------------------

void foes_reset(void);
void foes_update(void);            // the wave's spawns, steering, bites
void foes_event(ProwlEvent event); // a flock, a ring, a giant
void foes_flee(void);              // dawn: every foe is gone in a puff
// A foe whose center is within `radius` pixels (a square) of the point, other
// than `skip`, found through the grid: MAX_ENT if there is none.
u32 foe_near(FIXED x, FIXED y, int radius, u32 skip);
u32 foe_nearest(FIXED x, FIXED y); // the closest foe of all, or MAX_ENT
u32 foe_random(void);              // any foe on or near the screen, or MAX_ENT
// Hurts a foe and throws it `knock` pixels away from (from_x, from_y).
void foe_damage(u32 i, int damage, FIXED from_x, FIXED from_y, int knock);
// Hurts every foe whose center is in the box (half sizes hw x hh around the
// point), or within `radius` of the point. Returns how many.
int foes_hit_box(FIXED x, FIXED y, int hw, int hh, int damage, int knock);
int foes_hit_circle(FIXED x, FIXED y, int radius, int damage, int knock);

// --- Weapons (weapons.c) ---------------------------------------------------------

void weapons_reset(void);
void weapons_update(void);
void weapons_draw(void); // the sprites drawn by hand: before sys_render_by_depth

// --- Glimmers, pickups, puffs (drops.c) --------------------------------------------

enum { PICKUP_FISH, PICKUP_CATNIP };
void drops_reset(void);
void drops_update(void);
void drop_glimmer(FIXED x, FIXED y, int worth);
void drop_pickup(FIXED x, FIXED y, int kind);
void puff(FIXED x, FIXED y);

// --- Art (art.c) -----------------------------------------------------------------

#define GALLOP_FRAMES 8

enum {
    SPR_SERVAL,    // 32x32: standing, eight gallop poses
    SPR_MOUSE,     // the foes: 16x16, two frames each (animated)
    SPR_BEETLE,    //
    SPR_BAT,       //
    SPR_SNAKE,     //
    SPR_SCORPION,  //
    SPR_GIANT_RAT, // the giants: a foe's tiles in the giants' palette, drawn twice the size
    SPR_GIANT_SCORPION,
    SPR_GLIMMER, // 8x8: three sizes, two frames each (it twinkles)
    SPR_THORN,   // 8x8, pointing right
    SPR_FIREFLY, // 16x16 glow, two frames
    SPR_CLAWS,   // 32x32: three frames of a swipe to the right
    SPR_BEAM,    // 16x32 of moonlight: the foot, a middle, the tapering top
    SPR_RING,    // 64x64: the pounce's shock ring
    SPR_PUFF,    // 16x16, three frames, played once (animated)
    SPR_FISH,
    SPR_CATNIP,
    SPR_HEALTH, // 16x8: frames 0 (empty) to 8 (full)
    SPR_ICON_PAWS,
    SPR_ICON_EARS,
    SPR_ICON_FUR,
    SPRITE_COUNT
};
enum { BEAM_FOOT, BEAM_MIDDLE, BEAM_TOP };
#define PUFF_FRAMES 12 // how long a puff's animation lasts

// The sprite group's palettes; PAL_FLASH and PAL_GIANT recolor a foe when it
// is drawn with SPRITE_PALETTE.
enum {
    PAL_SERVAL,
    PAL_FOES,   // the mouse, the beetle, the bat
    PAL_FOES2,  // the snake, the scorpion
    PAL_GIANT,  // PAL_FOES reddened: the giant rat
    PAL_GIANT2, // PAL_FOES2 reddened: the giant scorpion
    PAL_GLOW,
    PAL_ITEMS,
    PAL_FLASH,
    PALETTE_COUNT
};

extern const SpriteAsset* const sprite_table[SPRITE_COUNT];
extern const SpriteGroup sprite_group;
extern const Tileset tileset;
extern const MapLayer ground_layer; // background 3: the grass, repeating for ever
extern const MapLayer hud_layer;    // background 1: the experience bar
extern const MapLayer menu_layer;   // background 1: the bar and a panel
extern const MapLayer logo_layer;   // background 1: the title
void art_build(void);               // draws everything (once, at boot)
void art_xp_bar(int filled);        // the bar shows `filled` of XP_BAR_W pixels
void art_dawn(int amount);          // the grass's colors: 0 night to 256 daybreak
#define XP_BAR_W 236

// --- Sound (sound.c) -------------------------------------------------------------

enum {
    SND_SWIPE,
    SND_THORN,
    SND_BEAM,
    SND_POUNCE,
    SND_HIT,
    SND_KILL,
    SND_GLIMMER,
    SND_LEVEL,
    SND_HURT,
    SND_FISH,
    SND_CATNIP,
    SND_GIANT,
    SND_FLOCK,
    SND_MOVE,
    SND_PICK,
    SND_PAUSE,
    SND_START,
    SND_LOSE,
    SND_DAWN,
    SOUND_COUNT
};
extern const PsgSound* const sound_table[SOUND_COUNT];
extern const PsgSong night_song; // "Long Grass", looping

#endif // SURVIVORS_GAME_H
