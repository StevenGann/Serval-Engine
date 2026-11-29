// Sound effects and the night's tune, on the tone generators (audio.h).
//
// The tune plays on square 2 (the melody), the wave channel (the bass) and
// noise (a soft tick), and leaves square 1 to the effects that have a pitch,
// so a glimmer's chime never interrupts the melody. The weapons and the hits
// are noise and take the tick's channel for a moment. A horde makes the same
// few sounds very often, so priorities keep the rare ones whole:
//   0  a hit, a glimmer: renewed all the time, cut by anything
//   1  a weapon firing, a foe beaten
//   2  a bite, a fish, catnip, the menu
//   3  a level-up, a giant, a flock, the night's end

#include "game.h"

// Note frequencies in Hz, for effects (the song uses PSG_* note numbers).
#define E4 330
#define G4 392
#define A4 440
#define C5 523
#define D5 587
#define E5 659
#define G5 784
#define A5 880
#define C6 1047
#define E6 1319
#define G6 1568
#define C7 2093

static const u16 level_notes[] = {C5, E5, G5, C6, E6, G6};
static const u16 fish_notes[] = {G5, C6, E6};
static const u16 catnip_notes[] = {E5, A5, E6, A5, E6, C7};
static const u16 giant_notes[] = {A4, 0, A4, 0, E4, E4};
static const u16 flock_notes[] = {E6, C6, E6, C6, E6, C6};
static const u16 start_notes[] = {A4, E5, A5};
static const u16 lose_notes[] = {A4, G4, E4, 0, E4 / 2, E4 / 2};
static const u16 dawn_notes[] = {C5, E5, G5, C6, 0, G5, C6, E6, E6, E6};
static const u16 pick_notes[] = {A5, E6};

static const PsgSound sounds[SOUND_COUNT] = {
    [SND_SWIPE] = {.channel = PSG_NOISE,
                   .frequency = 9000,
                   .frames = 5,
                   .volume = 9,
                   .fade = -1,
                   .priority = 1},
    [SND_THORN] = {.channel = PSG_NOISE,
                   .frequency = 14000,
                   .frames = 3,
                   .volume = 7,
                   .fade = -1,
                   .priority = 1},
    [SND_BEAM] = {.frequency = 1760,
                  .frames = 10,
                  .duty = PSG_DUTY_12,
                  .volume = 10,
                  .fade = -1,
                  .slide = -2,
                  .slide_size = 3,
                  .priority = 1},
    [SND_POUNCE] =
        {.channel = PSG_NOISE, .frequency = 900, .volume = 13, .fade = -3, .priority = 1},
    [SND_HIT] = {.channel = PSG_NOISE, .frequency = 6000, .frames = 2, .volume = 6, .fade = -1},
    [SND_KILL] = {.channel = PSG_NOISE, .frequency = 3000, .volume = 10, .fade = -1, .priority = 1},
    [SND_GLIMMER] = {.frequency = 1568, .frames = 3, .duty = PSG_DUTY_25, .volume = 7, .fade = -1},
    [SND_LEVEL] = {.duty = PSG_DUTY_25,
                   .frames = 4,
                   .notes = level_notes,
                   .note_count = 6,
                   .volume = 12,
                   .priority = 3},
    [SND_HURT] = {.frequency = 220,
                  .frames = 10,
                  .duty = PSG_DUTY_50,
                  .volume = 13,
                  .fade = -2,
                  .slide = -3,
                  .slide_size = 4,
                  .priority = 2},
    [SND_FISH] = {.duty = PSG_DUTY_25,
                  .frames = 5,
                  .notes = fish_notes,
                  .note_count = 3,
                  .volume = 11,
                  .priority = 2},
    [SND_CATNIP] = {.duty = PSG_DUTY_12,
                    .frames = 3,
                    .notes = catnip_notes,
                    .note_count = 6,
                    .volume = 11,
                    .priority = 2},
    [SND_GIANT] = {.duty = PSG_DUTY_50,
                   .frames = 9,
                   .notes = giant_notes,
                   .note_count = 6,
                   .volume = 14,
                   .priority = 3},
    [SND_FLOCK] = {.duty = PSG_DUTY_12,
                   .frames = 3,
                   .notes = flock_notes,
                   .note_count = 6,
                   .volume = 10,
                   .priority = 3},
    [SND_MOVE] = {.frequency = 880, .frames = 3, .duty = PSG_DUTY_25, .volume = 8, .priority = 2},
    [SND_PICK] = {.duty = PSG_DUTY_25,
                  .frames = 4,
                  .notes = pick_notes,
                  .note_count = 2,
                  .volume = 11,
                  .priority = 2},
    [SND_PAUSE] = {.frequency = 660, .frames = 6, .duty = PSG_DUTY_50, .volume = 9, .priority = 3},
    [SND_START] = {.duty = PSG_DUTY_25,
                   .frames = 6,
                   .notes = start_notes,
                   .note_count = 3,
                   .volume = 12,
                   .priority = 3},
    [SND_LOSE] = {.duty = PSG_DUTY_50,
                  .frames = 12,
                  .notes = lose_notes,
                  .note_count = 6,
                  .volume = 12,
                  .priority = 3},
    [SND_DAWN] = {.duty = PSG_DUTY_25,
                  .frames = 8,
                  .notes = dawn_notes,
                  .note_count = 10,
                  .volume = 12,
                  .priority = 3},
};

#define S(id) [id] = &sounds[id]
const PsgSound* const sound_table[SOUND_COUNT] = {
    S(SND_SWIPE),  S(SND_THORN),   S(SND_BEAM),  S(SND_POUNCE), S(SND_HIT),
    S(SND_KILL),   S(SND_GLIMMER), S(SND_LEVEL), S(SND_HURT),   S(SND_FISH),
    S(SND_CATNIP), S(SND_GIANT),   S(SND_FLOCK), S(SND_MOVE),   S(SND_PICK),
    S(SND_PAUSE),  S(SND_START),   S(SND_LOSE),  S(SND_DAWN),
};
#undef S

// --- "Long Grass" -------------------------------------------------------------------
//
// A minor, eight bars: A minor, A minor, F, G, A minor, A minor, F, E. A
// tick is a sixteenth note.

static const PsgNote melody[] = {
    {PSG_A4, 4}, {PSG_C5, 2},   {PSG_E5, 2}, {PSG_D5, 4},   {PSG_C5, 4},   // A minor
    {PSG_A4, 6}, {PSG_REST, 2}, {PSG_E4, 2}, {PSG_A4, 2},   {PSG_C5, 4},   //
    {PSG_A4, 4}, {PSG_C5, 2},   {PSG_F5, 2}, {PSG_E5, 4},   {PSG_C5, 4},   // F
    {PSG_D5, 6}, {PSG_REST, 2}, {PSG_B4, 2}, {PSG_D5, 2},   {PSG_G5, 4},   // G
    {PSG_E5, 4}, {PSG_A5, 2},   {PSG_G5, 2}, {PSG_E5, 4},   {PSG_C5, 4},   // A minor
    {PSG_D5, 2}, {PSG_E5, 2},   {PSG_C5, 2}, {PSG_A4, 2},   {PSG_REST, 4}, //
    {PSG_A4, 2}, {PSG_B4, 2},                                              //
    {PSG_C5, 6}, {PSG_A4, 2},   {PSG_F4, 4}, {PSG_A4, 4},                  // F
    {PSG_B4, 4}, {PSG_GS4, 4},  {PSG_E4, 4}, {PSG_REST, 4},                // E
};

// The bass walks in eighths: the root, its octave, the fifth.
#define BASS(root, fifth)                                                                          \
    {root, 2}, {root, 2}, {(root) + 12, 2}, {root, 2}, {root, 2}, {root, 2}, {(root) + 12, 2}, {   \
        fifth, 2                                                                                   \
    }
static const PsgNote bass[] = {
    BASS(PSG_A2, PSG_E3), BASS(PSG_A2, PSG_E3), BASS(PSG_F2, PSG_C3), BASS(PSG_G2, PSG_D3),
    BASS(PSG_A2, PSG_E3), BASS(PSG_A2, PSG_E3), BASS(PSG_F2, PSG_C3), BASS(PSG_E2, PSG_B2),
};

// A low thud on the beat and a tick off it.
static const PsgNote tick[] = {
    {PSG_C3, 2}, {PSG_REST, 2}, {PSG_C7, 2}, {PSG_REST, 2},
    {PSG_C7, 2}, {PSG_REST, 2}, {PSG_C7, 2}, {PSG_C7, 2},
};

#define COUNT(a) (sizeof(a) / sizeof(a)[0])
static const PsgTrack tracks[] = {
    {.channel = PSG_SQUARE2,
     .duty = PSG_DUTY_25,
     .volume = 9,
     .fade = -5,
     .notes = melody,
     .note_count = COUNT(melody)},
    {.channel = PSG_WAVE, .volume = 12, .notes = bass, .note_count = COUNT(bass)},
    {.channel = PSG_NOISE, .volume = 5, .fade = -1, .notes = tick, .note_count = COUNT(tick)},
};

const PsgSong night_song = {.tempo = 126, .tracks = tracks, .track_count = COUNT(tracks)};
