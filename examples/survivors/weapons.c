// The five weapons. Each fires by itself when its cooldown runs out, at the
// level the serval has it (prowl_rules.c holds every number). Only the thorns
// are entities; the rest are a few sprites drawn by hand each frame, which
// costs no entity and puts them in front of the horde.

#include "game.h"

static int cool[PROWL_WEAPONS]; // frames until each weapon fires again

// --- Claws: a swipe beside the serval -------------------------------------------

#define CLAW_FRAMES 9 // how long a swipe shows: three frames of art
static int claw_timer;
static bool claw_left, claw_both;
static int claw_reach;

static void claws_update(const ProwlWeapon* w) {
    if (claw_timer > 0)
        claw_timer--;
    if (--cool[PROWL_CLAWS] > 0)
        return;
    cool[PROWL_CLAWS] = w->cooldown;
    claw_timer = CLAW_FRAMES;
    // On the side of the nearest foe; the side the serval faces if none is near.
    u32 nearest = foe_nearest(player_x(), player_y());
    claw_left = facing_left;
    if (nearest != MAX_ENT && int_abs(fx_to_int(center_y(nearest) - player_y())) < 64)
        claw_left = center_x(nearest) < player_x();
    claw_both = w->count > 1;
    claw_reach = w->size;
    FIXED out = FX(6 + claw_reach / 2); // from the serval's middle to the swipe's
    for (int side = 0; side < w->count; side++) {
        bool left = side ? !claw_left : claw_left;
        foes_hit_box(player_x() + (left ? -out : out), player_y(), claw_reach / 2,
                     claw_reach / 2 + 4, w->damage, 4);
    }
    psg_play(SND_SWIPE);
}

static void claws_draw(int x, int y) {
    if (claw_timer == 0)
        return;
    u8 frame = (u8)((CLAW_FRAMES - claw_timer) / 3);
    FIXED scale = FX(claw_reach) / 32; // the art is 32 pixels: the last level's is bigger
    int out = 6 + claw_reach / 2;
    for (int side = 0; side < (claw_both ? 2 : 1); side++) {
        bool left = side ? !claw_left : claw_left;
        sprite_draw_ex(SPR_CLAWS, frame, x + (left ? -out : out) - 16, y - 16, 0, scale, scale,
                       left ? SPRITE_FLIP_H : 0);
    }
}

// --- Thorns: thrown at the nearest foe --------------------------------------------

#define THORN_SPEED FX(3)
#define THORN_FRAMES 50
#define THORN_SPREAD ANGLE_DEG(11) // between the thorns of a volley
static u8 thorn_last[MAX_ENT];     // the foe a thorn went through last: not hit twice running

static void thorns_update(const ProwlWeapon* w) {
    for (int n = 0; n < thorn_count; n++) {
        u32 i = thorn_slots[n];
        if (!ent_has(i, C_THORN))
            continue;
        if (--timer[i] == 0) {
            entity_destroy(entity_at(i));
            continue;
        }
        u32 hit = foe_near(center_x(i), center_y(i), 4, thorn_last[i]);
        if (hit == MAX_ENT)
            continue;
        foe_damage(hit, w->damage, center_x(i) - vel_x[i], center_y(i) - vel_y[i], 3);
        thorn_last[i] = (u8)hit;
        if (--foe_hp[i] <= 0)
            entity_destroy(entity_at(i));
    }

    if (--cool[PROWL_THORNS] > 0)
        return;
    cool[PROWL_THORNS] = w->cooldown;
    // At the nearest foe, or straight ahead when the grass is empty.
    u32 target = foe_nearest(player_x(), player_y());
    u16 aim = facing_left ? ANGLE_DEG(180) : 0;
    if (target != MAX_ENT)
        aim = angle_of(center_x(target) - player_x(), center_y(target) - player_y());
    for (int k = 0; k < w->count && thorn_count < MAX_THORNS; k++) {
        u16 a = (u16)(aim + (2 * k - (w->count - 1)) * THORN_SPREAD / 2);
        u32 i = spawn(C_THORN | C_VEL, SPR_THORN, 4, 4, player_x(), player_y(), DEPTH_THORN);
        if (i == MAX_ENT)
            break;
        thorn_count++;
        vel_x[i] = fx_mul(fx_cos(a), THORN_SPEED);
        vel_y[i] = fx_mul(fx_sin(a), THORN_SPEED);
        spr_angle[i] = a; // the art points right; an angle of 0 is drawn plain
        timer[i] = THORN_FRAMES;
        foe_hp[i] = w->size;
        thorn_last[i] = MAX_ENT;
    }
    psg_play(SND_THORN);
}

// --- Fireflies: circling the serval -------------------------------------------------

#define FIREFLY_TURN ANGLE_DEG(4) // a frame: once around in a second and a half
static u16 firefly_angle;

static void firefly_at(const ProwlWeapon* w, int k, FIXED* x, FIXED* y) {
    u16 a = (u16)(firefly_angle + k * 65536 / w->count);
    *x = fx_cos(a) * w->size;
    *y = fx_sin(a) * w->size;
}

static void fireflies_update(const ProwlWeapon* w) {
    firefly_angle += FIREFLY_TURN;
    for (int k = 0; k < w->count; k++) {
        FIXED x, y;
        firefly_at(w, k, &x, &y);
        u32 hit = foe_near(player_x() + x, player_y() + y, 6, MAX_ENT);
        if (hit != MAX_ENT && !foe_burn[hit]) {
            foe_burn[hit] = w->cooldown; // set first: the blow may be its last
            foe_damage(hit, w->damage, player_x(), player_y(), 2);
        }
    }
}

static void fireflies_draw(const ProwlWeapon* w, int px, int py) {
    for (int k = 0; k < w->count; k++) {
        FIXED x, y;
        firefly_at(w, k, &x, &y);
        sprite_draw(SPR_FIREFLY, (u8)((frame_count() / 8 + (u32)k) % 2), px + fx_to_int(x) - 8,
                    py + fx_to_int(y) - 8, 0);
    }
}

// --- Moonbeam: moonlight strikes foes at random ---------------------------------------

#define BEAMS 3        // shown at once
#define BEAM_FRAMES 14 // how long a strike's light stays
#define BEAM_BETWEEN 8 // frames between the strikes of a volley
static struct {
    FIXED x, y;
    int timer;
} beams[BEAMS];
static int strikes_left, strike_wait;

static void moonbeam_update(const ProwlWeapon* w) {
    for (int b = 0; b < BEAMS; b++)
        if (beams[b].timer > 0)
            beams[b].timer--;
    if (--cool[PROWL_MOONBEAM] <= 0) {
        cool[PROWL_MOONBEAM] = w->cooldown;
        strikes_left = w->count;
        strike_wait = 0;
    }
    if (strikes_left == 0 || strike_wait-- > 0)
        return;
    strike_wait = BEAM_BETWEEN;
    strikes_left--;
    u32 target = foe_random();
    if (target == MAX_ENT)
        return;
    for (int b = 0; b < BEAMS; b++)
        if (beams[b].timer == 0) {
            beams[b].x = center_x(target);
            beams[b].y = center_y(target);
            beams[b].timer = BEAM_FRAMES;
            foes_hit_circle(beams[b].x, beams[b].y, w->size, w->damage, 0);
            psg_play(SND_BEAM);
            break;
        }
}

static void moonbeam_draw(void) {
    for (int b = 0; b < BEAMS; b++) {
        if (beams[b].timer == 0 || (beams[b].timer < 5 && beams[b].timer % 2)) // it flickers out
            continue;
        int x = fx_to_int(beams[b].x) - camera_x() - 8;
        int y = fx_to_int(beams[b].y) - camera_y() - 28; // the foot's pool on the foe
        sprite_draw(SPR_BEAM, BEAM_FOOT, x, y, SPRITE_BLEND);
        sprite_draw(SPR_BEAM, BEAM_MIDDLE, x, y - 32, SPRITE_BLEND);
        sprite_draw(SPR_BEAM, BEAM_TOP, x, y - 64, SPRITE_BLEND);
    }
}

// --- Pounce: a shock ring around the serval -------------------------------------------

#define RING_FRAMES 14
#define RING_ART 31 // the ring's radius in its 64 x 64 art
static int ring_timer, ring_radius;
static FIXED ring_x, ring_y;

static void pounce_update(const ProwlWeapon* w) {
    if (ring_timer > 0)
        ring_timer--;
    if (--cool[PROWL_POUNCE] > 0)
        return;
    cool[PROWL_POUNCE] = w->cooldown;
    ring_timer = RING_FRAMES;
    ring_radius = w->size;
    ring_x = player_x();
    ring_y = player_y();
    foes_hit_circle(ring_x, ring_y, ring_radius, w->damage, w->count);
    shake_screen(6);
    psg_play(SND_POUNCE);
}

static void pounce_draw(void) {
    if (ring_timer == 0)
        return;
    // The ring grows to its radius. One picture at any size: sprite scaling,
    // up to twice the art's size, which is all the hardware's box holds.
    int r = ring_radius * (RING_FRAMES + 4 - ring_timer) / (RING_FRAMES + 3);
    FIXED scale = int_min(FX(r) / RING_ART, FX(2));
    sprite_draw_ex(SPR_RING, 0, fx_to_int(ring_x) - camera_x() - 32,
                   fx_to_int(ring_y) - camera_y() - 32, 0, scale, scale, SPRITE_BLEND);
}

// --- All of them ------------------------------------------------------------------------

void weapons_reset(void) {
    for (int w = 0; w < PROWL_WEAPONS; w++)
        cool[w] = 40;
    claw_timer = ring_timer = strikes_left = 0;
    for (int b = 0; b < BEAMS; b++)
        beams[b].timer = 0;
}

void weapons_update(void) {
    static void (*const update[PROWL_WEAPONS])(const ProwlWeapon*) = {
        [PROWL_CLAWS] = claws_update,         [PROWL_THORNS] = thorns_update,
        [PROWL_FIREFLIES] = fireflies_update, [PROWL_MOONBEAM] = moonbeam_update,
        [PROWL_POUNCE] = pounce_update,
    };
    for (int w = 0; w < PROWL_WEAPONS; w++)
        if (upgrades[w])
            update[w](prowl_weapon(w, upgrades[w]));
}

void weapons_draw(void) {
    int x = fx_to_int(player_x()) - camera_x(), y = fx_to_int(player_y()) - camera_y();
    if (upgrades[PROWL_CLAWS])
        claws_draw(x, y);
    if (upgrades[PROWL_FIREFLIES])
        fireflies_draw(prowl_weapon(PROWL_FIREFLIES, upgrades[PROWL_FIREFLIES]), x, y);
    moonbeam_draw();
    pounce_draw();
}
