// survivors: Night Prowl's numbers (examples/survivors/prowl_rules.c),
// natively: the upgrades, the experience curve, the offers of a level-up, the
// foes, the night's waves and events, the records.

#include "test.h"

#include "../examples/survivors/prowl_rules.h"

static void test_weapons_grow(void) {
    // No level of a weapon is weaker than the one before: damage a second
    // (damage x count / cooldown) never falls, and nothing is zero.
    for (int w = 0; w < PROWL_WEAPONS; w++) {
        int before = 0;
        for (int level = 1; level <= PROWL_MAX_LEVEL; level++) {
            const ProwlWeapon* p = prowl_weapon(w, level);
            CHECK(p->damage > 0 && p->cooldown > 0 && p->count > 0 && p->size > 0);
            int rate = p->damage * (w == PROWL_POUNCE ? 1 : p->count) * 1000 / p->cooldown;
            CHECK(rate >= before);
            before = rate;
        }
    }
    // Out of range asks get an answer in range.
    CHECK(prowl_weapon(PROWL_CLAWS, 0) == prowl_weapon(PROWL_CLAWS, 1));
    CHECK(prowl_weapon(PROWL_CLAWS, 99) == prowl_weapon(PROWL_CLAWS, PROWL_MAX_LEVEL));
    CHECK(prowl_weapon(-1, 1) == prowl_weapon(PROWL_CLAWS, 1));
    CHECK(prowl_weapon(PROWL_PAWS, 1) == prowl_weapon(PROWL_CLAWS, 1));
}

static void test_boons(void) {
    for (int level = 0; level < PROWL_MAX_LEVEL; level++) {
        CHECK(prowl_speed(level + 1) > prowl_speed(level));
        CHECK(prowl_reach(level + 1) > prowl_reach(level));
        CHECK(prowl_max_hp(level + 1) == prowl_max_hp(level) + 20);
    }
    CHECK(prowl_max_hp(0) == 100);
    CHECK(prowl_speed(99) == prowl_speed(PROWL_MAX_LEVEL) && prowl_speed(-3) == prowl_speed(0));
    // Fur takes a point off a bite a level, and a bite always hurts.
    CHECK(prowl_hurt(10, 0) == 10 && prowl_hurt(10, 3) == 7);
    CHECK(prowl_hurt(4, 5) == 1 && prowl_hurt(0, 0) == 1);
    // The serval outruns every foe that walks; the bats outfly it.
    for (int kind = 0; kind < PROWL_FOE_KINDS; kind++)
        CHECK((prowl_foe(kind)->speed < prowl_speed(0)) == (kind != PROWL_BAT));
}

static void test_xp_curve(void) {
    CHECK(prowl_xp_need(1) == 9);
    CHECK(prowl_xp_need(0) == prowl_xp_need(1) && prowl_xp_need(-5) == prowl_xp_need(1));
    for (int level = 1; level < 100; level++)
        CHECK(prowl_xp_need(level + 1) > prowl_xp_need(level));
    CHECK(prowl_glimmer_tier(1) == 0 && prowl_glimmer_tier(4) == 0);
    CHECK(prowl_glimmer_tier(5) == 1 && prowl_glimmer_tier(19) == 1);
    CHECK(prowl_glimmer_tier(20) == 2 && prowl_glimmer_tier(60000) == 2);
}

static void test_offers(void) {
    u8 levels[PROWL_UPGRADES] = {[PROWL_CLAWS] = 1};
    u32 seen = 0;
    for (u32 roll = 0; roll < 500; roll++) {
        u8 out[3] = {99, 99, 99};
        CHECK(prowl_offer(levels, roll * 2654435761u, out) == 3);
        for (int i = 0; i < 3; i++) {
            CHECK(out[i] < PROWL_UPGRADES);
            seen |= 1u << out[i];
        }
        CHECK(out[0] != out[1] && out[0] != out[2] && out[1] != out[2]);
    }
    CHECK(seen == (1u << PROWL_UPGRADES) - 1); // every upgrade comes up

    // A full upgrade is never offered.
    levels[PROWL_THORNS] = levels[PROWL_FUR] = PROWL_MAX_LEVEL;
    for (u32 roll = 0; roll < 200; roll++) {
        u8 out[3];
        CHECK(prowl_offer(levels, roll * 40503u, out) == 3);
        for (int i = 0; i < 3; i++)
            CHECK(out[i] != PROWL_THORNS && out[i] != PROWL_FUR);
    }

    // Fewer than three left: just those; none left: a fish.
    for (int u = 0; u < PROWL_UPGRADES; u++)
        levels[u] = PROWL_MAX_LEVEL;
    levels[PROWL_EARS] = 2;
    levels[PROWL_POUNCE] = 0;
    for (u32 roll = 0; roll < 50; roll++) {
        u8 out[3] = {99, 99, 99};
        CHECK(prowl_offer(levels, roll, out) == 2);
        CHECK((out[0] == PROWL_EARS && out[1] == PROWL_POUNCE) ||
              (out[0] == PROWL_POUNCE && out[1] == PROWL_EARS));
        CHECK(out[2] == 99);
    }
    levels[PROWL_EARS] = levels[PROWL_POUNCE] = PROWL_MAX_LEVEL;
    u8 out[3] = {99, 99, 99};
    CHECK(prowl_offer(levels, 12345, out) == 1);
    CHECK(out[0] == PROWL_FISH && out[1] == 99);
}

static void test_foes(void) {
    for (int kind = 0; kind < PROWL_FOE_KINDS; kind++) {
        const ProwlFoe* f = prowl_foe(kind);
        CHECK(f->hp > 0 && f->damage > 0 && f->xp > 0 && f->speed > 0);
    }
    CHECK(prowl_foe(-1) == prowl_foe(PROWL_MOUSE) && prowl_foe(99) == prowl_foe(PROWL_MOUSE));
    // Ordinary foes toughen by a tenth a minute; the giants are as they are.
    CHECK(prowl_foe_hp(PROWL_SNAKE, 0) == prowl_foe(PROWL_SNAKE)->hp);
    CHECK(prowl_foe_hp(PROWL_SNAKE, 59) == prowl_foe(PROWL_SNAKE)->hp);
    CHECK(prowl_foe_hp(PROWL_SCORPION, 300) == prowl_foe(PROWL_SCORPION)->hp * 3 / 2);
    CHECK(prowl_foe_hp(PROWL_SCORPION, 9999) == prowl_foe_hp(PROWL_SCORPION, PROWL_NIGHT));
    CHECK(prowl_foe_hp(PROWL_MOUSE, -10) == prowl_foe(PROWL_MOUSE)->hp);
    CHECK(prowl_foe_hp(PROWL_GIANT_RAT, 300) == prowl_foe(PROWL_GIANT_RAT)->hp);
    // The first claws beat a first mouse in one swipe.
    CHECK(prowl_weapon(PROWL_CLAWS, 1)->damage >= prowl_foe_hp(PROWL_MOUSE, 0));
}

static void test_waves(void) {
    int before = 0;
    for (int s = 0; s < PROWL_NIGHT; s += PROWL_WAVE_SECONDS) {
        const ProwlWave* w = prowl_wave(s);
        CHECK(w == prowl_wave(s + PROWL_WAVE_SECONDS - 1));
        CHECK(w->target >= before && w->target <= PROWL_MAX_FOES && w->interval > 0);
        before = w->target;
        CHECK(w->weight[PROWL_BAT] == 0); // bats come only in flocks
        // A pick is a kind the wave has, and every kind it has is picked.
        u32 seen = 0, want = 0;
        for (int k = 0; k < PROWL_FOES; k++)
            want |= w->weight[k] ? 1u << k : 0;
        for (u32 roll = 0; roll < 400; roll++) {
            int kind = prowl_wave_pick(w, roll * 2654435761u);
            CHECK(kind >= 0 && kind < PROWL_FOES && w->weight[kind] > 0);
            seen |= 1u << kind;
        }
        CHECK(seen == want);
    }
    CHECK(prowl_wave(-1) == prowl_wave(0));
    CHECK(prowl_wave(PROWL_NIGHT + 100) == prowl_wave(PROWL_NIGHT - 1));
    ProwlWave empty = {0};
    CHECK(prowl_wave_pick(&empty, 77) == PROWL_MOUSE);
}

static void test_events(void) {
    int count[PROWL_EVENT_DAWN + 1] = {0};
    for (int s = 0; s <= PROWL_NIGHT + 60; s++)
        count[prowl_event(s)]++;
    CHECK(count[PROWL_EVENT_BATS] == 6 && count[PROWL_EVENT_RING] == 2);
    CHECK(count[PROWL_EVENT_GIANT_RAT] == 1 && count[PROWL_EVENT_GIANT_SCORPION] == 1);
    CHECK(count[PROWL_EVENT_DAWN] == 1);
    CHECK(prowl_event(120) == PROWL_EVENT_GIANT_RAT);
    CHECK(prowl_event(240) == PROWL_EVENT_GIANT_SCORPION);
    CHECK(prowl_event(PROWL_NIGHT) == PROWL_EVENT_DAWN);
    CHECK(prowl_event(0) == PROWL_EVENT_NONE && prowl_event(-1) == PROWL_EVENT_NONE);
}

static void test_records(void) {
    ProwlRecords r = {0};
    CHECK(sizeof r == 8); // what the save holds
    CHECK(prowl_records_add(&r, 100, 50, 6, false));
    CHECK(r.seconds == 100 && r.kills == 50 && r.level == 6 && r.dawns == 0 && r.nights == 1);
    CHECK(!prowl_records_add(&r, 100, 50, 6, false)); // equal is no record
    CHECK(!prowl_records_add(&r, 30, 10, 2, false));
    CHECK(r.seconds == 100 && r.kills == 50 && r.level == 6 && r.nights == 3);
    CHECK(prowl_records_add(&r, 90, 51, 5, false)); // one of the three is enough
    CHECK(r.seconds == 100 && r.kills == 51 && r.level == 6);
    CHECK(prowl_records_add(&r, PROWL_NIGHT + 40, 100000, 999, true)); // clamped
    CHECK(r.seconds == PROWL_NIGHT && r.kills == 65535 && r.level == 255 && r.dawns == 1);
    CHECK(!prowl_records_add(&r, PROWL_NIGHT, 5, 5, true)); // a dawn alone is not a best
    CHECK(r.dawns == 2 && r.nights == 6);
    r.dawns = 255;
    r.nights = 65535;
    prowl_records_add(&r, 1, 1, 1, true);
    CHECK(r.dawns == 255 && r.nights == 65535); // they stop rather than wrap
}

TEST_SUITE(survivors_tests, "survivors", {"survivors_weapons_grow", test_weapons_grow},
           {"survivors_boons", test_boons}, {"survivors_xp_curve", test_xp_curve},
           {"survivors_offers", test_offers}, {"survivors_foes", test_foes},
           {"survivors_waves", test_waves}, {"survivors_events", test_events},
           {"survivors_records", test_records});
