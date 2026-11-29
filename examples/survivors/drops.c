// What a beaten foe leaves: a glimmer (experience), now and then a fish or a
// sprig of catnip, and a puff where it stood.

#include "game.h"

#define COLLECT FX(8)       // a glimmer this close to the serval is taken
#define PICKUP_REACH FX(12) // a fish or catnip, likewise
#define PICKUP_FRAMES 1200  // a pickup lies for 20 seconds, blinking through the last 3
#define PICKUP_BLINK 180

static bool catnip; // every glimmer has been called in

void drops_reset(void) {
    catnip = false;
}

// A glimmer's frame: two for each size, which it twinkles between, each
// glimmer in its own time.
static u8 glimmer_frame(u32 i) {
    return (u8)(2 * prowl_glimmer_tier(timer[i]) + (frame_count() / 12 + i) % 4 / 3);
}

static void set_worth(u32 i, int worth) {
    timer[i] = (u16)int_min(worth, 65535);
    spr_frame[i] = glimmer_frame(i);
}

void drop_glimmer(FIXED x, FIXED y, int worth) {
    if (glimmer_count >= MAX_GLIMMERS) {
        // No room for another: one already lying there is worth that much
        // more (and looks it). If it was just taken, the serval gets it now.
        u32 i = glimmer_slots[random_range(0, MAX_GLIMMERS - 1)];
        if (ent_has(i, C_GLIMMER))
            set_worth(i, timer[i] + worth);
        else
            gain_xp(worth);
        return;
    }
    u32 i = spawn(C_GLIMMER, SPR_GLIMMER, 8, 8, x, y, DEPTH_GLIMMER);
    if (i == MAX_ENT) {
        gain_xp(worth);
        return;
    }
    glimmer_count++;
    foe_kind[i] = 0; // lying still
    set_worth(i, worth);
}

void drop_pickup(FIXED x, FIXED y, int kind) {
    if (pickup_count >= MAX_PICKUPS)
        return;
    u32 i =
        spawn(C_PICKUP, kind == PICKUP_FISH ? SPR_FISH : SPR_CATNIP, 12, 12, x, y, DEPTH_PICKUP);
    if (i == MAX_ENT)
        return;
    pickup_count++;
    foe_kind[i] = (u8)kind;
    timer[i] = PICKUP_FRAMES;
}

void puff(FIXED x, FIXED y) {
    if (fx_count >= MAX_FX)
        return;
    u32 i = spawn(C_FX | C_ANIM, SPR_PUFF, 8, 8, x, y, DEPTH_FX);
    if (i == MAX_ENT)
        return;
    fx_count++;
    timer[i] = PUFF_FRAMES;
}

void drops_update(void) {
    FIXED px = player_x(), py = player_y();
    int reach = prowl_reach(upgrades[PROWL_EARS]);
    bool any_flying = false;

    for (int n = 0; n < glimmer_count; n++) {
        u32 i = glimmer_slots[n];
        if (!ent_has(i, C_GLIMMER))
            continue;
        FIXED dx = px - center_x(i), dy = py - center_y(i);
        spr_frame[i] = glimmer_frame(i);
        if (!foe_kind[i]) {
            int x = fx_to_int(dx), y = fx_to_int(dy);
            if (!catnip &&
                (int_abs(x) > reach || int_abs(y) > reach || x * x + y * y > reach * reach))
                continue;
            foe_kind[i] = 1; // heard: it flies to the serval from now on
        }
        any_flying = true;
        if (dx > -COLLECT && dx < COLLECT && dy > -COLLECT && dy < COLLECT) {
            gain_xp(timer[i]);
            psg_play(SND_GLIMMER);
            entity_destroy(entity_at(i));
            continue;
        }
        // A fifth of the way each frame: fast from afar, and always faster
        // than the serval runs.
        pos_x[i] += dx / 5;
        pos_y[i] += dy / 5;
    }
    if (!any_flying)
        catnip = false;

    for (int n = 0; n < pickup_count; n++) {
        u32 i = pickup_slots[n];
        if (!ent_has(i, C_PICKUP))
            continue;
        FIXED dx = px - center_x(i), dy = py - center_y(i);
        if (dx > -PICKUP_REACH && dx < PICKUP_REACH && dy > -PICKUP_REACH && dy < PICKUP_REACH) {
            if (foe_kind[i] == PICKUP_FISH) {
                player_heal(PROWL_FISH_HEAL);
                psg_play(SND_FISH);
            } else {
                catnip = true; // every glimmer in the grass comes running
                psg_play(SND_CATNIP);
            }
            entity_destroy(entity_at(i));
            continue;
        }
        if (--timer[i] == 0) {
            entity_destroy(entity_at(i));
        } else if (timer[i] < PICKUP_BLINK) {
            if (timer[i] / 4 % 2)
                spr_flags[i] |= SPRITE_HIDDEN;
            else
                spr_flags[i] &= (u16)~SPRITE_HIDDEN;
        }
    }

    for (int n = 0; n < fx_count; n++) {
        u32 i = fx_slots[n];
        if (ent_has(i, C_FX) && --timer[i] == 0)
            entity_destroy(entity_at(i));
    }
}
