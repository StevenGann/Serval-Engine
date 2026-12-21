// voxel: a flight over a landscape drawn from a height map and a color map,
// the way the helicopter simulators of the early 1990s drew theirs (the
// technique s-macke's VoxelSpace project documents). No polygons: for every
// column of the screen a ray walks out over the map, and whatever ground
// rises above what the column has drawn so far is drawn above it.
//
// Demonstrates:
//   - The pixel surface (surface.h) for a second kind of 3D than the
//     raycaster's: the same 120 columns on their side
//     (surface_set_transform), a different renderer, all of it the game's
//     (view.c, whose comment explains the method and how it is made to fit)
//   - A world as big as the technique's originals: 1,024 x 1,024 cells that
//     repeat seamlessly, 16 bits a cell (8 of height, 8 of color), 2 MB of
//     the cartridge read directly, one read for each place a ray stops at
//   - A landscape made in Blender (terrain/terrain.blend) and baked there
//     with its light (terrain/bake.py: the sun, the shadows, the sky's light
//     in the hollows), so the game does no lighting; the two baked pictures
//     become the map, its 256 colors and its fog tables at build time
//     (tools/make-voxel-terrain.py)
//   - Fog in an 8-bit picture: a table from each color to the color nearest
//     to it under 1 to 8 eighths of haze, looked up only for the spans drawn
//     in the distance, so the world fades out instead of ending
//   - A sky that costs nothing to draw and none of the 256 colors: the
//     surface's color 0 is transparent, and the backdrop behind it is a
//     gradient, a color per screen line (raster_backdrop), that follows the
//     horizon as the eye climbs and dives
//   - Pictures that take more than a frame: 500,000 CPU cycles on FAST,
//     790,000 on NORMAL and 970,000 on FINE on average, against 280,896 a
//     frame, so 30, 20 and 15 pictures a second; the flight is stepped by the
//     sixtieths of a second the last picture took (frame_cpu_cycles), so the
//     eye is as fast over the ground at any of them. view_draw() is 3.8 KB
//     of ARM code in IWRAM
//   - The world again at half and at a quarter of the size (0.7 MB more
//     of ROM), read in the distance, where a column is wider than a cell:
//     far ground shimmers less as the eye moves (about a tenth less, for 4%
//     of a picture's time)
//   - What makes that fit (view.c): columns in pairs that share the ground
//     near the eye and stop at alternate distances far from it, so each ray
//     reads half the cells for the same picture; a table worked out once a
//     picture that makes a place one read, one multiply-add and a compare;
//     spans stored a word at a time, or as one to three bytes
//   - Flight instruments without a text layer: digits and labels in sprites (hud.c)
//
// What to expect when booting the ROM:
//   - The Serval Engine splash, then the landscape fades in, seen from the
//     air and already moving: green and straw-colored lowlands, dark forests
//     with a rough canopy, blue lakes paler at their shores with a rim of
//     sand, grey mountains with snow on them, the sunlit slopes bright and
//     the others in shadow. Near ground is made of blocks (a cell is many
//     pixels there, as in the originals); the distance fades into a pale
//     blue haze that meets the sky, which darkens to a deeper blue upwards.
//   - The flight flies itself at first: a lazy weave left and right, rising
//     over hills and mountains and sinking again over the lakes, for as long
//     as nothing is pressed. The world repeats every 1,024 cells, so it
//     never ends.
//   - CPU and FPS at the top: on the left what the last picture
//     cost, in percent of a sixtieth of a second (about 180 on FAST, 280 on
//     NORMAL, 350 on FINE); on the right the pictures a second (30, 20 or
//     15; the scenery moves it a little). In a web build the left number
//     is small and the right one 60: a browser is not a GBA.
//   - Along the bottom, ALT shows height above map zero, AUTO or MAN shows
//     who is flying, and SPD shows speed in map cells per second.
//   - LEFT, RIGHT: turn, easing in and out. UP: nose down, the eye sinks
//     and the horizon rises on the screen. DOWN: nose up, it climbs.
//     Released, it levels off. The eye can't fly into the ground: the land
//     ahead pushes it up.
//   - A (hold): faster, up to four times the cruising speed. B (hold):
//     slower, down to hovering in place.
//   - Any of those takes the controls from the autopilot; START gives them
//     back (and takes them again).
//   - R: more detail (FAST, NORMAL, FINE: 380, 560 and 640 cells far, with
//     more places along each ray, for fewer pictures a second). L: less. It starts on
//     NORMAL.
//   - SELECT: the fog off, and on again. Without it the landscape is drawn
//     in its own colors to the last step and ends at a hard edge, as in the
//     first voxel landscapes.
//   - No sound.
//   (In mGBA's default keyboard mapping: D-pad = arrow keys, A = X, B = Z,
//   L = A, R = S, START = Enter, SELECT = Backspace.)
//
// Uses only Serval Engine's API; no third-party headers. The game is split
// into view.c (the renderer), game.c (the flight) and hud.c (the digits);
// the terrain is generated into the build directory (voxel_terrain.c).

#include "voxel.h"

int main(void) {
    serval_init();
    serval_splash();

    // Behind black: the surface on its side, the colors, the digits.
    screen_set_brightness(SCREEN_BRIGHTNESS_MIN);
    surface_begin();
    surface_set_transform(0, 0, 0, FX(1), FX(1) / 2, 0);
    surface_set_colors(0, terrain_colors, 256);
    hud_load();
    view_init();
    game_init();

    for (int fade = SCREEN_BRIGHTNESS_MIN;; fade += fade < 0) {
        frame_begin();
        screen_set_brightness(fade);
        // How many sixtieths of a second the last picture took.
        u32 ticks = frame_cpu_cycles() / frame_budget_cycles() + 1;
        game_frame(ticks > 6 ? 6 : ticks);
        frame_end();
    }
}
