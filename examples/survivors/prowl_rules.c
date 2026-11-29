// Night Prowl's numbers (prowl_rules.h): tables and small pure functions,
// portable C tested on the host (tests/survivors_tests.c).

#include "prowl_rules.h"

// --- Upgrades ------------------------------------------------------------------

// {damage, cooldown, count, size} per level; prowl_rules.h says what count
// and size are for each weapon.
static const ProwlWeapon weapons[PROWL_WEAPONS][PROWL_MAX_LEVEL] = {
    [PROWL_CLAWS] =
        {{5, 60, 1, 32}, {8, 60, 1, 32}, {8, 55, 2, 32}, {11, 45, 2, 32}, {15, 40, 2, 48}},
    [PROWL_THORNS] = {{4, 70, 1, 1}, {4, 70, 2, 1}, {6, 65, 2, 2}, {6, 60, 3, 2}, {9, 50, 4, 3}},
    [PROWL_FIREFLIES] =
        {{3, 30, 1, 26}, {3, 30, 2, 26}, {4, 26, 3, 28}, {5, 24, 4, 32}, {7, 20, 5, 34}},
    [PROWL_MOONBEAM] =
        {{12, 150, 1, 14}, {12, 150, 2, 14}, {18, 130, 2, 16}, {18, 130, 3, 18}, {26, 110, 4, 20}},
    [PROWL_POUNCE] =
        {{4, 200, 10, 36}, {6, 200, 12, 44}, {6, 160, 12, 44}, {9, 160, 14, 54}, {13, 130, 16, 62}},
};

static int level_in_range(int level) {
    return level < 1 ? 1 : level > PROWL_MAX_LEVEL ? PROWL_MAX_LEVEL : level;
}

const ProwlWeapon* prowl_weapon(int upgrade, int level) {
    if (upgrade < 0 || upgrade >= PROWL_WEAPONS)
        upgrade = PROWL_CLAWS;
    return &weapons[upgrade][level_in_range(level) - 1];
}

static int boon_in_range(int level) {
    return level < 0 ? 0 : level > PROWL_MAX_LEVEL ? PROWL_MAX_LEVEL : level;
}

FIXED prowl_speed(int paws) {
    return 300 + 24 * boon_in_range(paws); // 1.17 pixels a frame, 8% more a level
}

int prowl_reach(int ears) {
    return 20 + 10 * boon_in_range(ears);
}

int prowl_max_hp(int fur) {
    return 100 + 20 * boon_in_range(fur);
}

int prowl_hurt(int damage, int fur) {
    int left = damage - boon_in_range(fur);
    return left < 1 ? 1 : left;
}

int prowl_xp_need(int level) {
    if (level < 1)
        level = 1;
    return 5 + 4 * level + level / 2;
}

int prowl_offer(const u8 levels[PROWL_UPGRADES], u32 roll, u8 out[3]) {
    u8 open[PROWL_UPGRADES];
    int count = 0;
    for (int u = 0; u < PROWL_UPGRADES; u++)
        if (levels[u] < PROWL_MAX_LEVEL)
            open[count++] = (u8)u;
    if (count == 0) {
        out[0] = PROWL_FISH;
        return 1;
    }
    // The first three of a shuffle of the open ones, each step with a number
    // of its own drawn from the roll.
    int offered = count < 3 ? count : 3;
    for (int i = 0; i < offered; i++) {
        roll = roll * 1664525u + 1013904223u;
        int j = i + (int)((roll >> 16) % (u32)(count - i));
        u8 t = open[i];
        open[i] = open[j];
        open[j] = t;
        out[i] = open[i];
    }
    return offered;
}

// --- Foes ------------------------------------------------------------------------

static const ProwlFoe foes[PROWL_FOE_KINDS] = {
    [PROWL_MOUSE] = {.hp = 4, .damage = 4, .xp = 1, .speed = 120},
    [PROWL_BEETLE] = {.hp = 12, .damage = 8, .xp = 2, .speed = 80},
    [PROWL_BAT] = {.hp = 6, .damage = 6, .xp = 2, .speed = 330},
    [PROWL_SNAKE] = {.hp = 22, .damage = 10, .xp = 4, .speed = 150},
    [PROWL_SCORPION] = {.hp = 48, .damage = 15, .xp = 8, .speed = 100},
    [PROWL_GIANT_RAT] = {.hp = 320, .damage = 18, .xp = 40, .speed = 140},
    [PROWL_GIANT_SCORPION] = {.hp = 700, .damage = 24, .xp = 80, .speed = 125},
};

const ProwlFoe* prowl_foe(int kind) {
    if (kind < 0 || kind >= PROWL_FOE_KINDS)
        kind = PROWL_MOUSE;
    return &foes[kind];
}

int prowl_foe_hp(int kind, int seconds) {
    const ProwlFoe* f = prowl_foe(kind);
    if (kind >= PROWL_FOES)
        return f->hp;
    if (seconds < 0)
        seconds = 0;
    if (seconds > PROWL_NIGHT)
        seconds = PROWL_NIGHT;
    return f->hp + f->hp * (seconds / 60) / 10;
}

// The night in twelve waves: more foes, sooner, and tougher kinds.
//                target interval  mouse beetle bat snake scorpion
static const ProwlWave waves[PROWL_NIGHT / PROWL_WAVE_SECONDS] = {
    {10, 50, {1, 0, 0, 0, 0}}, // 0:00
    {16, 40, {4, 1, 0, 0, 0}}, // 0:30
    {22, 32, {3, 2, 0, 0, 0}}, // 1:00
    {28, 26, {3, 3, 0, 0, 0}}, // 1:30
    {32, 24, {4, 3, 0, 1, 0}}, // 2:00, with the giant rat
    {38, 20, {3, 3, 0, 2, 0}}, // 2:30
    {44, 18, {3, 2, 0, 3, 0}}, // 3:00
    {48, 16, {2, 2, 0, 3, 1}}, // 3:30
    {50, 14, {3, 2, 0, 3, 1}}, // 4:00, with the giant scorpion
    {54, 12, {2, 2, 0, 3, 2}}, // 4:30
    {58, 10, {2, 1, 0, 3, 3}}, // 5:00
    {60, 8, {3, 1, 0, 3, 3}},  // 5:30
};

const ProwlWave* prowl_wave(int seconds) {
    int n = (int)(sizeof waves / sizeof waves[0]);
    int w = seconds < 0 ? 0 : seconds / PROWL_WAVE_SECONDS;
    return &waves[w >= n ? n - 1 : w];
}

int prowl_wave_pick(const ProwlWave* wave, u32 roll) {
    u32 sum = 0;
    for (int k = 0; k < PROWL_FOES; k++)
        sum += wave->weight[k];
    if (sum == 0)
        return PROWL_MOUSE;
    u32 r = (roll >> 8) % sum;
    for (int k = 0; k < PROWL_FOES; k++) {
        if (r < wave->weight[k])
            return k;
        r -= wave->weight[k];
    }
    return PROWL_MOUSE;
}

ProwlEvent prowl_event(int second) {
    switch (second) {
    case 75:
    case 165:
    case 220:
    case 270:
    case 315:
    case 345:
        return PROWL_EVENT_BATS;
    case 180:
    case 300:
        return PROWL_EVENT_RING;
    case 120:
        return PROWL_EVENT_GIANT_RAT;
    case 240:
        return PROWL_EVENT_GIANT_SCORPION;
    case PROWL_NIGHT:
        return PROWL_EVENT_DAWN;
    default:
        return PROWL_EVENT_NONE;
    }
}

int prowl_glimmer_tier(int xp) {
    return xp < 5 ? 0 : xp < 20 ? 1 : 2;
}

// --- Records ---------------------------------------------------------------------

bool prowl_records_add(ProwlRecords* r, int seconds, int kills, int level, bool dawn) {
    bool best = false;
    if (seconds > PROWL_NIGHT)
        seconds = PROWL_NIGHT;
    if (kills > 65535)
        kills = 65535;
    if (level > 255)
        level = 255;
    if (seconds > r->seconds) {
        r->seconds = (u16)seconds;
        best = true;
    }
    if (kills > r->kills) {
        r->kills = (u16)kills;
        best = true;
    }
    if (level > r->level) {
        r->level = (u8)level;
        best = true;
    }
    if (dawn && r->dawns < 255)
        r->dawns++;
    if (r->nights < 65535)
        r->nights++;
    return best;
}
