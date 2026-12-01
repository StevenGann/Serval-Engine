// Runs the test suites on the GBA. Built as a ROM and run headless with
// mgba-rom-test: output goes to mGBA's debug log (debug_log), and
// mgba-rom-test's exit code (debug_exit) is 1 if any check failed, else 0.

#include "../test.h"
#include "serval/core.h"
#include "serval/debug.h"

extern const TestSuite core_tests;
extern const TestSuite libc_tests;
extern const TestSuite sprite_tests;
extern const TestSuite gba_text_tests;
extern const TestSuite audio_tests;
extern const TestSuite splash_tests;
extern const TestSuite gba_map_tests;
extern const TestSuite gba_present_tests;
extern const TestSuite gba_blend_tests;
extern const TestSuite gba_ecs_cost_tests;
extern const TestSuite gba_vm_tests;
extern const TestSuite gba_sprite_tiles_tests; // sprite tiles: runtime sprite tiles
extern const TestSuite gba_palette_tests;      // palettes: palette writes
extern const TestSuite gba_stream_tests;
extern const TestSuite gba_raster_tests; // raster: raster effects
extern const TestSuite gba_wave_tests;   // wave channel: the PSG wave channel

extern const TestSuite gba_map_movement_cost_tests; // ladders and slopes: their cost
extern const TestSuite gba_vm_sound_tests; // vm sound: scripts' tracker music and sampled effects
extern const TestSuite gba_lz77_tests;     // lz77: LZ77-compressed sprites and tilesets
extern const TestSuite gba_link_tests;     // debug link: the agent, dormant without an endpoint
// debug link (E9): a hot reload's cost
extern const TestSuite gba_link_reload_tests;
extern const TestSuite gba_surface_tests; // surface: the pixel surface
extern const TestSuite gba_rtc_tests;     // the real-time clock: the cartridge's GPIO driver

void test_output(const char* line) {
    debug_log(line);
}

int main(void) {
    serval_init();

    static const TestSuite* const suites[] = {
        &ecs_tests,
        &math_tests,
        &physics_tests,
        &map_tests,
        &map_slope_tests, // ladders and slopes
        &random_tests,
        &text_format_tests,
        &core_tests,
        &libc_tests,
        &sprite_tests,
        &gba_stream_tests,
        &gba_text_tests,
        &audio_tests,
        &splash_tests,
        &gba_map_tests,
        &anim_tests,
        &gba_present_tests,
        &gba_blend_tests,
        &psg_sequencer_tests,
        &psg_wave_tests, // wave channel
        &gba_wave_tests, // wave channel
        &rtc_tests,      // the real-time clock, on fakes
        &gba_rtc_tests,  // the real-time clock: the cartridge's, absent in mGBA
        &input_tests,
        &path_tests,
        &gba_ecs_cost_tests,
        &gba_map_movement_cost_tests, // ladders and slopes: their cost
        &vm_tests,
        &vm_plain_ops_begin, // the fast ops: the suite again without them
        &vm_tests,
        &vm_plain_ops_end,
        &gba_vm_tests,
        &gba_raster_tests,       // raster:
        &gba_sprite_tiles_tests, // sprite tiles: runtime sprite tiles
        &gba_palette_tests,      // palettes: palette writes
        &splash_logic_tests,
        &color_tests,
        &planned_audio_tests,
        &planned_sprites_tests,
        &planned_map_tests,
        &planned_screen_tests,
        &gba_vm_sound_tests, // vm sound: scripts' sound calls without a bank
        &lz77_tests,         // lz77: the loaders' check
        &gba_lz77_tests,     // lz77: the loaders, against plain tiles
        // debug link: debug_break(); the agent, dormant without an endpoint (the
        // save suites run in serval_tests_sram, rom/save_main.c)
        &planned_debug_tests,
        &gba_link_tests,
        // debug link (E9): a hot reload's cost
        &gba_link_reload_tests,
        // surface: the pixel surface. Last: it writes over the VRAM of the
        // text layer, the tileset and the sprite tiles
        &gba_surface_tests,
    };
    // Not the failure count itself: exit codes wrap at 256, so 256 failures
    // would look like a pass.
    debug_exit(test_run(suites, sizeof(suites) / sizeof(suites[0])) ? 1 : 0);
}
