// Shared declarations of the fireflies example: what main.c (the C glue),
// fireflies.lua (the game's logic in the Lua subset, through
// serval_add_script's HEADERS), art.c and sound.c all name. In a project made
// with Studio Advance this is the generated header that ties the C glue to
// the script blob: the asset numbers both sides use, plus the object, string
// and global numbers the tools write into fireflies_script.h from the script.

#ifndef FIREFLIES_GAME_H
#define FIREFLIES_GAME_H

#include "serval/serval.h"

// --- The script blob (fireflies.lua) -------------------------------------------

// Generated at build time by tools/svlua.py and tools/svm.py: OBJ_* (ROOM,
// SPAWNER, PLAYER, FIREFLY, SPARKLE, RESTING), STR_*, G_* (SCORE, TIME, LIVE,
// PLAYING, RESTART, SPAWN_MIN, SPAWN_MAX, PLAYER), their counts, and the blob
// itself: fireflies_script and fireflies_script_size. Room and Spawner run as
// threads with no entity (main.c starts their room_start handlers); the
// others are entities the script spawns. C reads G_RESTART only.
#include "fireflies_script.h"

// Game components in the objects' masks, so main.c can name the two sets
// whose bodies collide (vm_collide).
#define C_PLAYER C_GAME(0)
#define C_FIREFLY C_GAME(1)

// --- Layout --------------------------------------------------------------------

#define FIELD_TOP 24 // bodies stay below the treeline (physics_set_bounds)
#define ROUND_SECONDS 60
#define MAX_FIREFLIES 8

// --- Graphics (art.c) ----------------------------------------------------------

enum {
    SPR_SERVAL_IDLE,  // 32x32, standing, blinking now and then
    SPR_SERVAL_WALK,  // 32x32, an eight-frame walk
    SPR_SERVAL_SIT,   // 32x32, sitting (time is up), blinking
    SPR_FIREFLY,      // 8x8 and a halo, blinking (FIREFLY_FRAMES frames, looping)
    SPR_FIREFLY_FADE, // 8x8 and a halo, its glow dissolving (plays once)
    SPR_SPARKLE,      // 32x32, a burst of light and a ring (plays once)
    SPR_GLOW_CORE,    // 8x8: the pieces of the two firefly metasprites,
    SPR_GLOW_HALO,    // 16x16: its light, blended (art.c, main.c's screen_set_blend)
    SPRITE_COUNT
};
#define FIREFLY_FRAMES 6

// The serval's body (its catching box) inside its 32x32 frames, and where
// the sprite's origin puts the frame around it.
#define SERVAL_BODY_W 24
#define SERVAL_BODY_H 20

extern const SpriteAsset* const sprite_table[SPRITE_COUNT];
extern const SpriteGroup sprite_group;
extern const Tileset meadow_tileset;
extern const MapLayer meadow_layer; // background 3: sky, treeline, meadow
extern const MapLayer grass_layer;  // background 1: tall grass in front
extern Color dusk_lines[SCREEN_H];  // the backdrop, line by line (raster_backdrop)

// Firefly flight paths, reached by index from the scripts (vm_bind).
enum { PATH_DRIFT, PATH_LOOP, PATH_ZIGZAG, PATH_COUNT };
extern const Path* const paths[PATH_COUNT];

void art_build(void); // draws the art into EWRAM at boot

// --- Sound (sound.c) -------------------------------------------------------------

enum { SND_START, SND_CHIME, SND_JINGLE, SND_TICK, SND_TIME_UP, SOUND_COUNT };
extern const PsgSound* const sound_table[SOUND_COUNT];

enum { SONG_DUSK, SONG_COUNT };
extern const PsgSong* const songs[SONG_COUNT];

#endif // FIREFLIES_GAME_H
