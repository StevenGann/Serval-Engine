// The horde: what the night sends (prowl_rules.c says what and when), how it
// closes in on the serval, and the grid that says who stands where.
//
// Sixty foes each chasing the serval, each to be kept off the others and each
// a target for thorns and fireflies, would be thousands of pair tests a frame.
// Two things keep it cheap:
//   - A foe is steered once every 8 frames (an eighth of them each frame):
//     angle_of() toward the serval gives its velocity, and sys_movement()
//     does the rest.
//   - The grid: the world in cells of 16 pixels, each holding the slot of a
//     foe that stood there last. A foe writes itself into its cell every
//     frame; nothing ever clears a cell. A lookup reads the 3 x 3 cells around
//     a point and checks each slot's real position, so a stale cell (its foe
//     has moved on or is gone) simply fails the check. A cell holds one slot,
//     so of two foes in one cell a lookup sees one; they are pushed apart when
//     steered, so that doesn't last. The grid repeats every 512 pixels, far
//     more than the horde's spread around the serval.

#include "game.h"

u8 foe_kind[MAX_ENT];
s16 foe_hp[MAX_ENT];
u8 foe_flash[MAX_ENT];
u8 foe_burn[MAX_ENT];
u16 timer[MAX_ENT];

#define GRID_SIZE 32 // cells a side
static u8 grid[GRID_SIZE * GRID_SIZE] SERVAL_EWRAM_BSS;

// The cell of a world position: 16 pixels a cell is 12 bits of a FIXED.
static inline u32 cell_of(FIXED x, FIXED y) {
    return (((u32)y >> 12) % GRID_SIZE) * GRID_SIZE + ((u32)x >> 12) % GRID_SIZE;
}

// The giants are bigger than a cell, so lookups test them besides.
#define MAX_GIANTS 2
static u8 giants[MAX_GIANTS];
static int spawn_wait; // frames until the wave's next spawn

#define PUSH 90         // 256ths of a pixel a frame: how hard a foe is pushed off another
#define APART FX(11)    // foes closer than this, on both axes, push each other away
#define STRAY_X FX(180) // a foe left this far behind comes back in at the screen's edge
#define STRAY_Y FX(140) //
#define EDGE 14         // pixels outside the screen that foes appear at
#define FLOCK 10        // bats in a flock
#define RING 18         // mice in a ring
#define RING_RADIUS 136 // pixels: just out of sight all around

static const struct {
    u8 sprite, w, h;
} looks[PROWL_FOE_KINDS] = {
    [PROWL_MOUSE] = {SPR_MOUSE, 12, 10},
    [PROWL_BEETLE] = {SPR_BEETLE, 12, 10},
    [PROWL_BAT] = {SPR_BAT, 12, 8},
    [PROWL_SNAKE] = {SPR_SNAKE, 12, 8},
    [PROWL_SCORPION] = {SPR_SCORPION, 12, 10},
    [PROWL_GIANT_RAT] = {SPR_GIANT_RAT, 26, 26},
    [PROWL_GIANT_SCORPION] = {SPR_GIANT_SCORPION, 26, 26},
};

static bool is_giant(u32 i) {
    return foe_kind[i] >= PROWL_FOES;
}

void foes_reset(void) {
    for (int g = 0; g < MAX_GIANTS; g++)
        giants[g] = MAX_ENT;
    spawn_wait = 0;
}

// Sets a foe's velocity toward the serval, (dx, dy) away, and off the foes
// it is crowding.
static void steer(u32 i, FIXED dx, FIXED dy) {
    int speed = prowl_foe(foe_kind[i])->speed;
    u16 a = angle_of(dx, dy);
    FIXED vx = fx_cos(a) * speed / FX_ONE, vy = fx_sin(a) * speed / FX_ONE;
    FIXED x = center_x(i), y = center_y(i);
    int push_x = 0, push_y = 0;
    for (int cy = -1; cy <= 1; cy++)
        for (int cx = -1; cx <= 1; cx++) {
            u32 o = grid[cell_of(x + FX(16) * cx, y + FX(16) * cy)];
            if (o == i || !ent_has(o, C_FOE))
                continue;
            FIXED sx = x - center_x(o), sy = y - center_y(o);
            if (sx <= -APART || sx >= APART || sy <= -APART || sy >= APART)
                continue;
            // Two on the very same spot part by their slots.
            push_x += sx > 0 || (sx == 0 && i > o) ? 1 : -1;
            push_y += sy > 0 || (sy == 0 && i > o) ? 1 : -1;
        }
    vel_x[i] = vx + PUSH * int_clamp(push_x, -1, 1);
    vel_y[i] = vy + PUSH * int_clamp(push_y, -1, 1);
    // The art faces right.
    if (dx < 0)
        spr_flags[i] |= SPRITE_FLIP_H;
    else
        spr_flags[i] &= (u16)~SPRITE_FLIP_H;
}

static u32 spawn_foe(int kind, FIXED x, FIXED y) {
    if (foe_count >= MAX_FOES)
        return MAX_ENT;
    u32 i = spawn(C_FOE | C_VEL | C_ANIM, looks[kind].sprite, looks[kind].w, looks[kind].h, x, y,
                  kind >= PROWL_FOES ? DEPTH_GIANT : DEPTH_FOE);
    if (i == MAX_ENT)
        return MAX_ENT;
    foe_count++;
    foe_kind[i] = (u8)kind;
    foe_hp[i] = (s16)prowl_foe_hp(kind, night_seconds);
    foe_flash[i] = 0;
    foe_burn[i] = 0;
    spr_anim_time[i] = (u8)(i % 8); // not all in step
    if (kind >= PROWL_FOES) {
        spr_flags[i] |= SPRITE_SCALED; // a giant: its foe at twice the size
        spr_scale[i] = FX(2);
        for (int g = 0; g < MAX_GIANTS; g++)
            if (giants[g] == MAX_ENT || !ent_has(giants[g], C_FOE) || !is_giant(giants[g])) {
                giants[g] = (u8)i;
                break;
            }
    }
    if (kind != PROWL_BAT)
        steer(i, player_x() - x, player_y() - y);
    return i;
}

// A point just outside the screen, on a side picked at random. (One random
// call a statement: C leaves the order of two in one expression open, and
// compilers differ.)
static void edge_point(FIXED* x, FIXED* y) {
    int left = camera_x() - EDGE, right = camera_x() + SCREEN_W + EDGE;
    int top = camera_y() - EDGE, bottom = camera_y() + SCREEN_H + EDGE;
    int side = random_range(0, 3);
    if (side < 2) {
        *x = FX(random_range(left, right));
        *y = FX(side ? bottom : top);
    } else {
        *x = FX(side == 2 ? left : right);
        *y = FX(random_range(top, bottom));
    }
}

void foes_event(ProwlEvent event) {
    FIXED x, y;
    switch (event) {
    case PROWL_EVENT_BATS: {
        // A wedge of bats from one side, straight across at the serval's height.
        bool from_left = random_u32() & 1;
        int speed = prowl_foe(PROWL_BAT)->speed;
        for (int k = 0; k < FLOCK; k++) {
            int back = EDGE + 12 * int_abs(k - FLOCK / 2);
            x = FX(from_left ? camera_x() - back : camera_x() + SCREEN_W + back);
            y = player_y() + FX(14 * (k - FLOCK / 2));
            u32 i = spawn_foe(PROWL_BAT, x, y);
            if (i != MAX_ENT)
                vel_x[i] = from_left ? speed : -speed;
        }
        break;
    }
    case PROWL_EVENT_RING:
        for (int k = 0; k < RING; k++) {
            u16 a = (u16)(k * 65536 / RING);
            spawn_foe(PROWL_MOUSE, player_x() + fx_cos(a) * RING_RADIUS,
                      player_y() + fx_sin(a) * RING_RADIUS);
        }
        break;
    case PROWL_EVENT_GIANT_RAT:
    case PROWL_EVENT_GIANT_SCORPION:
        edge_point(&x, &y);
        spawn_foe(event == PROWL_EVENT_GIANT_RAT ? PROWL_GIANT_RAT : PROWL_GIANT_SCORPION, x, y);
        break;
    default:
        break;
    }
}

void foes_update(void) {
    // The wave: one more foe every so often while there are fewer than it wants.
    const ProwlWave* wave = prowl_wave(night_seconds);
    if (spawn_wait > 0)
        spawn_wait--;
    if (spawn_wait == 0 && foe_count < wave->target) {
        FIXED x, y;
        edge_point(&x, &y);
        spawn_foe(prowl_wave_pick(wave, random_u32()), x, y);
        spawn_wait = wave->interval;
    }

    FIXED px = player_x(), py = player_y();
    u32 turn = frame_count();
    for (int n = 0; n < foe_count; n++) {
        u32 i = foe_slots[n];
        if (!ent_has(i, C_FOE))
            continue;
        FIXED x = center_x(i), y = center_y(i);
        FIXED dx = px - x, dy = py - y;
        grid[cell_of(x, y)] = (u8)i;
        if (foe_flash[i] && --foe_flash[i] == 0)
            spr_flags[i] &= (u16)~SPRITE_PALETTE_MASK; // its own colors again
        if (foe_burn[i])
            foe_burn[i]--;

        // A bite: its body on the serval's (14 x 10), less a pixel of mercy.
        FIXED reach_x = FX(6) + FX(body_w[i]) / 2, reach_y = FX(4) + FX(body_h[i]) / 2;
        if (dx > -reach_x && dx < reach_x && dy > -reach_y && dy < reach_y)
            player_hurt(prowl_foe(foe_kind[i])->damage);

        bool stray = dx > STRAY_X || dx < -STRAY_X || dy > STRAY_Y || dy < -STRAY_Y;
        if (foe_kind[i] == PROWL_BAT) {
            if (stray) // a bat flies straight on, and away
                entity_destroy(entity_at(i));
            continue;
        }
        if (stray) {
            // The serval outran it: it comes back in at the screen's edge.
            edge_point(&x, &y);
            pos_x[i] = x - FX(body_w[i]) / 2;
            pos_y[i] = y - FX(body_h[i]) / 2;
            steer(i, px - x, py - y);
        } else if (((i + turn) & 7) == 0) {
            steer(i, dx, dy);
        }
    }
}

void foes_flee(void) {
    for (int n = 0; n < foe_count; n++) {
        u32 i = foe_slots[n];
        if (!ent_has(i, C_FOE))
            continue;
        puff(center_x(i), center_y(i));
        entity_destroy(entity_at(i));
    }
}

// --- Finding foes ------------------------------------------------------------------

// True if foe i's body reaches within `radius` pixels (a square) of the point.
static bool within(u32 i, FIXED x, FIXED y, int radius) {
    FIXED dx = center_x(i) - x, dy = center_y(i) - y;
    FIXED rx = FX(radius) + FX(body_w[i]) / 2, ry = FX(radius) + FX(body_h[i]) / 2;
    return dx > -rx && dx < rx && dy > -ry && dy < ry;
}

u32 foe_near(FIXED x, FIXED y, int radius, u32 skip) {
    for (int cy = -1; cy <= 1; cy++)
        for (int cx = -1; cx <= 1; cx++) {
            u32 o = grid[cell_of(x + FX(16) * cx, y + FX(16) * cy)];
            if (o != skip && ent_has(o, C_FOE) && within(o, x, y, radius))
                return o;
        }
    for (int g = 0; g < MAX_GIANTS; g++) {
        u32 o = giants[g];
        if (o != MAX_ENT && o != skip && ent_has(o, C_FOE) && is_giant(o) &&
            within(o, x, y, radius))
            return o;
    }
    return MAX_ENT;
}

u32 foe_nearest(FIXED x, FIXED y) {
    u32 best = MAX_ENT;
    int best_d2 = 0x7FFFFFFF;
    for (int n = 0; n < foe_count; n++) {
        u32 i = foe_slots[n];
        if (!ent_has(i, C_FOE))
            continue;
        int dx = fx_to_int(center_x(i) - x), dy = fx_to_int(center_y(i) - y);
        int d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

u32 foe_random(void) {
    if (foe_count == 0)
        return MAX_ENT;
    FIXED px = player_x(), py = player_y();
    for (int tries = 0; tries < 6; tries++) {
        u32 i = foe_slots[random_range(0, foe_count - 1)];
        if (ent_has(i, C_FOE) && within(i, px, py, 100))
            return i;
    }
    return MAX_ENT;
}

// --- Hurting foes ------------------------------------------------------------------

static void beaten(u32 i) {
    FIXED x = center_x(i), y = center_y(i);
    kills++;
    puff(x, y);
    drop_glimmer(x, y, prowl_foe(foe_kind[i])->xp);
    if (is_giant(i)) {
        // A giant leaves a fish, and the ground shakes.
        drop_pickup(x, y + FX(12), PICKUP_FISH);
        puff(x - FX(8), y - FX(6));
        puff(x + FX(8), y + FX(6));
        shake_screen(20);
        psg_play(SND_POUNCE);
    } else {
        u32 luck = random_u32() % 400;
        if (luck < 6)
            drop_pickup(x, y, PICKUP_FISH);
        else if (luck < 9)
            drop_pickup(x, y, PICKUP_CATNIP);
        psg_play(SND_KILL);
    }
    entity_destroy(entity_at(i));
}

void foe_damage(u32 i, int damage, FIXED from_x, FIXED from_y, int knock) {
    if (!ent_has(i, C_FOE))
        return;
    foe_hp[i] = (s16)(foe_hp[i] - damage);
    if (foe_hp[i] <= 0) {
        beaten(i);
        return;
    }
    foe_flash[i] = 5;
    spr_flags[i] = (u16)((spr_flags[i] & ~SPRITE_PALETTE_MASK) | SPRITE_PALETTE(PAL_FLASH));
    if (knock && !is_giant(i)) { // thrown back from where the blow came
        u16 a = angle_of(center_x(i) - from_x, center_y(i) - from_y);
        pos_x[i] += fx_cos(a) * knock;
        pos_y[i] += fx_sin(a) * knock;
    }
    psg_play(SND_HIT);
}

int foes_hit_box(FIXED x, FIXED y, int hw, int hh, int damage, int knock) {
    int hits = 0;
    for (int n = 0; n < foe_count; n++) {
        u32 i = foe_slots[n];
        if (!ent_has(i, C_FOE))
            continue;
        FIXED dx = center_x(i) - x, dy = center_y(i) - y;
        FIXED rx = FX(hw) + FX(body_w[i]) / 2, ry = FX(hh) + FX(body_h[i]) / 2;
        if (dx > -rx && dx < rx && dy > -ry && dy < ry) {
            foe_damage(i, damage, x, y, knock);
            hits++;
        }
    }
    return hits;
}

int foes_hit_circle(FIXED x, FIXED y, int radius, int damage, int knock) {
    int hits = 0;
    for (int n = 0; n < foe_count; n++) {
        u32 i = foe_slots[n];
        if (!ent_has(i, C_FOE))
            continue;
        int dx = fx_to_int(center_x(i) - x), dy = fx_to_int(center_y(i) - y);
        int r = radius + body_w[i] / 2;
        if (dx * dx + dy * dy <= r * r) {
            foe_damage(i, damage, x, y, knock);
            hits++;
        }
    }
    return hits;
}
