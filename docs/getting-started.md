# Getting started

Write a GBA game in C with Serval Engine. This covers building the examples, the shape of a game, and the engine's main pieces. Function details are in [api-reference.md](api-reference.md).

**Status:** describes what is implemented today. This page covers sprites, entities, bouncing physics, PSG sound effects and HUD text; the examples and the [Next](#next) links cover the rest that is implemented (sprite animation, tilemaps and the camera, map collision, PSG music, tracker music and sampled sound effects, fades, paths, save data, web builds). No name is planned in this version (planned names compile with a warning and do nothing yet: [api-freeze.md](api-freeze.md#planned-in-1x-declared-now) lists those there have been, all implemented now; [the README](../README.md#features) lists what is implemented). The scripting VM is implemented, with game logic written in a [Lua subset](lua.md) ([Scripting](#2-create-your-game) below; `fireflies` is a whole game in it); this page's examples are in C.

## 1. Build the examples

Install CMake ≥ 3.25, Ninja, Python 3.11 or later and an `arm-none-eabi` GCC (the [ARM GNU Toolchain](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads) 15.3 is what CI uses; devkitARM should also work). On Debian or Ubuntu, `tools/setup-dev.sh` installs everything: CMake, Ninja and Python from the distribution's packages (it stops if CMake is older than 3.25), the ARM toolchain, mgba-rom-test, Emscripten and BlocksDS's `mmutil` (which builds sound banks) at the versions CI uses. Details: [development.md](development.md#requirements).

```sh
tools/setup-dev.sh --add-to-shell && . ~/opt/serval-env.sh   # Linux; or install by hand and
                                                             # export ARM_GNU_TOOLCHAIN=/path/to/arm-gnu-toolchain
cmake --preset gba-debug
cmake --build --preset gba-debug
# -> build/gba-debug/examples/hello.gba, bunnymark.gba, pong.gba, asteroids.gba,
#    breakout.gba, platformer.gba, shmup.gba, blackjack.gba, fireflies.gba,
#    effects.gba, jukebox.gba, raycaster.gba, servle.gba, racer.gba,
#    rhythm.gba, boardgames.gba, den.gba, life.gba, voxel.gba,
#    survivors.gba
#    (and bunnymark_bench.gba, the benchmark)
```

Open a `.gba` file in [mGBA](https://mgba.io/) (or any GBA emulator, or a flash cart). Each example's `main.c` begins with what it demonstrates and what you should see and hear. Read them in this order:

| Example | Read it for |
| --- | --- |
| [`hello`](../examples/hello/main.c) | The smallest game: a hand-made sprite moved with the D-pad |
| [`bunnymark`](../examples/bunnymark/main.c) | Entities, engine systems, gravity, a game-defined component and system, HUD text |
| [`pong`](../examples/pong/main.c) | A complete game: title screen, states, collisions, wall contacts (`body_contact`), sound, splash screen |
| [`asteroids`](../examples/asteroids/main.c) | Rotation, wrap-around, trigonometry, many short-lived entities, a saved high-score table with initials entry (`save.h`, `button_repeat`, text styles) |
| [`breakout`](../examples/breakout/main.c) | A game split into files: bricks as entities and which side the ball hit (`body_hit_side`), game components and `ecs_count`, directions as angles, power-ups, map layers as a static background, music, save data |
| [`platformer`](../examples/platformer/main.c) | A bigger game split into files: tilesets, metatiles and map layers, a scrolling camera, map bodies and collision, changing the map at runtime, a platformer controller |
| [`shmup`](../examples/shmup/main.c) | A vertical shooter: a stage scrolled by the camera with a wrapping parallax layer, a HUD panel layer, an entity budget with caps, movement patterns from a wave table, aimed bullets, a multi-phase boss, cheap per-frame loops over the entities of each kind |
| [`blackjack`](../examples/blackjack/main.c) | A card game: cards composed of several sprites and rotated as one, a flip made of animation frames, tweens with easing and springs, banners and number pops, art built at boot, a scrolling background without a playfield, a round as a sequence of steps, save data |
| [`fireflies`](../examples/fireflies/main.c) | Scripting: a small game whose logic is all a script in the Lua subset ([lua.md](lua.md)), compiled at build time to bytecode for the VM ([vm.md](vm.md)): objects with event handlers (`create`, `step`, `collision`, `destroy`, `anim_end`, `room_start`), waits, fields; and the little C a game made in Studio Advance keeps: the frame loop, the collision pair the VM tests (`vm_collide`), a restart |
| [`effects`](../examples/effects/main.c) | Screen effects, a scene each: alpha blending (`screen_set_blend`, `SPRITE_BLEND`: a see-through foreground, glows, shadows) and how a brightness fade pauses it; runtime sprite tiles (`sprite_set_tiles`: card faces composed when dealt); a game made of scenes in their own files, art drawn at boot |
| [`racer`](../examples/racer/main.c) | Raster effects carrying a whole game: a pseudo-3D road from one still picture, each screen line shifted by its own amount (`raster_scroll()` on a 256-pixel layer that wraps), stripes by palette writes (`tileset_set_colors()`), roadside objects in four sizes shrunk with `sprite_draw_ex()` and sharing their matrices, a time of day mixed at boot (`color_mix`); portable rules tested on the host, an engine drone of held PSG sounds, records in save data |
| [`raycaster`](../examples/raycaster/main.c) | The pixel surface ([surface.md](surface.md)): a first-person maze game that draws its own picture, a ray and a textured column at a time; fixed-point math without division, hot loops in IWRAM, a picture drawn over two frames, sprites as a HUD over it, menus composed into sprites over the running view |
| [`servle`](../examples/servle/main.c) | A whole game in a script, effects included: two threads (one plays the rounds as plain code with waits, flips included, one runs every other effect a frame at a time), RAM arrays and ROM arrays (a dictionary packed 2 bytes a word, and its lookup), styled and formatted text, saves and seeding from a script (`vm_use_saves`, `save_read`, `save_write`, `random_seed`), sprites shown in four palettes and squashed, scaled, tilted and lifted through their properties |
| [`rhythm`](../examples/rhythm/main.c) | Keeping time with tracker music ([audio.md](audio.md#position)): every frame starts from `music_position()`, and the charts are in the module's own ticks, so nothing drifts; the input's and the picture's latencies added as times and turned into ticks (`MUSIC_RATE`, `tick_samples`), a player's calibration on top; judging, scoring and the calibration's arithmetic as portable rules tested on the host, PSG blips over Maxmod's music, palette pulses on the beat, art drawn at boot, records in save data |
| [`boardgames`](../examples/boardgames/main.c) | A game whose work is a search: one alpha-beta search for chess and checkers, driven through a table of functions per game, with its tree on a stack of its own so that it thinks a little each frame (`search_pace()` sizes the work from the last frame's `frame_cpu_cycles()`) while the board stays alive; portable game rules tested on the host, hot code in IWRAM, a board built from metatiles and sprites at boot, a saved game kept as one byte a move (`save.h`), PSG sound |
| [`den`](../examples/den/main.c) | A game that lives by the cartridge's clock ([rtc.md](rtc.md)): the time away read at boot and lived minute by minute by a host-tested core, a clock gone back or reset handled, a pet that grows, sleeps by the hour and can die, three mini-games, art drawn ahead of time by a host program |
| [`life`](../examples/life/main.c) | The pixel surface as a game's state ([surface.md](surface.md)): Conway's Game of Life, a byte of the page per cell, stepped in words from IWRAM and split over two frames when it would not fit in one, the transform for an eased zoom, text in sprites of its own font, painting and stamps, a save of the world a bit per cell |
| [`voxel`](../examples/voxel/main.c) | The pixel surface for a landscape ([surface.md](surface.md)): a height map and a color map drawn column by column from IWRAM, pictures that take two to four frames with the flight stepped by the time they took, fog as a color table, the sky as a backdrop gradient (`raster_backdrop`), terrain made in Blender and turned into ROM data at build time |
| [`survivors`](../examples/survivors/main.c) | A crowd on the fixed pools: a budget of entities per kind and what happens past each cap, `ecs_gather` lists walked instead of the whole pool, a grid of cells for "what is near", steering spread over eight frames, sprites drawn by hand beside the ECS's, an endless repeating layer under a free camera, layers taking turns on one background (HUD, menu panel, logo), a game's numbers kept in one portable file with host tests |

Use the `gba-debug` preset while developing: debug builds report API misuse in mGBA's log (*Tools > View Logs*) as `serval: ...` warnings ([core-api.md](core-api.md#debug-builds-report-misuse)).

## 2. Create your game

A game is its own CMake project that adds the engine with `add_subdirectory()`. Get the engine as a release archive, `serval-engine-X.Y.Z.zip` from [GitHub Releases](https://github.com/StevenGann/Serval-Engine/releases) (check it against the `.sha256` next to it; until the first release, `tools/package-release.sh <dir>` builds one from a checkout, or use the checkout itself). Extract it into the game's directory, renaming the extracted `serval-engine-X.Y.Z/` to `serval-engine/`, and copy `examples/hello/main.c` from the engine's repository as a start (the archive has no examples):

```
my_game/
  CMakeLists.txt
  main.c
  serval-engine/      # the extracted serval-engine-X.Y.Z/
```

```cmake
cmake_minimum_required(VERSION 3.25)
project(my_game LANGUAGES C)

add_subdirectory(serval-engine)
serval_add_rom(my_game SOURCES main.c TITLE "MY GAME" GAME_CODE "MYGM")
```

Configure with the engine's toolchain file, and a Debug build while developing:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/serval-engine/cmake/arm-gba-toolchain.cmake"
cmake --build build
# -> build/my_game.gba
```

`TITLE` (1 to 12 printable ASCII characters: letters, digits, spaces and punctuation) and `GAME_CODE` (exactly 4) go into the ROM header, and name the game's saves in a browser; anything else stops the configuration with an error that says what is wrong ([development.md](development.md#building-a-game)). If the game saves (`save.h`) and will ship on a cartridge with Flash or EEPROM rather than SRAM, add `SAVE FLASH64K`, `FLASH128K`, `EEPROM8K` or `EEPROM512` to match it (the default, `SRAM`, suits emulators and flash carts; [save types](runtime-systems.md#save-types)). A game can have any number of source files; unused functions are dropped at link time. The engine's tests and examples are not built when it is added this way. [`tests/consumer/`](../tests/consumer/CMakeLists.txt) in the engine repository is a complete, CI-tested example of such a project.

**Scripting.** C stays first-class: a game can be all C, and any part of a scripted game can drop to C. Game logic can also be written in the [Lua subset](lua.md), a statically checked subset of Lua 5.4 compiled ahead of time to the bytecode VM ([vm.md](vm.md)): `serval_add_script(my_game game.lua HEADERS game.h serval/ecs.h serval/core.h)` after `serval_add_rom()` runs the engine's compiler and assembler (`tools/svlua.py` and `tools/svm.py`, in the release archive) at build time and gives the game `game_script.h` and a blob to `vm_load` ([development.md](development.md#building-a-game)). A game whose scripts do a lot each frame can add `VM_IWRAM` to its `serval_add_rom()`: the VM's common ops then run from IWRAM, about a third less script time for about 2.3 KB of IWRAM ([vm.md](vm.md#where-the-interpreter-runs)). Objects are tables of event handlers (`function Player:step() ... end`), behaviours can `wait(n)` frames, and names in ALL_CAPS come from the C headers given (only those: not the headers they include, so list `serval/core.h` for `BUTTON_*`). Collisions reach scripts without C code: `vm_collide(C_PLAYER, C_COIN)` once at boot, and `vm_events()`, called every frame, tests those bodies and runs their `collision` handlers ([vm.md](vm.md#collisions)). [`fireflies`](../examples/fireflies/fireflies.lua) is the example: its whole game is one script, and its `main.c` the C a scripted game keeps. `serval_add_script()` also takes a hand-written listing for the assembler (`.svm`), the blob format's reference; Studio Advance's event editor compiles its event blocks through the same Lua subset.

To experiment inside the engine's own tree instead, put the game in `examples/my_game/` and add `serval_add_rom(my_game SOURCES my_game/main.c ...)` to `examples/CMakeLists.txt` (sources are relative to `examples/`; target name = directory name). An example that stays also needs `serval_add_rom_checks()` and an entry in `examples/gallery.toml`, or the documentation site's build fails ([development.md](development.md#documentation-site)).

### Playing it in a browser

The same project builds into one self-contained web page with Emscripten ([development.md](development.md#web-builds)). Use the web toolchain file in a separate build directory:

```sh
export EMSDK=/path/to/emsdk   # set by setup-dev.sh's serval-env.sh; or source emsdk_env.sh
cmake -S . -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/serval-engine/cmake/web-toolchain.cmake"
cmake --build build-web
# -> build-web/my_game.html
```

The page needs nothing else: open it from disk, or publish it on GitHub Pages or any static host. It runs the GBA game on virtual GBA hardware, so it behaves as on the GBA, with the GBA's limits. Test performance on the GBA (or in mGBA), not in the browser, which is far faster. [platforms.md](platforms.md#web) describes what the web build fakes.

## 3. The shape of a game

```c
#include "serval/serval.h"   // the whole API; no other headers needed

int main(void) {
    serval_init();           // once, first
    // load sprites and sounds, set up the world

    for (;;) {
        frame_begin();       // read buttons, start a new sprite list
        // update the game and draw
        frame_end();         // wait for the screen refresh, show this frame
    }
}
```

Everything runs at the screen's refresh rate, about 60 frames per second (59.73), one loop iteration per frame. Sprites are immediate-mode: draw every sprite you want to see on every frame, and anything not drawn disappears. There is no `malloc`: entities, sprites and sounds come from fixed pools and constant tables.

Numbers with fractions use 24.8 fixed point (`FIXED`): `FX(3)` is 3.0, `FX_ONE / 4` is 0.25, `fx_to_int()` converts back, `fx_mul()`/`fx_div()` multiply and divide. The GBA has no floating-point hardware; avoid `float`.

## 4. Sprites

Sprite data is constant C in ROM. Studio Advance generates it from images; by hand it looks like this (`hello` does the same for a square):

```c
enum { SPR_BALL, SPRITE_COUNT };

// One 8x8 tile, 4 bits per pixel, a row per word, low nibble = leftmost pixel.
static const u32 ball_tiles[8] = {
    0x00111100, 0x01111110, 0x11111111, 0x11111111,
    0x11111111, 0x11111111, 0x01111110, 0x00111100,
};
static const u16 ball_palette[16] = {0, COLOR_RGB(255, 255, 255)}; // color 0 is transparent

static const SpriteAsset ball = {.size = SPRITE_8x8, .tiles = ball_tiles};
static const SpriteAsset* const sprite_table[SPRITE_COUNT] = {[SPR_BALL] = &ball};
static const SpriteGroup game_group = {
    .palettes = ball_palette, .sprite_count = SPRITE_COUNT, .palette_count = 1};
```

At startup, register the table and load the group into video memory; then draw by ID each frame:

```c
sprite_table_set(sprite_table, SPRITE_COUNT);
sprite_group_load(&game_group);              // false if VRAM or palettes run out, or the data is refused
...
sprite_draw(SPR_BALL, 0, x, y, 0);           // frame 0 at (x, y); flags: SPRITE_FLIP_H, ...
```

Limits: 128 sprites on screen, 1,024 8x8 tiles of sprite graphics, 16 palettes of 15 colors. Rotation, flips, layers and animation frames: [api-reference.md](api-reference.md#spritesh), [sprites.md](sprites.md).

## 5. Entities, physics and sound

For more than a few objects, use entities: slots in fixed arrays (128 at most), each with a mask of components. The engine's systems move, bounce and draw them. This loop adds a bouncing ball each time A is pressed, with a sound:

```c
enum { SND_BOUNCE, SOUND_COUNT };
static const PsgSound bounce = {.frequency = 880, .frames = 6, .fade = -1};
static const PsgSound* const sound_table[SOUND_COUNT] = {[SND_BOUNCE] = &bounce};

int main(void) {
    serval_init();
    sprite_table_set(sprite_table, SPRITE_COUNT);
    sprite_group_load(&game_group);
    psg_table_set(sound_table, SOUND_COUNT);
    physics_set_gravity(0, FX_ONE / 8);      // 1/8 pixel per frame per frame, downward

    for (;;) {
        frame_begin();

        if (button_pressed(BUTTON_A)) {
            Entity e = entity_create(C_POS | C_VEL | C_SPR | C_BODY);
            if (e != ENTITY_NONE) {          // ENTITY_NONE: all 128 slots in use
                u32 i = entity_index(e);
                pos_x[i] = FX(116);
                pos_y[i] = FX(20);
                vel_x[i] = FX(random_range(-2, 2));
                spr_id[i] = SPR_BALL;
                body_w[i] = body_h[i] = 8;
                body_bounce[i] = 224;        // keeps 7/8 of its speed per floor bounce
                psg_play(SND_BOUNCE);
            }
        }

        sys_movement();                      // position += velocity
        sys_physics();                       // gravity, bounces off the screen edges
        sys_render();                        // draws every C_POS | C_SPR entity

        frame_end();
    }
}
```

Your own components are bits from `C_GAME(0)` to `C_GAME(14)` with arrays you declare yourself (`static u8 hp[MAX_ENT];`); your own systems loop with `ECS_FOR_EACH(i, C_POS | C_ENEMY) { ... }` (after `#define C_ENEMY C_GAME(0)`). Collisions between two entities are `body_overlap(a, b)`, which takes slot indices (`entity_index(e)`, or `i` in `ECS_FOR_EACH`), not handles. See [ecs.md](ecs.md) and `bunnymark`.

## 6. Text and debugging

```c
text_print_line(0, 0, text_format("SCORE %5d", score));   // column 0, row 0 of 30x20
text_set_style(TEXT_HIGHLIGHT);                            // yellow until set back
text_print_centered(5, text_format("%.3s %6d", initials, best)); // %.3s: a char[3]
text_set_style(TEXT_NORMAL);
debug_log(text_format("spawned %u", count));              // mGBA's log window
```

`frame_cpu_permille()` shows how much of the frame your game uses; `examples/bunnymark` displays it. Warnings in the log (`serval: sprite_draw: sprite 3 is not loaded; ...`) say what went wrong and how to fix it.

## Next

- [api-reference.md](api-reference.md): every function, its units and limits.
- [core-api.md](core-api.md): hardware the engine uses and reserves, and what games must not touch.
- [sprites.md](sprites.md#animation): sprite animation (`sys_animate`, frame sequences).
- [tilemaps.md](tilemaps.md): tilesets, map layers, the camera, map bodies and map collision.
- [audio.md](audio.md#psg-music): PSG music; [tracker music and sampled sound effects](audio.md#sound-bank) from a sound bank (`serval_add_soundbank()`, [development.md](development.md#building-a-game); the `jukebox` example).
- [runtime-systems.md](runtime-systems.md): save data, fades, paths, physics details.
- [surface.md](surface.md): the pixel surface, for games that draw their own picture (first-person views, polygons).
- [development.md](development.md#memory-use): memory (IWRAM) budgets, and [the benchmark](development.md#benchmark).
- [licensing.md](licensing.md): the notices a shipped game must include.
