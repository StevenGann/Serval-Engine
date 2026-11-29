// survivors: "Night Prowl", a horde survival game. A serval alone in the long
// grass, a night six minutes long, and everything that creeps coming for it.
// The player only runs: the serval's weapons fire by themselves, and what the
// foes leave behind makes it stronger, one choice at a time.
//
// Demonstrates:
//   - A crowd on the engine's fixed pools: up to 60 foes, 24 glimmers, 8
//     thorns, 10 puffs and 3 pickups, each kind capped (game.h) so the total
//     stays inside the 128 entities and the 128 hardware sprites; past a cap
//     a glimmer's worth is added to one already lying there and a puff is
//     skipped, so nothing fails. Each kind's slots are listed once a frame
//     (ecs_gather) and every loop walks its own short list
//   - Crowd behaviour that fits a 16.78 MHz CPU (foes.c): a grid of 16-pixel
//     cells, rewritten as the foes move and never cleared (an entry counts
//     only if the foe it names is still there), answers "which foe is near
//     this point" for the weapons and keeps the horde from piling into one
//     spot; a foe aims at the serval (angle_of, fx_cos, fx_sin) only every
//     eighth frame, an eighth of them a frame
//   - An endless field: one 32 x 32-metatile layer on background 3 that
//     repeats (MAP_LAYER_WRAP) under a camera with no edge (camera_set, no
//     playfield layer), the serval starting far from the world's origin
//   - Three screen-sized layers taking turns on background 1, in front of
//     the sprites and held still (MAP_LAYER_FIXED): the HUD's experience bar,
//     whose 30 tiles are redrawn as it fills (tileset_set_tiles), the panel
//     of the level-up menu and the results, and the title's logo; the night
//     shows dimly through the panel (screen_set_blend)
//   - Sprites drawn by hand beside the ECS's (sprite_draw, sprite_draw_ex):
//     the claws' swipe, the fireflies, the moonbeams and the pounce's ring
//     cost no entity; the ring is one picture scaled as it grows, the giants
//     are the ordinary foes' art at twice the size (SPRITE_SCALED, spr_scale)
//     in a redder palette, and the menu's icons are the weapons' own sprites
//     shrunk, above the panel (SPRITE_ABOVE_FOREGROUND)
//   - Light: moonbeams and the ring are added to the grass behind them
//     (SPRITE_BLEND); a foe that is hit shows white for a moment (the same
//     sprite with another palette, SPRITE_PALETTE); in the last minute the
//     whole field pales from night to morning by palette writes
//     (tileset_set_colors, color_mix), and dawn comes with a white flash
//     (screen_set_brightness)
//   - Rotation only where it shows: the thorns point the way they fly
//     (spr_angle); nothing else pays for a rotation matrix
//   - A portable core tested on the host (prowl_rules.c,
//     tests/survivors_tests.c): every number of the game, the upgrades'
//     levels, the foes, the night's twelve waves and its events, the
//     experience curve, the three choices of a level-up, the records
//   - A game that plays itself: left alone, the title starts a demo in which
//     the serval runs by a few simple rules (player.c) and picks its upgrades
//     at random; the same demo, run headless, is how the game's load was
//     measured (docs/development.md)
//   - Art drawn at boot from pictures written as text and from arithmetic
//     (art.c): the animals, each over its own shadow; turf in soft patches
//     from noise that repeats without a seam, 64 metatiles of it and 28 more
//     with a plant or a stone on them; a title blown up from a small font.
//     PSG sound effects with priorities and a looping tune (sound.c),
//     records in save memory (save_read, save_write)
//
// What to expect when booting the ROM:
//   After the engine's splash, the title fades in: the logo NIGHT PROWL in
//   orange over dark grass that drifts by, SURVIVE UNTIL DAWN, a spotted
//   serval galloping on the spot at twice its size, PRESS START blinking, the controls, and the
//   records once a night has been played. A quiet tune in a minor key loops.
//   Left alone for ten seconds, the game plays itself (DEMO - PRESS START
//   blinks); any of START, A or B returns to the title.
//
//   START begins a night. The serval stands in the middle of the screen and
//   the D-pad runs it in eight directions over grass that never ends; the
//   camera follows. Along the top: a bar that fills with experience, LV and
//   the level, the time left until dawn counting down from 6:00, and FOES,
//   the number beaten. Under the serval is its health, a small green bar.
//
//   Mice come from every side, then beetles (blue, slow, tough), snakes
//   (green, quick) and scorpions (orange, the toughest); they walk straight
//   at the serval and spread out rather than stack. A bite costs health,
//   flashes the serval white and shakes the screen; it then blinks, unharmed,
//   for three quarters of a second. About once a second the claws swipe by
//   themselves, a pale crescent beside the serval on the side of the nearest
//   foe. A foe that is hit flashes white and is knocked back; beaten, it
//   leaves a puff and a twinkling glimmer (blue, green for more, gold for
//   most).
//   Glimmers fly to the serval when it comes close and fill the bar.
//
//   A full bar is a level: the night stands still and a panel offers three
//   upgrades, each with its picture, its next level and what that brings.
//   UP and DOWN move the cursor, A takes one. There are five weapons (CLAWS;
//   THORNS, thrown at the nearest foe; FIREFLIES, yellow lights circling the
//   serval; MOONBEAM, pale shafts of light striking foes at random; POUNCE, a
//   pale ring bursting outward that knocks everything back) and three boons
//   (SWIFT PAWS, KEEN EARS, which call glimmers from further off, THICK FUR),
//   five levels each; with all of them full the panel offers a fish.
//
//   Now and then a foe leaves a fish (30 health) or a sprig of catnip (every
//   glimmer on the field flies in); they blink before they vanish. Red
//   messages announce the night's events: A FLOCK OF BATS! (ten purple bats
//   crossing the screen in a wedge, at 1:15 and five more times), A GIANT
//   RAT! at 2:00 and A GIANT SCORPION! at 4:00 (twice the size, dark red,
//   very tough, each leaving a fish), THEY CLOSE IN! at 3:00 and 5:00 (a ring
//   of mice around the serval). In the last minute THE SKY PALES and the
//   grass turns from night blue-green to morning green.
//
//   At 0:00 the screen flashes white, DAWN!, and every foe left is gone, the
//   nearest in puffs; with no health left the serval is gone in a puff and THE NIGHT
//   WINS. Either way a panel then shows the time survived, the level and the
//   foes beaten, A NEW BEST! when any of them is a record (kept in save
//   memory), and START returns to the title. START during a night pauses
//   (PAUSED, the tune silent). SELECT shows the frame's load: CPU now and at
//   its peak in percent, entities, hardware sprites, and draws lost to the
//   hardware's limits, which stays 0.
//
//   Sound: the tune through the night, a soft swish for each swipe, a tick
//   for a hit, a short chirp for each glimmer, a rising arpeggio for a
//   level, a low thud for a bite, a rumble for a giant, a fanfare at dawn,
//   a falling phrase at the end.

#include "game.h"

int main(void) {
    serval_init();
    serval_splash();
    game_init(); // draws the art, then the title
    for (;;) {
        frame_begin();
        game_frame();
        frame_end();
    }
}
