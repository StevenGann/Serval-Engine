#ifndef PROWL_RULES_H
#define PROWL_RULES_H

// Night Prowl's numbers, portable C (no hardware; tested on the host in
// tests/survivors_tests.c): what each upgrade does at each level, the choice
// offered at a level-up, the experience a level takes, the foes and how the
// night sends them, and the records.
//
// The night lasts PROWL_NIGHT seconds. Time is whole seconds here: the game
// counts frames and asks once a second.

#include <serval/fixed.h>
#include <serval/platform.h>

#define PROWL_NIGHT 360 // seconds from dusk to dawn

// --- Upgrades ------------------------------------------------------------------
//
// Five weapons, which all fire by themselves, and three boons. Each has
// PROWL_MAX_LEVEL levels; level 0 is "not owned". The serval starts with
// PROWL_CLAWS at level 1.

enum {
    PROWL_CLAWS,     // a swipe beside the serval, on the side it faces
    PROWL_THORNS,    // acacia thorns thrown at the nearest foe
    PROWL_FIREFLIES, // fireflies circling the serval
    PROWL_MOONBEAM,  // moonlight striking foes at random
    PROWL_POUNCE,    // a pounce on the spot: a shock ring that throws foes back
    PROWL_WEAPONS,
    PROWL_PAWS = PROWL_WEAPONS, // swift paws: speed
    PROWL_EARS,                 // keen ears: glimmers come from further away
    PROWL_FUR,                  // thick fur: more health, softer bites
    PROWL_UPGRADES,
    // Offered alone once everything is at its last level: a fish, which heals.
    PROWL_FISH = PROWL_UPGRADES,
};
#define PROWL_MAX_LEVEL 5

// A weapon at one level. `count` and `size` mean, by weapon:
//   PROWL_CLAWS      count: sides swiped (1, or 2: behind too); size: reach in pixels
//   PROWL_THORNS     count: thorns a volley; size: foes one thorn goes through
//   PROWL_FIREFLIES  count: fireflies; size: the circle's radius (cooldown: frames
//                    before the same foe is burnt again)
//   PROWL_MOONBEAM   count: strikes a volley; size: a strike's radius
//   PROWL_POUNCE     count: pixels foes are thrown back; size: the ring's radius
typedef struct {
    u8 damage;
    u8 cooldown; // frames between uses
    u8 count;
    u8 size;
} ProwlWeapon;

// The weapon `upgrade` (0 to PROWL_WEAPONS - 1) at `level` (1 to
// PROWL_MAX_LEVEL; other levels are limited to that range).
const ProwlWeapon* prowl_weapon(int upgrade, int level);

// The boons, by level (0 to PROWL_MAX_LEVEL).
FIXED prowl_speed(int paws);         // the serval's speed, pixels a frame
int prowl_reach(int ears);           // how near a glimmer must be to fly to the serval, pixels
int prowl_max_hp(int fur);           // full health
int prowl_hurt(int damage, int fur); // what a bite of `damage` takes: at least 1
#define PROWL_FISH_HEAL 30

// Experience to go from `level` (1 and up) to the next.
int prowl_xp_need(int level);

// The upgrades to choose from at a level-up: up to three different ones that
// are not at their last level yet, picked by `roll` (any number: the same
// levels and roll give the same offer), into `out`. Returns how many: 3, fewer
// when fewer are left, or 1 with out[0] = PROWL_FISH when none is.
int prowl_offer(const u8 levels[PROWL_UPGRADES], u32 roll, u8 out[3]);

// --- Foes ------------------------------------------------------------------------

enum {
    PROWL_MOUSE,    // weak, and many
    PROWL_BEETLE,   // slow, armoured
    PROWL_BAT,      // fast, in flocks that fly straight across
    PROWL_SNAKE,    // quick and tough
    PROWL_SCORPION, // slow, very tough, a hard sting
    PROWL_FOES,     // the kinds a wave mixes (bats come only in flocks)
    // The two giants: a foe drawn twice the size.
    PROWL_GIANT_RAT = PROWL_FOES,
    PROWL_GIANT_SCORPION,
    PROWL_FOE_KINDS,
};

typedef struct {
    s16 hp;
    u8 damage; // a bite
    u8 xp;     // the glimmer it leaves
    u16 speed; // 256ths of a pixel a frame
} ProwlFoe;

const ProwlFoe* prowl_foe(int kind);

// A foe's health when it appears `seconds` into the night: its kind's, a
// tenth more for every minute gone (the giants' is not scaled).
int prowl_foe_hp(int kind, int seconds);

// How the night sends foes: one wave per PROWL_WAVE_SECONDS.
#define PROWL_WAVE_SECONDS 30
#define PROWL_MAX_FOES 60
typedef struct {
    u8 target;             // foes kept alive (at most PROWL_MAX_FOES)
    u8 interval;           // frames between two spawns while below the target
    u8 weight[PROWL_FOES]; // the mix: a kind's share of the spawns
} ProwlWave;

const ProwlWave* prowl_wave(int seconds);

// The kind of the next foe of a wave, by `roll`: kind k with probability
// weight[k] over the weights' sum.
int prowl_wave_pick(const ProwlWave* wave, u32 roll);

// What else happens when the night reaches `second` (asked once a second).
typedef enum {
    PROWL_EVENT_NONE,
    PROWL_EVENT_BATS,           // a flock of bats crosses the screen
    PROWL_EVENT_RING,           // a ring of mice closes in from every side
    PROWL_EVENT_GIANT_RAT,      // the first giant
    PROWL_EVENT_GIANT_SCORPION, // the second
    PROWL_EVENT_DAWN,           // the night is over
} ProwlEvent;

ProwlEvent prowl_event(int second);

// A glimmer's look by its worth: 0 small (blue), 1 (green), 2 big (gold).
int prowl_glimmer_tier(int xp);

// --- Records ---------------------------------------------------------------------

// The saved bests (8 bytes, no padding: saved as it is).
typedef struct {
    u16 seconds; // the longest night survived, at most PROWL_NIGHT
    u16 kills;   // the most foes beaten in one night
    u8 level;    // the highest level reached
    u8 dawns;    // nights survived to dawn (stops at 255)
    u16 nights;  // nights played (stops at 65535)
} ProwlRecords;

// Counts a finished night into the records. Returns true if it set a best
// (a longer night, more kills or a higher level).
bool prowl_records_add(ProwlRecords* r, int seconds, int kills, int level, bool dawn);

#endif // PROWL_RULES_H
