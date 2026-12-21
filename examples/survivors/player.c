// The serval: it runs where the D-pad says, and that is all the player does.
// Its weapons fire by themselves (weapons.c). In the title's demo it runs by
// itself too.

#include "game.h"

#define MERCY 45     // frames a bite keeps the next ones off
#define DIAGONAL 181 // 256ths: 1 / sqrt(2), so a diagonal is no faster
#define BEAT FX(3)   // distance between gallop poses

u32 player;
int hp;
bool facing_left;
static int mercy;            // frames left blinking after a bite
static FIXED stride;         // distance into the gallop cycle
static int auto_dx, auto_dy; // the demo: the way it has decided to run

void player_spawn(FIXED x, FIXED y) {
    player = spawn(C_PLAYER | C_VEL, SPR_SERVAL, 14, 10, x, y, DEPTH_PLAYER);
    hp = prowl_max_hp(upgrades[PROWL_FUR]);
    facing_left = false;
    mercy = stride = 0;
    auto_dx = auto_dy = 0;
}

// The demo's serval. It backs away from the foes that are close, each
// counting more the closer it is; with none close it fetches the nearest
// glimmer or pickup; with none of those either it closes in on the nearest
// foe, to a claw's length beside it. It makes up its mind every 8 frames, so
// it doesn't dither.
#define WARY 30 // pixels: foes nearer than this are backed away from
#define KEEN 90 // things to pick up nearer than this are fetched
#define CLAW 28 // how far beside a foe it likes to stand

static int toward(int d, int other) {
    // One of the D-pad's eight ways: an axis counts unless the other dwarfs it.
    return 2 * int_abs(d) < int_abs(other) || int_abs(d) < 3 ? 0 : d < 0 ? -1 : 1;
}

static void autopilot(void) {
    if (frame_count() % 8)
        return;
    FIXED px = player_x(), py = player_y();
    int flee_x = 0, flee_y = 0;
    int best = 1 << 30, want_x = 0, want_y = 0; // the nearest foe, then where to go
    for (int n = 0; n < foe_count; n++) {
        u32 i = foe_slots[n];
        if (!ent_has(i, C_FOE))
            continue;
        int dx = fx_to_int(px - center_x(i)), dy = fx_to_int(py - center_y(i));
        int far = int_max(int_abs(dx), int_abs(dy)) + int_min(int_abs(dx), int_abs(dy)) / 2;
        if (far < best) {
            best = far;
            want_x = -dx + (dx < 0 ? -CLAW : CLAW); // beside it, on the serval's side
            want_y = -dy;
        }
        if (far >= WARY)
            continue;
        flee_x += dx * (WARY - far) / (far + 1);
        flee_y += dy * (WARY - far) / (far + 1);
    }
    if (flee_x || flee_y) {
        auto_dx = toward(flee_x, flee_y);
        auto_dy = toward(flee_y, flee_x);
        return;
    }
    best = KEEN * KEEN;
    for (int pass = 0; pass < 2; pass++) {
        const u8* slots = pass ? pickup_slots : glimmer_slots;
        int count = pass ? pickup_count : glimmer_count;
        for (int n = 0; n < count; n++) {
            u32 i = slots[n];
            if (!ent_has(i, pass ? C_PICKUP : C_GLIMMER))
                continue;
            int dx = fx_to_int(center_x(i) - px), dy = fx_to_int(center_y(i) - py);
            if (int_abs(dx) < KEEN && int_abs(dy) < KEEN && dx * dx + dy * dy < best) {
                best = dx * dx + dy * dy;
                want_x = dx;
                want_y = dy;
            }
        }
    }
    auto_dx = toward(want_x, want_y);
    auto_dy = toward(want_y, want_x);
}

void player_update(void) {
    int dx = (button_down(BUTTON_RIGHT) ? 1 : 0) - (button_down(BUTTON_LEFT) ? 1 : 0);
    int dy = (button_down(BUTTON_DOWN) ? 1 : 0) - (button_down(BUTTON_UP) ? 1 : 0);
    if (demo) {
        autopilot();
        dx = auto_dx;
        dy = auto_dy;
    }
    FIXED speed = prowl_speed(upgrades[PROWL_PAWS]);
    // Count distance before normalizing diagonals. Paw upgrades speed
    // up the gait by the same amount as the player.
    spr_frame[player] = dx || dy ? (u8)(1 + stride / BEAT) : 0;
    stride = dx || dy ? (stride + speed) % (GALLOP_FRAMES * BEAT) : 0;
    if (dx && dy)
        speed = speed * DIAGONAL / 256;
    vel_x[player] = dx * speed;
    vel_y[player] = dy * speed;
    if (dx)
        facing_left = dx < 0;

    if (mercy > 0)
        mercy--;
    u16 flags = facing_left ? SPRITE_FLIP_H : 0;
    if (mercy > MERCY - 6)
        flags |= SPRITE_PALETTE(PAL_FLASH); // white for a moment, then blinking
    else if (mercy / 2 % 2)
        flags |= SPRITE_HIDDEN;
    spr_flags[player] = flags;
}

void player_hurt(int damage) {
    if (mercy > 0 || hp <= 0)
        return;
    hp = int_max(hp - prowl_hurt(damage, upgrades[PROWL_FUR]), 0);
    mercy = MERCY;
    shake_screen(5);
    psg_play(SND_HURT);
}

void player_heal(int amount) {
    hp = int_min(hp + amount, prowl_max_hp(upgrades[PROWL_FUR]));
}

void player_draw(void) {
    int full = prowl_max_hp(upgrades[PROWL_FUR]);
    u8 eighths = (u8)((hp * 8 + full - 1) / full); // empty only at 0
    sprite_draw(SPR_HEALTH, eighths, fx_to_int(player_x()) - camera_x() - 8,
                fx_to_int(player_y()) - camera_y() + 13, 0);
}
