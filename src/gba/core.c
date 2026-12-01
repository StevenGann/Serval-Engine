#include "serval/core.h"
#include "serval/ecs.h"
#include "serval/gba.h"
#include "serval/random.h"
#include "serval/screen.h"
#include "serval/sprites.h"

#include <tonc.h>

#include "../core/input_internal.h"
#include "../core/random_internal.h"
#include "internal.h"
#include "screen_internal.h" // blending: serval_blend_apply

// The portable button bits are the GBA's KEYINPUT bits, so no translation is needed.
_Static_assert(BUTTON_A == KEY_A && BUTTON_B == KEY_B && BUTTON_SELECT == KEY_SELECT &&
                   BUTTON_START == KEY_START && BUTTON_RIGHT == KEY_RIGHT &&
                   BUTTON_LEFT == KEY_LEFT && BUTTON_UP == KEY_UP && BUTTON_DOWN == KEY_DOWN &&
                   BUTTON_R == KEY_R && BUTTON_L == KEY_L && BUTTON_ANY == KEY_ANY,
               "button bits must match KEYINPUT");

// Rebuilt from draw calls every frame and copied to OAM in VBlank, so sprites
// that are not drawn disappear. See "Sprite submission model" in docs/core-api.md.
OBJ_ATTR serval_shadow_oam[128] ALIGN4;
u32 serval_oam_used;
// The entries from this one on are hidden in the shadow: last frame's count.
// frame_end() hides only what this frame left visible below it, which costs
// a game with ten sprites nothing where hiding all 118 others each frame cost
// about 1,500 cycles. Whatever lowers serval_oam_used within a frame hides
// the entries it gives up (draw_streamed() in sprites.c).
static u32 oam_hidden_from;
u32 serval_matrices_used;
u32 serval_sprites_dropped;
u32 serval_sprites_untransformed;
SpriteStats serval_sprite_stats;

// CPU cycles per frame: 228 scanlines of 1232 cycles.
#define FRAME_BUDGET_CYCLES 280896u

void (*serval_map_prepare_hook)(void);
void (*serval_map_commit_hook)(void);
// palettes: palette writes (palette.c), NULL until the first one.
const ServalPaletteHooks* serval_palette_hooks;
void (*serval_raster_prepare_hook)(void); // raster:
void (*serval_raster_commit_hook)(void);  // raster:
Color serval_backdrop;                    // raster:
bool serval_backdrop_raster;              // raster:
// surface: the pixel surface (surface.c): whether it is on, its VBlank step
// (NULL while it is off) and the text layer's way to be told its video
// memory is gone (text.c sets it once the layer is set up).
bool serval_surface_on;
void (*serval_surface_commit_hook)(void);
void (*serval_text_lost_hook)(void);

// maxmod: tracker music and sampled sound effects (maxmod.c): the
// mixer, NULL until audio_bank_set(); whether frame_end() is waiting for
// VBlank (the mixer's VBlank part mixes when it isn't); and the engine's
// VBlank handler: Maxmod's part first, then raster effects', each only while
// its feature is on, installed while either is.
void (*serval_mixer_hook)(void);
volatile bool serval_frame_waiting;
void (*serval_vblank_mixer)(void);
void (*serval_vblank_raster)(void);

static void vblank_handler(void) {
    if (serval_vblank_mixer)
        serval_vblank_mixer();
    if (serval_vblank_raster)
        serval_vblank_raster();
}

void serval_vblank_update(void) {
    irq_add(II_VBLANK, serval_vblank_mixer || serval_vblank_raster ? vblank_handler : NULL);
}

static u32 frame_start_cycles;
static u32 last_frame_cycles;
static u32 frames; // frame_end() calls since serval_init()

// Timers 2 and 3 cascade into a free-running 32-bit CPU cycle counter.
static void cycle_counter_start(void) {
    REG_TM2CNT = 0;
    REG_TM3CNT = 0;
    REG_TM2D = 0;
    REG_TM3D = 0;
    REG_TM3CNT = TM_CASCADE | TM_ENABLE;
    REG_TM2CNT = TM_FREQ_1 | TM_ENABLE;
}

static u32 cycles_now(void) {
#ifdef SERVAL_WEB
    return serval_web_cycles();
#else
    // Re-read if the low half wrapped between reading the two halves.
    u32 hi, lo;
    do {
        hi = REG_TM3D;
        lo = REG_TM2D;
    } while (hi != REG_TM3D);
    return hi << 16 | lo;
#endif
}

void serval_init(void) {
    // Faster cartridge access than the power-on default (4/2 wait states, no
    // prefetch): ROM at 3/1 wait states with the prefetch buffer on, save RAM
    // at 8. This is the standard setting commercial games use and every
    // cartridge and flash cart supports. Code and data in ROM, including the
    // game's own, run noticeably faster.
    REG_WAITCNT = WS_STANDARD;

    irq_init(NULL);
    irq_enable(II_VBLANK);

    oam_init(oam_mem, 128); // hide whatever OAM held at power-on
    oam_init(serval_shadow_oam, 128);
    serval_oam_used = 0;
    oam_hidden_from = 0;

    // Mode 0 (tiled backgrounds), sprites on, sprite tiles mapped linearly.
    REG_DISPCNT = DCNT_MODE0 | DCNT_OBJ | DCNT_OBJ_1D;

    sprite_groups_reset();
    ecs_reset();
    random_seed(0);
    serval_entropy_reset();
    serval_repeat_reset();
    frames = 0;
    serval_psg_init();

    cycle_counter_start();
    frame_start_cycles = cycles_now();
    last_frame_cycles = 0;
#ifdef SERVAL_LINK_AGENT
    serval_link_init(); // debug link: dormant unless an endpoint answers (docs/debug-link.md)
#endif
}

void frame_begin(void) {
    frame_start_cycles = cycles_now();
    serval_oam_used = 0;
    serval_matrices_used = 0;
    serval_sprites_dropped = 0;
    serval_sprites_untransformed = 0;
    key_poll();
    serval_entropy_frame(frames, key_curr_state());
    // Last: it may call the button_secret_set() hook, which core.h promises
    // the frame's input and an empty sprite draw list.
    serval_repeat_frame(key_curr_state());
}

void frame_end(void) {
    serval_sprite_stats = (SpriteStats){.drawn = (u16)serval_oam_used,
                                        .matrices = (u16)serval_matrices_used,
                                        .dropped = (u16)serval_sprites_dropped,
                                        .untransformed = (u16)serval_sprites_untransformed};
    if (serval_scanline_stats)
        serval_count_scanlines(&serval_sprite_stats);
    for (u32 i = serval_oam_used; i < oam_hidden_from; i++)
        serval_shadow_oam[i].attr0 = ATTR0_HIDE;
    oam_hidden_from = serval_oam_used;
    if (serval_raster_prepare_hook) // raster: before the map, which streams what its lines show
        serval_raster_prepare_hook();
    if (serval_map_prepare_hook)
        serval_map_prepare_hook();

    last_frame_cycles = cycles_now() - frame_start_cycles;
    serval_frame_waiting = true; // maxmod: this frame_end() mixes after the flush
    VBlankIntrWait();
    serval_frame_waiting = false; // maxmod:
    oam_copy(oam_mem, serval_shadow_oam, 128);
    serval_stream_commit();       // streaming: step 2, frames newly drawn from streamed groups
    serval_sprite_tiles_commit(); // sprite tiles: step 3, sprite_set_tiles() copies
    // palettes: step 5, the palette banks written this frame (palette.c);
    // before the map hook, which does steps 4 and 6 (docs/frame-loop.md)
    if (serval_palette_hooks)
        serval_palette_hooks->flush();
    if (serval_map_commit_hook)
        serval_map_commit_hook();
    if (serval_surface_commit_hook) // surface: with step 6, the page flip and the transform
        serval_surface_commit_hook();
    serval_blend_apply();          // blending: step 7, the blend registers
    if (serval_raster_commit_hook) // raster: line 0's value, and DMA 0 restarted
        serval_raster_commit_hook();
    serval_psg_update();
    // maxmod: step 8, after the PSG: Maxmod's mmFrame(), the next VBlank's
    // samples. It runs after the count above, so its cycles are added.
    if (serval_mixer_hook) {
        u32 start = cycles_now();
        serval_mixer_hook();
        u32 mixed = cycles_now() - start;
        last_frame_cycles += mixed;
#ifdef SERVAL_LINK_AGENT
        serval_link_mixer_cycles = mixed; // debug link: STATS' mixer_cycles
#endif
    }
    frames++;
#ifdef SERVAL_LINK_AGENT
    if (serval_link_hook) // debug link: the agent's poll, set once an endpoint answered
        serval_link_hook();
#endif
}

u32 frame_count(void) {
    return frames;
}

u32 frame_cpu_cycles(void) {
    return last_frame_cycles;
}

// ARM code: by a constant, the divisions are multiplies there. Thumb code
// calls the software divider for them, about 400 cycles for the usual one.
SERVAL_ARM u32 frame_cpu_permille(void) {
    u32 cycles = last_frame_cycles;
    if (cycles <= 0xFFFFFFFFu / 1000) // no division for normal frames
        return cycles * 1000 / FRAME_BUDGET_CYCLES;
    // Over ~15 budgets, cycles * 1000 would overflow 32 bits: split it.
    return cycles / FRAME_BUDGET_CYCLES * 1000 +
           cycles % FRAME_BUDGET_CYCLES * 1000 / FRAME_BUDGET_CYCLES;
}

u32 frame_budget_cycles(void) {
    return FRAME_BUDGET_CYCLES;
}

bool button_down(u16 buttons) {
    return key_is_down(buttons) != 0;
}

bool button_pressed(u16 buttons) {
    return key_hit(buttons) != 0;
}

void screen_set_backdrop(Color color) {
    serval_backdrop = color;     // raster: put back when raster_backdrop() ends
    if (!serval_backdrop_raster) // raster: while it is on, its lines own the color
        pal_bg_mem[0] = color;
    // palettes: wins over a tileset_set_colors() write to color 0 made before
    if (serval_palette_hooks)
        serval_palette_hooks->overwritten(false, 0, 1);
}

bool gba_oam_submit(u16 attr0, u16 attr1, u16 attr2) {
    if (serval_oam_used >= 128)
        return false;
    obj_set_attr(&serval_shadow_oam[serval_oam_used++], attr0, attr1, attr2);
    return true;
}
