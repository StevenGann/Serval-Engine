// The flight: an eye over the landscape, flown by the buttons or by itself,
// and a picture of what it sees each time one is done.
//
// A picture takes longer than a sixtieth of a second to draw, so the flight
// counts time in ticks, sixtieths of a second, and main.c says how many the
// last picture took: the eye flies as fast over the ground whatever the
// pictures cost.

#include "voxel.h"

static Eye eye;
static int speed; // Places a tick
static int turn;  // angle a tick
static int climb; // height (4 fraction bits) a tick
static bool autopilot;
static int detail;
static bool fog;
static u32 clock; // ticks flown

// Pictures a second: those finished in the last 60 ticks.
static u32 fps, fps_ticks, fps_pictures;

#define SPEED_CRUISE (PLACE_ONE / 2) // 30 cells a second
#define SPEED_MAX (PLACE_ONE * 2)
#define SPEED_STEP (PLACE_ONE / 64)
#define TURN_MAX 220 // 72 degrees a second
#define CLIMB_MAX 14 // 52 heights a second
// The row of the horizon in level flight: a fifth of the way down, the eye
// looking a little down at the land.
#define HORIZON_LEVEL 44
// The eye stays this far above the ground, and below this height.
#define CLEARANCE (10 << 4)
#define CEILING (420 << 4)
// How high the autopilot likes to fly above the ground ahead.
#define CRUISE_HEIGHT (56 << 4)

void game_init(void) {
    eye = (Eye){.x = 600 * PLACE_ONE,
                .y = 420 * PLACE_ONE,
                .angle = ANGLE_DEG(200),
                .height = 120 << 4,
                .horizon = HORIZON_LEVEL};
    speed = SPEED_CRUISE;
    turn = 0;
    climb = 0;
    autopilot = true;
    detail = DETAIL_NORMAL;
    fog = true;
    fps = 0;
    clock = 0;
    view_set(detail, fog);
}

// The highest ground from the eye to `reach` cells ahead of it, with 4
// fraction bits.
static int ground_ahead(int reach) {
    int cx = view_cos(eye.angle), cy = view_sin(eye.angle);
    int highest = 0;
    for (int d = 0; d <= reach; d += 8) {
        Place x = eye.x + (Place)(cx * d) * (PLACE_ONE >> 16);
        Place y = eye.y + (Place)(cy * d) * (PLACE_ONE >> 16);
        highest = int_max(highest, terrain_height(x, y));
    }
    return highest << 4;
}

static void fly_tick(void) {
    int want_turn, want_climb;
    if (autopilot) {
        // A lazy weave, and over whatever comes.
        want_turn = (fx_sin((u16)(clock * 40)) + fx_sin((u16)(clock * 23 + 9000))) * 60 / FX_ONE;
        want_climb =
            int_clamp((ground_ahead(72) + CRUISE_HEIGHT - eye.height) / 24, -CLIMB_MAX, CLIMB_MAX);
        speed += int_clamp(SPEED_CRUISE - speed, -SPEED_STEP, SPEED_STEP);
    } else {
        want_turn = (button_down(BUTTON_RIGHT) - button_down(BUTTON_LEFT)) * TURN_MAX;
        want_climb = (button_down(BUTTON_DOWN) - button_down(BUTTON_UP)) * CLIMB_MAX;
        if (button_down(BUTTON_A))
            speed = int_min(speed + SPEED_STEP, SPEED_MAX);
        if (button_down(BUTTON_B))
            speed = int_max(speed - SPEED_STEP, 0);
    }
    // Eased: the eye leans into a turn and a climb, and out of them.
    turn += (want_turn * 16 - turn) / 12;
    climb += (want_climb * 16 - climb) / 12;
    eye.angle = (u16)(eye.angle + turn / 16);
    eye.x += (Place)(((int64_t)view_cos(eye.angle) * speed) >> 16);
    eye.y += (Place)(((int64_t)view_sin(eye.angle) * speed) >> 16);
    eye.height += climb / 16;

    // Never into the ground: pushed up gently by what is ahead, firmly by
    // what is below.
    int floor = ground_ahead(16) + CLEARANCE;
    if (eye.height < floor)
        eye.height += (floor - eye.height + 3) / 4;
    floor = (terrain_height(eye.x, eye.y) << 4) + CLEARANCE / 2;
    if (eye.height < floor)
        eye.height = floor;
    if (eye.height > CEILING)
        eye.height = CEILING;
    // Nose up, horizon down.
    eye.horizon = int_clamp(HORIZON_LEVEL - climb / 8, HORIZON_MIN, HORIZON_MAX);
    clock++;
}

void game_frame(u32 ticks) {
    if (button_pressed(BUTTON_START))
        autopilot = !autopilot;
    else if (button_down(BUTTON_A | BUTTON_B | BUTTON_LEFT | BUTTON_RIGHT | BUTTON_UP |
                         BUTTON_DOWN))
        autopilot = false;
    bool changed = false;
    if (button_pressed(BUTTON_R) && detail < DETAIL_COUNT - 1) {
        detail++;
        changed = true;
    }
    if (button_pressed(BUTTON_L) && detail > 0) {
        detail--;
        changed = true;
    }
    if (button_pressed(BUTTON_SELECT)) {
        fog = !fog;
        changed = true;
    }
    if (changed)
        view_set(detail, fog);

    for (u32 i = 0; i < ticks; i++)
        fly_tick();

    fps_pictures++;
    fps_ticks += ticks;
    if (fps_ticks >= 60) {
        fps = fps_pictures * 60 / fps_ticks;
        fps_pictures = 0;
        fps_ticks = 0;
    }

    raster_backdrop(view_sky(eye.horizon));
    view_draw(&eye, surface_pixels());
    surface_flip();

    // Top left: what the last picture cost, in percent of a sixtieth of a
    // second. Top right: pictures a second.
    hud_number(28, 4, frame_cpu_permille() / 10);
    hud_number(236, 4, fps);
}
