// Graphics: every sprite and background tile, drawn at boot (art_build) into
// EWRAM buffers that sprite_group_load and tileset_load copy to VRAM. The
// animals and the things to pick up are ASCII pictures, one character per
// pixel ('.' is transparent, letters pick palette colors: the keys are by each
// palette). What glows is drawn by distance instead: glimmers, fireflies,
// moonlight, the pounce's ring, the claws' arcs, puffs. The grass is noise
// in soft patches with small pictures on it, the title is blown up from a
// 5 x 7 font and rounded,
// and the experience bar is tiles redrawn as it fills.

#include "game.h"

// --- Palettes ----------------------------------------------------------------

// The sprite palettes are in RAM: PAL_GIANT and PAL_FLASH are made from the
// others at boot.
static u16 palettes[PALETTE_COUNT * 16] SERVAL_EWRAM_BSS;

#define SHADOW COLOR_RGB(10, 24, 30) // color 15 of every animal: its shadow on the grass

static const u16 base_palettes[PALETTE_COUNT][16] = {
    // K outline, O fur, L light fur, S shade, D spots, W white, E eye, N nose,
    // H shadow
    [PAL_SERVAL] = {0, COLOR_RGB(40, 22, 30), COLOR_RGB(226, 156, 70), COLOR_RGB(250, 214, 140),
                    COLOR_RGB(168, 100, 56), COLOR_RGB(70, 36, 34), COLOR_RGB(246, 240, 222),
                    COLOR_RGB(190, 240, 100), COLOR_RGB(230, 120, 130), [15] = SHADOW},
    // K outline; mouse: a G g greys, P pink, W white, R red (eyes); beetle:
    // x B b blues; bat: y U u purples; D dark (the beetle's head); H shadow
    [PAL_FOES] = {0, COLOR_RGB(24, 16, 30), COLOR_RGB(104, 100, 120), COLOR_RGB(150, 146, 160),
                  COLOR_RGB(204, 202, 212), COLOR_RGB(236, 150, 170), COLOR_RGB(250, 250, 250),
                  COLOR_RGB(255, 60, 50), COLOR_RGB(28, 70, 130), COLOR_RGB(48, 120, 190),
                  COLOR_RGB(140, 210, 245), COLOR_RGB(84, 44, 124), COLOR_RGB(134, 78, 180),
                  COLOR_RGB(196, 140, 236), COLOR_RGB(60, 50, 70), SHADOW},
    // K outline; snake: z S s greens, Y its belly; R red, W white; scorpion:
    // q C c oranges, D dark (its sting); H shadow
    [PAL_FOES2] = {0, COLOR_RGB(24, 16, 30), COLOR_RGB(44, 110, 50), COLOR_RGB(90, 170, 60),
                   COLOR_RGB(170, 226, 90), COLOR_RGB(236, 226, 140), COLOR_RGB(255, 60, 50),
                   COLOR_RGB(250, 250, 250), COLOR_RGB(160, 70, 30), COLOR_RGB(226, 124, 44),
                   COLOR_RGB(252, 196, 100), COLOR_RGB(70, 40, 50), [15] = SHADOW},
    // 1 outline; glimmers: 2 3 blue, 4 5 green, 6 7 gold, 8 white; fireflies:
    // 9 10 11. Moonlight, 12 13, is added to the grass behind it
    // (SPRITE_BLEND), so its dark colors glow softly. Claws: 14 white, 15
    // their edge.
    [PAL_GLOW] = {0, COLOR_RGB(16, 20, 50), COLOR_RGB(60, 120, 250), COLOR_RGB(160, 210, 255),
                  COLOR_RGB(50, 200, 90), COLOR_RGB(180, 250, 170), COLOR_RGB(250, 180, 40),
                  COLOR_RGB(255, 236, 140), COLOR_RGB(255, 255, 255), COLOR_RGB(110, 150, 40),
                  COLOR_RGB(190, 230, 80), COLOR_RGB(250, 255, 190), COLOR_RGB(30, 40, 70),
                  COLOR_RGB(90, 110, 160), COLOR_RGB(255, 250, 235), COLOR_RGB(250, 190, 110)},
    // K outline, T thorn, t its light side, F fish, f its light, W white,
    // C leaf, c light leaf, R red, P pink, O fur, L light fur, G health,
    // D dark (the bar's empty part), Y yellow
    [PAL_ITEMS] = {0, COLOR_RGB(24, 18, 30), COLOR_RGB(150, 100, 60), COLOR_RGB(230, 200, 150),
                   COLOR_RGB(70, 140, 220), COLOR_RGB(170, 220, 250), COLOR_RGB(250, 250, 250),
                   COLOR_RGB(60, 160, 70), COLOR_RGB(160, 230, 120), COLOR_RGB(230, 50, 60),
                   COLOR_RGB(250, 150, 170), COLOR_RGB(226, 156, 70), COLOR_RGB(250, 214, 140),
                   COLOR_RGB(90, 220, 90), COLOR_RGB(50, 44, 60), COLOR_RGB(255, 230, 90)},
};

// A picture's characters, in the order of its palette's colors ('.' fills
// the colors a palette doesn't use, up to the shadow's 15).
static const char serval_keys[] = ".KOLSDWEN......H";
static const char foe_keys[] = ".KaGgPWRxBbyUuDH";
static const char foe2_keys[] = ".KzSsYRWqCcD...H";
static const char item_keys[] = ".KTtFfWCcRPOLGDY";

// Colors of PAL_GLOW by name.
enum {
    GLOW_OUTLINE = 1,
    GLOW_BLUE,
    GLOW_BLUE_LIGHT,
    GLOW_GREEN,
    GLOW_GREEN_LIGHT,
    GLOW_GOLD,
    GLOW_GOLD_LIGHT,
    GLOW_WHITE,
    GLOW_FLY_DIM,
    GLOW_FLY,
    GLOW_FLY_BRIGHT,
    GLOW_MOON_DIM,
    GLOW_MOON,
    GLOW_CLAW,
    GLOW_CLAW_EDGE,
};
// And of PAL_ITEMS, for the health bar.
enum { ITEM_OUTLINE = 1, ITEM_RED = 9, ITEM_GREEN = 13, ITEM_DARK = 14 };

// --- A canvas to draw on, then cut into tiles --------------------------------

#define CANVAS_MAX (240 * 32)
static u8 canvas[CANVAS_MAX] SERVAL_EWRAM_BSS;
static int canvas_w, canvas_h;

static void canvas_begin(int w, int h) {
    canvas_w = w;
    canvas_h = h;
    for (int i = 0; i < w * h; i++)
        canvas[i] = 0;
}

static void put(int x, int y, int color) {
    if (x >= 0 && x < canvas_w && y >= 0 && y < canvas_h)
        canvas[y * canvas_w + x] = (u8)color;
}

static int at(int x, int y) {
    return x >= 0 && x < canvas_w && y >= 0 && y < canvas_h ? canvas[y * canvas_w + x] : 0;
}

// The color index of picture character c in `keys` (0 if it isn't there).
static int key(const char* keys, char c) {
    for (int k = 0; keys[k]; k++)
        if (keys[k] == c)
            return k;
    return 0;
}

// Draws `count` rows of a picture at (x, y).
static void draw(const char* const* rows, int count, int x, int y, const char* keys) {
    for (int py = 0; py < count; py++)
        for (int px = 0; rows[py][px]; px++) {
            int c = key(keys, rows[py][px]);
            if (c)
                put(x + px, y + py, c);
        }
}

// Cuts the canvas into 4bpp tiles at `out`, row by row (as a sprite's frame
// and a metatile's four tiles are laid out). Returns the end.
static u32* canvas_pack(u32* out) {
    for (int ty = 0; ty < canvas_h / 8; ty++)
        for (int tx = 0; tx < canvas_w / 8; tx++)
            for (int y = 0; y < 8; y++) {
                u32 word = 0;
                for (int x = 0; x < 8; x++)
                    word |= (u32)canvas[(ty * 8 + y) * canvas_w + tx * 8 + x] << (4 * x);
                *out++ = word;
            }
    return out;
}

// A number that looks random for each (x, y, salt): the grass and its plants.
static u32 hash(u32 x, u32 y, u32 salt) {
    u32 h = x * 374761393u + y * 668265263u + salt * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// --- Sprite tiles ----------------------------------------------------------------

#define SERVAL_FRAMES (1 + GALLOP_FRAMES)

// Where each sprite's tiles start in the buffer, in tiles.
enum {
    T_SERVAL = 0,
    T_MOUSE = T_SERVAL + SERVAL_FRAMES * 16,
    T_BEETLE = T_MOUSE + 2 * 4,
    T_BAT = T_BEETLE + 2 * 4,
    T_SNAKE = T_BAT + 2 * 4,
    T_SCORPION = T_SNAKE + 2 * 4,
    T_GLIMMER = T_SCORPION + 2 * 4,
    T_THORN = T_GLIMMER + 6,
    T_FIREFLY = T_THORN + 1,
    T_CLAWS = T_FIREFLY + 2 * 4,
    T_BEAM = T_CLAWS + 3 * 16,
    T_RING = T_BEAM + 3 * 8,
    T_PUFF = T_RING + 64,
    T_FISH = T_PUFF + 3 * 4,
    T_CATNIP = T_FISH + 4,
    T_HEALTH = T_CATNIP + 4,
    T_ICON_PAWS = T_HEALTH + 9 * 2,
    T_ICON_EARS = T_ICON_PAWS + 4,
    T_ICON_FUR = T_ICON_EARS + 4,
    T_COUNT = T_ICON_FUR + 4
};
static u32 sprite_tiles[T_COUNT * 8] SERVAL_EWRAM_BSS;
#define TILES(t) (sprite_tiles + (t) * 8)

// --- The serval ----------------------------------------------------------------
//
// Side view, facing right (SPRITE_FLIP_H faces it left), 32 x 32: a golden,
// spotted coat, a small head under big ears (black behind, with the white
// spot a serval's ears have), long legs, a short ringed tail, and its shadow
// on the grass. Sixteen rows of head and body, then the legs and a fixed shadow.
// A gallop alternates between reaching out and gathering under the body.

#define SERVAL_TOP 4 // the canvas row of the body's first
static const char* const serval_body[16] = {
    "..................KKK....KK.....", ".................KDDDK..KDDK....",
    ".................KDWWDKKDWOK....", ".................KDLLOLOODOK....",
    "..................KOLDOLDOOLK...", ".................KSODOLOLWWOK...",
    ".................KOOLLOKEKOLK...", ".................KSDLDOOWKDWNK..",
    "........KKKK......KSODOLLWWWK...", ".....KKKLLLLKKKKKKOOOLLOLLKK....",
    "....KLLOODOOLLOOOLDOODOLWK......", "...KLOSDOOOODDOOLLOOLOLLWK......",
    "...KOOOSODLOOOODOOSOODOLK.......", "...KSOODOLLLSSOOLDOOOLWK........",
    "...KSOSOOOLLLWWWWLLLOOSK........", "...KSSOOOKKKKKKKKKSOOSK.........",
};
// Arch the back as the rear feet tuck under the chest. Keep the
// head steady through the gather and the shadow on the ground.
static const char* const gathered_back[8] = {
    "........KKKKKKK...KSODOLLWWWK...", ".....KKKLLLLLLLKKKOOOLLOLLKK....",
    "....KLLOODOOLLOOOLDOODOLWK......", "...KLOSDOOOODDOOLLOOLOLLWK......",
    "...KOOOSODLOOOODOOSOODOLK.......", "...KSOODOLLLSSOOLDOOOLWK........",
    "...KSOSOOOLWWWWWKLLLOOSK........", "...KSSOOOKKKKKKK.KSOOSK.........",
};
static const char* const serval_legs[SERVAL_FRAMES][9] = {
    {
        "..KKKSOOK.KSK....KSOOKSK........",
        ".KDKKSOOK.KSK....KSOKKSK........",
        ".KOK.KOOK.KSK....KOOK.KSK.......",
        ".KDK.KODK.KSK....KODK.KSK.......",
        ".KOK.KOOK.KSK....KOOK.KSK.......",
        "..K..KWWK.KSK....KWWK.KSK.......",
        ".....KKKK.KKK....KKKK.KKK.......",
        "...HHHHHHHHHHHHHHHHHHHHHH.......",
    },
    {"..KOKKKSOKK.....KSKSOKKK........", ".KKKKSOKKKK.....KKKKOSOKKKK.....",
     ".KKDOKKK.........KKSKKKODOKK....", "KDKWWK............KKSK.KKSOKK...",
     "KOKKKK.............KSKK.KKWWKK..", ".K.................KKSKK.KKKKK..",
     "....................KKSKK.......", ".....................KKKK.......",
     "...HHHHHHHHHHHHHHHHHHHHHH......."},
    {"..KKKKKSOKK.....KSKSOKK.........", ".KKKSOKKKKK.....KKKKSOKK........",
     "KKWWKKKKK........KSKKDOKK.......", "KKKKKKKKK........KKSKKSOKK......",
     "KOK...............KSKKKSOKK.....", ".K................KKSKKKWWKK....",
     "...................KKKKKKKKK....", "...HHHHHHHHHHHHHHHHHHHHHH.......",
     "................................"},
    {"..KOKKKSOKK.....KSKSOKK.........", "..KKKSOKKKK.....KKKKSOK.........",
     ".KOKWWKKKSKKK....KSKDOKK........", ".KDKKKKKKKSSKKK.KKSKKSOK........",
     ".KOK......KKKKK.KKKKKSOKK.......", ".K..................KKWWK.......",
     ".....................KKKK.......", "...HHHHHHHHHHHHHHHHHHHHHH.......",
     "................................"},
    {"..KOK.KSOKKK....KSKSOKK.........", "..KDK.KSOKSKK..KKSKKSOK.........",
     "..KOK.KDOKKSKKKKSKKKDOK.........", "..KDK.KKSOKKKKKSKK.KSOK.........",
     ".KOK...KKWWKKKKKKKKKWWK.........", "..K.....KKKKKKKKKKKKKKK.........",
     "................................", "................................",
     "...HHHHHHHHHHHHHHHHHHHHHH......."},
    {"..KOK.KSOKK....KKSKSOK..........", "..KDK.KKSOKK..KKSKKSOK..........",
     "..KOK..KKDOKKKKSKKDOKK..........", "..KDK...KKSOKKKKKWWKK...........",
     "..KOK....KKOWWKKKKKK............", "...K......KKKKKKKK..............",
     "...........KKSKKK...............", "............KKKKK...............",
     "...HHHHHHHHHHHHHHHHHHHHHH......."},
    {"..KOK.KSOKK.....KKKSOK..........", "..KDK.KSOKK....KKKSOKK..........",
     "..KOK.KKDOK.KKKKWWKKK...........", "..KDK..KSOKKKKKKKKKK............",
     ".KOK...KKOSOKK..................", "..K......KKWWKKK................",
     "..........KKKKKK................", "...HHHHHHHHHHHHHHHHHHHHHH.......",
     "................................"},
    {"..KOK.KSOKK.....KSKSOKK.........", "..KDK.KSOKK.....KKKKSOK.........",
     ".KOK..KDOK......KKKWWKK.........", ".KDK..KSOKK.....KKKKKKKK........",
     "KOK...KKSOKK........KKKK........", ".K.....KKWWKK...................",
     "........KKKKK...................", "...HHHHHHHHHHHHHHHHHHHHHH.......",
     "................................"},
    {"..KOKKKSOKK.....KSKSOKKK........", ".KDKKKSOKKK.....KKKKOSOKK.......",
     ".KOKKDOKK.........KKKKDOKK......", "KDK.KSOKK............KKSOK......",
     "KOK.KKWWKK............KWWKK.....", ".K...KKKKK............KKKKK.....",
     "................................", "................................",
     "...HHHHHHHHHHHHHHHHHHHHHH......."}};
static const u8 serval_lift[SERVAL_FRAMES] = {0, 1, 0, 0, 1, 1, 0, 0, 1};

// --- The foes --------------------------------------------------------------------
//
// 16 x 16, facing right, two frames each, each over its shadow (the bat's is
// well under it: it flies).

static const char* const foe_art[PROWL_FOES][2][16] = {
    [PROWL_MOUSE] =
        {
            {
                "................",
                "................",
                "................",
                "........KK..KK..",
                ".......KggKKggK.",
                "....KKKKgPPKgPK.",
                "...KggggKGPKGGK.",
                "..KggGGGGKKGKRGK",
                "PKgGGGaGGGGGKKWP",
                "PKGGaaGGGGGggWK.",
                ".PaGGaGGgggWWK..",
                "..KaaaaggggKK...",
                "....KPKKKKPK....",
                ".....K....K.....",
                "...HHHHHHHHHHH..",
                "................",
            },
            {
                "................",
                "................",
                "................",
                "........KK..KK..",
                ".......KggKKggK.",
                "....KKKKgPPKgPK.",
                "...KggggKGPKGGK.",
                "..KggGGGGKKGKRGK",
                ".KgGGGaGGGGGKKWP",
                "PKGGaaGGGGGggWK.",
                "PKaGGaGGgggWWK..",
                ".PKaaaaggggKK...",
                "....KKPKKPKK....",
                "......K..K......",
                "...HHHHHHHHHHH..",
                "................",
            },
        },
    [PROWL_BEETLE] =
        {
            {
                "................",
                "................",
                "................",
                "....KKKKK.......",
                "..KKbbBbbKK..K.K",
                ".KbWbBBxBbbKK.K.",
                ".KbbBBBxBBBKKDK.",
                "KBBBxBBBxBxKDWWK",
                "KBBxxBBBxBxKDRWK",
                "KxBBBBBBxBxKDDKK",
                ".KxxBBBxxBxKKDK.",
                "..KKxxxxxKK..KK.",
                "..K.KKKKK.K...K.",
                ".K..K...K..K....",
                "..HHHHHHHHHHHH..",
                "................",
            },
            {
                "................",
                "................",
                "................",
                "....KKKKK.......",
                "..KKbbBbbKK...K.",
                ".KbWbBBxBbbKK.K.",
                ".KbbBBBxBBBKKDK.",
                "KBBBxBBBxBxKDWWK",
                "KBBxxBBBxBxKDRWK",
                "KxBBBBBBxBxKDDKK",
                ".KxxBBBxxBxKKDK.",
                "..KKxxxxxKK..KK.",
                ".K..KKKKK..K.K..",
                "..K..K.K.K......",
                "..HHHHHHHHHHHH..",
                "................",
            },
        },
    [PROWL_BAT] =
        {
            {
                "KK............KK",
                "KuKK........KKuK",
                "KyuUK.K..K.KUuyK",
                "KyUuUKuKKuKUuUyK",
                ".KyUKUuUUuUKUyK.",
                ".KyUKyUUUUyKUyK.",
                "..KyKyRUURyKyK..",
                "..K.KUUyyUUK.K..",
                ".....KyWWyK.....",
                "......KyyK......",
                ".......KK.......",
                "................",
                "................",
                "................",
                "....HHHHHHHH....",
                "................",
            },
            {
                "................",
                "................",
                "................",
                "......K..K......",
                ".....KuKKuK.....",
                "...KKUuUUuUKK...",
                ".KuuuKRUURKuuuK.",
                "KuUUyKUyyUKyUUuK",
                "KUyUyKyWWyKyUyUK",
                "KyKyK.KyyK.KyKyK",
                "yK.K...KK...K.Ky",
                "K..............K",
                "................",
                "................",
                "....HHHHHHHH....",
                "................",
            },
        },
    [PROWL_SNAKE] =
        {
            {
                "................",
                "................",
                "................",
                "................",
                "..........KKKK..",
                ".........KSssSK.",
                "...KKK....KSsKRK",
                "..KSsSK..KSSSSSR",
                ".KSsKSSK.KzSKKK.",
                "KSsK.KzSKKzSK...",
                "KzSK..KzSSSSK...",
                ".KYzK..KzzzK....",
                "..KKK...KKK.....",
                "................",
                "..HHHHHHHHHHH...",
                "................",
            },
            {
                "................",
                "................",
                "................",
                "................",
                "..........KKKK..",
                ".........KSssSK.",
                "..........KSsKRK",
                "....KKK..KSSSSSK",
                "...KSsSK.KzSKKKR",
                "..KSsKSSKKzSK...",
                "KKSsK.KzSSSSK...",
                "KYzSK..KzzzK....",
                ".KKKK...KKK.....",
                "................",
                "..HHHHHHHHHHH...",
                "................",
            },
        },
    [PROWL_SCORPION] =
        {
            {
                "................",
                "..KKKK..........",
                ".KCcCCK.........",
                "KCCKKCCK........",
                "KCK..KCK....KK..",
                "KqCK.KDK...KCcK.",
                ".KqCK.K...KCKCK.",
                "..KqCKKKKKCKKK..",
                "..KcCCcCCcCCKKK.",
                ".KCCqCCqCCKRCccK",
                ".KqCqCCqCCCKKKK.",
                "..KKqqqqqqCK....",
                ".K.K.K.KK.KCcK..",
                "K..K.K..K..KKK..",
                "..HHHHHHHHHHHH..",
                "................",
            },
            {
                "................",
                "...KKKK.........",
                "..KCcCCK........",
                ".KCCKKCCK.......",
                ".KCK..KCK....KK.",
                "KqCK..KDK..KCcK.",
                ".KqCK..K..KCKCK.",
                "..KqCKKKKKCKKK..",
                "..KcCCcCCcCCKKK.",
                ".KCCqCCqCCKRCccK",
                ".KqCqCCqCCCKKKK.",
                "..KKqqqqqqCK....",
                "..KK.K.K.KKCcK..",
                ".K.K..K.K..KKK..",
                "..HHHHHHHHHHHH..",
                "................",
            },
        },
};

// --- Things -----------------------------------------------------------------------

static const char* const thorn_art[8] = {
    "........", "........", ".KK.....", "KTTKKKK.", "KTtttttK", "KTTKKKK.", ".KK.....", "........",
};
static const char* const fish_art[16] = {
    "................", "................", "................", "....KKKKK.....K.",
    "..KKFFFFFKK..KFK", ".KFfFFFFFFFKKFFK", "KFWKFFfFfFFFFFK.", "KFfFFFfFfFFFFFK.",
    ".KFFFFFFFFFKKFFK", "..KKFFFFFKK..KFK", "....KKKKK.....K.", "................",
    "................", "................", "................", "................",
};
static const char* const catnip_art[16] = {
    "................", ".......KK.......", "......KPPK......", ".....KPWWPK.....",
    "..KK..KPPK..KK..", ".KccK..KK..KccK.", "KcCCcK.KK.KcCCcK", "KCCCCCKCCKCCCCCK",
    ".KCCCCCCCCCCCCK.", "..KKCCKCCKCCKK..", "....KK.KK.KK....", ".......KK.......",
    ".......KK.......", "......KCCK......", ".......KK.......", "................",
};
static const char* const paws_art[16] = {
    "................", ".....KK..KK.....", "....KOOKKOOK....", ".KK.KOOKKOOK.KK.",
    "KOOK.KK..KK.KOOK", "KOOK..KKKK..KOOK", ".KK.KKOOOOKK.KK.", "...KOOOOOOOOK...",
    "..KOOOOOOOOOOK..", "..KOOOOOOOOOOK..", "..KOOOLOOLOOOK..", "...KOOKKKKOOK...",
    "....KK....KK....", "................", "................", "................",
};
static const char* const ears_art[16] = {
    "................", "......KKKK......", ".....KOOOOK.....", "....KOOPPOOK....",
    "....KOPPPPOK....", "...KOOPPPPOOK...", "...KOPPPPPPOK...", "...KOPPPPPPOK...",
    "..KOOPPPPPPOOK..", "..KOOPPPPPPOOK..", "..KOOOPPPPOOOK..", "..KOOOOPPOOOOK..",
    "..KLLOOOOOOLLK..", "...KKKKKKKKKK...", "................", "................",
};
static const char* const fur_art[16] = {
    "................", "................", "..KKKK....KKKK..", ".KRRRRK..KRRRRK.",
    "KRPPRRRKKRRRRRRK", "KRPRRRRRRRRRRRRK", "KRRRRRRRRRRRRRRK", "KRRRRRRRRRRRRRRK",
    ".KRRRRRRRRRRRRK.", "..KRRRRRRRRRRK..", "...KRRRRRRRRK...", "....KRRRRRRK....",
    ".....KRRRRK.....", "......KRRK......", ".......KK.......", "................",
};

// --- What glows --------------------------------------------------------------------

// A glimmer: a diamond, bigger and warmer the more it is worth, in two
// frames: it twinkles (a wider white heart and four glints at its points).
static void glimmer_frame(int tier, int twinkle) {
    static const u8 body[3] = {GLOW_BLUE, GLOW_GREEN, GLOW_GOLD};
    static const u8 light[3] = {GLOW_BLUE_LIGHT, GLOW_GREEN_LIGHT, GLOW_GOLD_LIGHT};
    int r = tier == 0 ? 2 : 3;
    canvas_begin(8, 8);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            int d = int_abs(x - 4) + int_abs(y - 4);
            if (d > r + 1)
                continue;
            bool glint = twinkle && d == r && (x == 4 || y == 4);
            int color = body[tier];
            if (d == r + 1)
                color = GLOW_OUTLINE;
            else if (d <= twinkle || glint)
                color = GLOW_WHITE;
            else if (d < r)
                color = light[tier];
            put(x, y, color);
        }
}

// A firefly: a bright point in a soft ball of light that breathes (frame 1
// is smaller). It is opaque, not blended: the hardware blends a sprite with
// the background alone, so a blended glow would blot out the foe it passes
// over.
static void firefly_frame(int frame) {
    int glow = frame ? 7 : 9; // twice its radius
    canvas_begin(16, 16);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = 2 * x - 15, dy = 2 * y - 15; // twice the distance from the middle
            int d2 = dx * dx + dy * dy;
            if (d2 <= 3 * 3)
                put(x, y, GLOW_FLY_BRIGHT);
            else if (d2 <= 5 * 5)
                put(x, y, GLOW_FLY);
            else if (d2 <= glow * glow)
                put(x, y, GLOW_FLY_DIM);
        }
}

// The claws' swipe, to the right: three arcs between two circles, thin as
// it starts, full, then breaking up.
static void claws_frame(int frame) {
    canvas_begin(32, 32);
    int inner = frame == 0 ? 25 : 23;
    for (int y = 0; y < 32; y++) {
        if ((y + 4) % 10 == 9) // the gaps between the three claws
            continue;
        for (int x = 0; x < 32; x++) {
            int dy = y - 16, ox = x - 5, ix = x + 1;
            int outer2 = ox * ox + dy * dy, inner2 = ix * ix + dy * dy;
            if (outer2 > 25 * 25 || inner2 < inner * inner)
                continue;
            if (frame == 2 && hash((u32)x, (u32)y, 7) % 3 != 0)
                continue;
            put(x, y, outer2 > 23 * 23 || frame == 2 ? GLOW_CLAW_EDGE : GLOW_CLAW);
        }
    }
}

// A column of moonlight, 16 x 32: the foot (a bright pool), a middle, and
// the top, which narrows to nothing.
static void beam_frame(int piece) {
    canvas_begin(16, 32);
    for (int y = 0; y < 32; y++) {
        int half = piece == BEAM_TOP ? (y + 1) * 6 / 32 : 6; // the beam's half width here
        for (int x = 0; x < 16; x++) {
            int d = int_abs(2 * x - 15); // twice the distance from the axis
            if (d <= half / 2)
                put(x, y, GLOW_WHITE);
            else if (d <= half)
                put(x, y, GLOW_MOON);
            else if (d <= 2 * half)
                put(x, y, GLOW_MOON_DIM);
        }
    }
    if (piece == BEAM_FOOT) // the pool: wider and brighter at the ground
        for (int y = 24; y < 32; y++)
            for (int x = 0; x < 16; x++) {
                int dx = 2 * x - 15, dy = 4 * (y - 28) + 2;
                if (dx * dx + dy * dy <= 15 * 15 && at(x, y) != GLOW_WHITE)
                    put(x, y, dx * dx + dy * dy <= 9 * 9 ? GLOW_WHITE : GLOW_MOON);
            }
}

// The pounce's shock ring, 64 x 64, drawn at any size by scaling.
static void ring_frame(void) {
    canvas_begin(64, 64);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int dx = 2 * x - 63, dy = 2 * y - 63;
            int d2 = dx * dx + dy * dy;
            if (d2 <= 62 * 62 && d2 >= 56 * 56)
                put(x, y, GLOW_MOON);
            else if (d2 < 56 * 56 && d2 >= 50 * 50)
                put(x, y, GLOW_MOON_DIM);
        }
}

// A puff where a foe was: a burst, a ring, then specks.
static void puff_frame(int frame) {
    canvas_begin(16, 16);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            int dx = 2 * x - 15, dy = 2 * y - 15;
            int d2 = dx * dx + dy * dy;
            if (frame == 0 && d2 <= 9 * 9)
                put(x, y, d2 <= 5 * 5 ? GLOW_WHITE : GLOW_GOLD_LIGHT);
            if (frame == 1 && d2 <= 13 * 13 && d2 >= 8 * 8)
                put(x, y, GLOW_GOLD_LIGHT);
            if (frame == 2 && d2 <= 15 * 15 && d2 >= 12 * 12 && hash((u32)x, (u32)y, 3) % 3 == 0)
                put(x, y, GLOW_WHITE);
        }
}

// The health bar under the serval: `eighths` of it full, red when low.
static void health_frame(int eighths) {
    canvas_begin(16, 8);
    int full = eighths * 14 / 8;
    for (int x = 0; x < 16; x++)
        for (int y = 2; y < 6; y++) {
            bool edge = x == 0 || x == 15 || y == 2 || y == 5;
            put(x, y,
                edge            ? ITEM_OUTLINE
                : x - 1 >= full ? ITEM_DARK
                : eighths <= 2  ? ITEM_RED
                                : ITEM_GREEN);
        }
}

static u32* picture(u32* out, const char* const* rows, int w, int h, const char* keys) {
    canvas_begin(w, h);
    draw(rows, h, 0, 0, keys);
    return canvas_pack(out);
}

static void build_sprites(void) {
    for (int p = 0; p < PALETTE_COUNT; p++)
        for (int c = 0; c < 16; c++)
            palettes[p * 16 + c] = base_palettes[p][c];
    for (int c = 1; c < 16; c++) {
        // The giants: their kinds' colors, darker and redder (but for the
        // outline and the shadow). The flash: white over the same shadow.
        u32 amount = c == 1 || c == 15 ? 0 : 110;
        Color red = COLOR_RGB(150, 20, 40);
        palettes[PAL_GIANT * 16 + c] = color_mix(base_palettes[PAL_FOES][c], red, amount);
        palettes[PAL_GIANT2 * 16 + c] = color_mix(base_palettes[PAL_FOES2][c], red, amount);
        palettes[PAL_FLASH * 16 + c] = c == 15 ? SHADOW : COLOR_RGB(255, 255, 255);
    }

    u32* out = TILES(T_SERVAL);
    for (int f = 0; f < SERVAL_FRAMES; f++) {
        canvas_begin(32, 32);
        int top = SERVAL_TOP - serval_lift[f];
        bool gathered = f == 4 || f == 5;
        int reach = f == 1 || f == 2 || f == 8;
        draw(serval_body, 8, reach, top, serval_keys);
        draw(gathered ? gathered_back : serval_body + 8, 8, 0, top + 8, serval_keys);
        draw(serval_legs[f], 8 + serval_lift[f], 0, top + 16, serval_keys);
        out = canvas_pack(out);
    }
    for (int k = 0; k < PROWL_FOES; k++) // T_MOUSE to T_SCORPION, in the kinds' order
        for (int f = 0; f < 2; f++)
            out = picture(out, foe_art[k][f], 16, 16, k >= PROWL_SNAKE ? foe2_keys : foe_keys);
    for (int t = 0; t < 3; t++)
        for (int twinkle = 0; twinkle < 2; twinkle++) {
            glimmer_frame(t, twinkle);
            out = canvas_pack(out);
        }
    out = picture(out, thorn_art, 8, 8, item_keys);
    for (int f = 0; f < 2; f++) {
        firefly_frame(f);
        out = canvas_pack(out);
    }
    for (int f = 0; f < 3; f++) {
        claws_frame(f);
        out = canvas_pack(out);
    }
    for (int p = 0; p < 3; p++) {
        beam_frame(p);
        out = canvas_pack(out);
    }
    ring_frame();
    out = canvas_pack(out);
    for (int f = 0; f < 3; f++) {
        puff_frame(f);
        out = canvas_pack(out);
    }
    out = picture(out, fish_art, 16, 16, item_keys);
    out = picture(out, catnip_art, 16, 16, item_keys);
    for (int e = 0; e <= 8; e++) {
        health_frame(e);
        out = canvas_pack(out);
    }
    out = picture(out, paws_art, 16, 16, item_keys);
    out = picture(out, ears_art, 16, 16, item_keys);
    picture(out, fur_art, 16, 16, item_keys);
}

// A sprite's origin centers its art on its body (game.h's spawn() places the
// body): half of what the sprite is bigger than the body.
#define ORIGIN(sprite_w, sprite_h, body_w, body_h)                                                 \
    .origin_x = ((sprite_w) - (body_w)) / 2, .origin_y = ((sprite_h) - (body_h)) / 2

static const u8 foe_times[2] = {10, 10};
static const u8 bat_times[2] = {5, 5};
static const u8 puff_times[3] = {PUFF_FRAMES / 3, PUFF_FRAMES / 3, PUFF_FRAMES / 3};

#define FOE(tile, pal, bw, bh, times)                                                              \
    {.tiles = TILES(tile),                                                                         \
     .size = SPRITE_16x16,                                                                         \
     .frame_count = 2,                                                                             \
     .palette_slot = pal,                                                                          \
     .frame_times = times,                                                                         \
     ORIGIN(16, 16, bw, bh)}
// A giant is its foe's 16 x 16 frames drawn twice the size about their middle
// (SPRITE_SCALED), around a 26 x 26 body.
#define GIANT(tile, pal)                                                                           \
    {.tiles = TILES(tile),                                                                         \
     .size = SPRITE_16x16,                                                                         \
     .frame_count = 2,                                                                             \
     .palette_slot = pal,                                                                          \
     .frame_times = foe_times,                                                                     \
     ORIGIN(16, 16, 26, 26)}
#define ITEM(tile) {.tiles = TILES(tile), .size = SPRITE_16x16, .palette_slot = PAL_ITEMS}

static const SpriteAsset sprites[SPRITE_COUNT] = {
    [SPR_SERVAL] = {.tiles = TILES(T_SERVAL),
                    .size = SPRITE_32x32,
                    .frame_count = SERVAL_FRAMES,
                    .palette_slot = PAL_SERVAL,
                    ORIGIN(32, 32, 14, 10)},
    [SPR_MOUSE] = FOE(T_MOUSE, PAL_FOES, 12, 10, foe_times),
    [SPR_BEETLE] = FOE(T_BEETLE, PAL_FOES, 12, 10, foe_times),
    [SPR_BAT] = FOE(T_BAT, PAL_FOES, 12, 8, bat_times),
    [SPR_SNAKE] = FOE(T_SNAKE, PAL_FOES2, 12, 8, foe_times),
    [SPR_SCORPION] = FOE(T_SCORPION, PAL_FOES2, 12, 10, foe_times),
    [SPR_GIANT_RAT] = GIANT(T_MOUSE, PAL_GIANT),
    [SPR_GIANT_SCORPION] = GIANT(T_SCORPION, PAL_GIANT2),
    [SPR_GLIMMER] = {.tiles = TILES(T_GLIMMER),
                     .size = SPRITE_8x8,
                     .frame_count = 6,
                     .palette_slot = PAL_GLOW},
    [SPR_THORN] = {.tiles = TILES(T_THORN),
                   .size = SPRITE_8x8,
                   .palette_slot = PAL_ITEMS,
                   ORIGIN(8, 8, 4, 4)},
    [SPR_FIREFLY] = {.tiles = TILES(T_FIREFLY),
                     .size = SPRITE_16x16,
                     .frame_count = 2,
                     .palette_slot = PAL_GLOW},
    [SPR_CLAWS] = {.tiles = TILES(T_CLAWS),
                   .size = SPRITE_32x32,
                   .frame_count = 3,
                   .palette_slot = PAL_GLOW},
    [SPR_BEAM] = {.tiles = TILES(T_BEAM),
                  .size = SPRITE_16x32,
                  .frame_count = 3,
                  .palette_slot = PAL_GLOW},
    [SPR_RING] = {.tiles = TILES(T_RING), .size = SPRITE_64x64, .palette_slot = PAL_GLOW},
    [SPR_PUFF] = {.tiles = TILES(T_PUFF),
                  .size = SPRITE_16x16,
                  .frame_count = 3,
                  .palette_slot = PAL_GLOW,
                  .flags = SPRITE_ASSET_ANIM_ONCE,
                  .frame_times = puff_times,
                  ORIGIN(16, 16, 8, 8)},
    [SPR_FISH] = {.tiles = TILES(T_FISH),
                  .size = SPRITE_16x16,
                  .palette_slot = PAL_ITEMS,
                  ORIGIN(16, 16, 12, 12)},
    [SPR_CATNIP] = {.tiles = TILES(T_CATNIP),
                    .size = SPRITE_16x16,
                    .palette_slot = PAL_ITEMS,
                    ORIGIN(16, 16, 12, 12)},
    [SPR_HEALTH] = {.tiles = TILES(T_HEALTH),
                    .size = SPRITE_16x8,
                    .frame_count = 9,
                    .palette_slot = PAL_ITEMS},
    [SPR_ICON_PAWS] = ITEM(T_ICON_PAWS),
    [SPR_ICON_EARS] = ITEM(T_ICON_EARS),
    [SPR_ICON_FUR] = ITEM(T_ICON_FUR),
};

#define S(id) [id] = &sprites[id]
const SpriteAsset* const sprite_table[SPRITE_COUNT] = {
    S(SPR_SERVAL),   S(SPR_MOUSE),     S(SPR_BEETLE),         S(SPR_BAT),       S(SPR_SNAKE),
    S(SPR_SCORPION), S(SPR_GIANT_RAT), S(SPR_GIANT_SCORPION), S(SPR_GLIMMER),   S(SPR_THORN),
    S(SPR_FIREFLY),  S(SPR_CLAWS),     S(SPR_BEAM),           S(SPR_RING),      S(SPR_PUFF),
    S(SPR_FISH),     S(SPR_CATNIP),    S(SPR_HEALTH),         S(SPR_ICON_PAWS), S(SPR_ICON_EARS),
    S(SPR_ICON_FUR),
};
#undef S

const SpriteGroup sprite_group = {
    .palettes = palettes, .sprite_count = SPRITE_COUNT, .palette_count = PALETTE_COUNT};

// --- Background tiles ----------------------------------------------------------------

// The grass is one picture of turf, GROUND_PIC pixels a side, that repeats:
// its 8 x 8 metatiles, then G_DECOS more, each one of those with a plant, a
// stone or a bone on it.
#define GROUND_PIC 128
#define G_SIDE (GROUND_PIC / 16)
#define G_BASE (G_SIDE * G_SIDE)
#define G_DECOS 28
#define G_COUNT (G_BASE + G_DECOS)

// Where each kind of tile starts in the tileset. Tile 0 is blank.
#define LOGO_COLS 30
#define LOGO_ROWS 4
enum {
    BG_GROUND = 1,                    // G_COUNT metatiles of four tiles
    BG_BAR = BG_GROUND + G_COUNT * 4, // the experience bar: a tile per text column
    BG_PANEL = BG_BAR + TEXT_COLS,    // a corner, a top edge, a side edge, the inside
    BG_LOGO = BG_PANEL + 4,           // the title, LOGO_COLS x LOGO_ROWS tiles
    BG_COUNT = BG_LOGO + LOGO_COLS * LOGO_ROWS
};
static u32 bg_tiles[BG_COUNT * 8] SERVAL_EWRAM_BSS;

// Bank 0, the grass: 1 2 3 the turf (mid, light, dark), 4 5 blades, 6 7
// stones, 10 bone and petals, 11 12 flowers. The tileset's are the night's;
// these are the same at daybreak, and the game mixes the two as dawn comes
// (art_dawn).
enum { BANK_GRASS, BANK_UI, BANK_COUNT };
static const u16 grass_dawn[16] = {
    0,
    COLOR_RGB(124, 154, 72),
    COLOR_RGB(142, 170, 80),
    COLOR_RGB(106, 138, 66),
    COLOR_RGB(170, 196, 90),
    COLOR_RGB(204, 220, 110),
    COLOR_RGB(150, 140, 130),
    COLOR_RGB(200, 190, 176),
    0,
    0,
    COLOR_RGB(250, 244, 226),
    COLOR_RGB(240, 130, 190),
    COLOR_RGB(250, 216, 80),
};
// Bank 1, the screens: 1 2 the bar's frame and its empty part, 3 4 its
// filling; 5 6 7 the panel's inside and its border; 8 the title's outline,
// 9-12 its letters from top to bottom, 13 its shadow.
enum {
    UI_BAR_FRAME = 1,
    UI_BAR_EMPTY,
    UI_BAR_FULL,
    UI_BAR_SHINE,
    UI_PANEL,
    UI_BORDER,
    UI_BORDER_LIGHT,
    UI_LOGO_OUTLINE,
    UI_LOGO_TOP, // four colors
    UI_LOGO_SHADOW = UI_LOGO_TOP + 4
};
static const u16 bg_palettes[BANK_COUNT][16] = {
    [BANK_GRASS] = {0, COLOR_RGB(15, 39, 49), COLOR_RGB(23, 56, 58), COLOR_RGB(13, 34, 41),
                    COLOR_RGB(31, 83, 74), COLOR_RGB(61, 115, 88), COLOR_RGB(64, 70, 96),
                    COLOR_RGB(100, 108, 136), 0, 0, COLOR_RGB(150, 160, 190),
                    COLOR_RGB(154, 105, 193), COLOR_RGB(160, 150, 90)},
    [BANK_UI] = {0, COLOR_RGB(10, 10, 30), COLOR_RGB(30, 34, 70), COLOR_RGB(70, 200, 250),
                 COLOR_RGB(190, 240, 255), COLOR_RGB(12, 14, 40), COLOR_RGB(90, 100, 170),
                 COLOR_RGB(170, 180, 240), COLOR_RGB(40, 16, 30), COLOR_RGB(255, 240, 160),
                 COLOR_RGB(255, 210, 90), COLOR_RGB(250, 160, 50), COLOR_RGB(220, 100, 40),
                 COLOR_RGB(8, 8, 24)},
};

void art_dawn(int amount) {
    Color mixed[15];
    for (int c = 1; c < 16; c++)
        mixed[c - 1] =
            color_mix(bg_palettes[BANK_GRASS][c], grass_dawn[c], (u32)int_clamp(amount, 0, 256));
    tileset_set_colors(BANK_GRASS * 16 + 1, mixed, 15);
}

// Small pictures put on the turf. Keys: the bank's colors 1 to 7, a b c for
// 10 to 12.
static const char grass_keys[] = ".1234567..abc";
static const char* const tuft_art[] = {
    "...5.....5..", ".5.5..5..4.5", ".4.45.4.54.4", ".4544.45.4.4",
    "..44..44.44.", "..43..34..4.", "..33...3.33.",
};
static const char* const reeds_art[] = {
    "..5...5....", "..5.5.4..5.", ".54.4.45.4.", ".44.45.4.45", "..4.44.4.4.", "..3.33.3.3.",
};
static const char* const flowers_art[] = {
    "..b.......", ".bcb...b..", "..b...bcb.", "..4....b..",
    ".54.b..45.", "..4bcb54..", "...4b44...", "....4.....",
};
static const char* const daisies_art[] = {
    ".a.....a..", "aca...aca.", ".a..a..a..", ".45aca54..", "..4.a.4...", "...545....",
};
static const char* const stone_art[] = {
    "...6666...", "..677776..", ".67776663.", ".67666663.", "..6666333.", "...33333..",
};
static const char* const pebbles_art[] = {
    ".66.......", "6776...66.", ".66...6776", "...66..66.", "..6776....", "...66.....",
};
static const char* const bone_art[] = {
    "aa.....aa", "aaaaaaaaa", ".6666666.", "aa.....aa", "66.....66",
};
#define ROWS(art) art, sizeof art / sizeof art[0]
static const struct {
    const char* const* rows;
    u8 count, x, y; // where in the metatile
    u8 chance;      // in 100, that it is there where it fits
} decos[] = {
    {ROWS(tuft_art), 2, 5, 60},    {ROWS(reeds_art), 3, 5, 60}, {ROWS(flowers_art), 3, 4, 50},
    {ROWS(daisies_art), 3, 5, 50}, {ROWS(stone_art), 3, 5, 45}, {ROWS(pebbles_art), 3, 5, 45},
    {ROWS(bone_art), 4, 6, 12},
};
// What each of the G_DECOS metatiles carries: mostly grass, one bone.
static const u8 deco_kinds[G_DECOS] = {0, 1, 2, 0, 4, 0, 3, 1, 0, 5, 0, 2, 1, 0,
                                       4, 0, 3, 0, 1, 5, 0, 2, 0, 4, 1, 0, 3, 6};

// The turf metatile a decorated one is drawn on: each on another.
static int deco_place(int d) {
    return (d * 23 + 5) % G_BASE;
}

// Smooth noise, 0 to 255, that repeats every GROUND_PIC pixels: a random
// value at each corner of the `step`-pixel squares, blended between them.
static int turf_noise(int x, int y, int step, u32 salt) {
    u32 n = GROUND_PIC / (u32)step;
    u32 cx = (u32)(x / step), cy = (u32)(y / step);
    int fx = x % step, fy = y % step;
    int a = (int)(hash(cx % n, cy % n, salt) & 255);
    int b = (int)(hash((cx + 1) % n, cy % n, salt) & 255);
    int c = (int)(hash(cx % n, (cy + 1) % n, salt) & 255);
    int d = (int)(hash((cx + 1) % n, (cy + 1) % n, salt) & 255);
    int top = a * (step - fx) + b * fx, bottom = c * (step - fx) + d * fx;
    return (top * (step - fy) + bottom * fy) / (step * step);
}

// The turf: soft patches of three greens, their edges dithered, and lone
// blades of grass. It repeats with no seam, so its metatiles tile the world.
static u8 turf[GROUND_PIC * GROUND_PIC] SERVAL_EWRAM_BSS;

static void build_turf(void) {
    static const s8 dither[4][4] = {
        {-15, 1, -11, 5}, {9, -7, 13, -3}, {-9, 7, -13, 3}, {15, -1, 11, -5}};
    for (int y = 0; y < GROUND_PIC; y++)
        for (int x = 0; x < GROUND_PIC; x++) {
            int v = (2 * turf_noise(x, y, 32, 11) + turf_noise(x, y, 8, 12)) / 3;
            v += dither[y & 3][x & 3];
            turf[y * GROUND_PIC + x] = v < 108 ? 3 : v > 148 ? 2 : 1;
        }
    for (u32 b = 0; b < 150; b++) { // blades: two pixels tall, the top one lighter
        u32 h = hash(b, 99, 5);
        u32 x = h % GROUND_PIC, y = (h >> 8) % GROUND_PIC;
        turf[y * GROUND_PIC + x] = 5;
        turf[(y + 1) % GROUND_PIC * GROUND_PIC + x] = 4;
    }
}

#define GROUND_SIZE 32 // metatiles a side: 512 pixels, then the plants repeat too
static u16 ground_cells[GROUND_SIZE * GROUND_SIZE] SERVAL_EWRAM_BSS;
static Metatile ground_metatiles[G_COUNT] SERVAL_EWRAM_BSS;

static void build_ground(void) {
    u8 deco_at[G_BASE]; // the decorated metatile drawn on each turf metatile, if any
    for (int p = 0; p < G_BASE; p++)
        deco_at[p] = 0;
    for (int d = 0; d < G_DECOS; d++)
        deco_at[deco_place(d)] = (u8)(G_BASE + d);

    build_turf();
    u32* out = bg_tiles + BG_GROUND * 8;
    for (int m = 0; m < G_COUNT; m++) {
        int place = m < G_BASE ? m : deco_place(m - G_BASE);
        canvas_begin(16, 16);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++)
                put(x, y, turf[(place / G_SIDE * 16 + y) * GROUND_PIC + place % G_SIDE * 16 + x]);
        if (m >= G_BASE) {
            int kind = deco_kinds[m - G_BASE];
            draw(decos[kind].rows, decos[kind].count, decos[kind].x, decos[kind].y, grass_keys);
        }
        out = canvas_pack(out);
        for (int k = 0; k < 4; k++)
            ground_metatiles[m].se[k] = MAP_SE(BG_GROUND + m * 4 + k, BANK_GRASS, 0);
        ground_metatiles[m].collision = MAP_EMPTY;
    }
    // The turf's metatiles in their order, over and over; where a decorated
    // one fits, it is there only some of the time, so the plants don't
    // repeat with the turf.
    for (int y = 0; y < GROUND_SIZE; y++)
        for (int x = 0; x < GROUND_SIZE; x++) {
            int place = y % G_SIDE * G_SIDE + x % G_SIDE, m = place;
            u32 roll = hash((u32)x, (u32)y, 1234) % 100;
            if (deco_at[place] && roll < decos[deco_kinds[deco_at[place] - G_BASE]].chance)
                m = deco_at[place];
            ground_cells[y * GROUND_SIZE + x] = (u16)m;
        }
}

// --- The screens on background 1 -------------------------------------------------------
//
// Each is a picture of the whole screen, TEXT_COLS x TEXT_ROWS tiles, cut
// into 15 x 10 metatiles used once each, so its cells just count up.

#define PIC_W (SCREEN_W / 16)
#define PIC_H (SCREEN_H / 16)
static u16 picture_cells[PIC_W * PIC_H] SERVAL_EWRAM_BSS;
static Metatile hud_metatiles[PIC_W * PIC_H] SERVAL_EWRAM_BSS;
static Metatile menu_metatiles[PIC_W * PIC_H] SERVAL_EWRAM_BSS;
static Metatile logo_metatiles[PIC_W * PIC_H] SERVAL_EWRAM_BSS;

// The screen entry of a picture's tile at text cell (col, row).
static u16* cell_se(Metatile* metatiles, int col, int row) {
    return &metatiles[(row / 2) * PIC_W + col / 2].se[(row % 2) * 2 + col % 2];
}

static void bar_row(Metatile* metatiles) {
    for (int col = 0; col < TEXT_COLS; col++)
        *cell_se(metatiles, col, 0) = MAP_SE(BG_BAR + col, BANK_UI, 0);
}

// The level-up menu's and the results' panel: text columns 2 to 27, rows 3
// to 17.
#define PANEL_LEFT 2
#define PANEL_RIGHT 27
#define PANEL_TOP 3
#define PANEL_BOTTOM 17
static void panel(Metatile* metatiles) {
    for (int row = PANEL_TOP; row <= PANEL_BOTTOM; row++)
        for (int col = PANEL_LEFT; col <= PANEL_RIGHT; col++) {
            bool left = col == PANEL_LEFT, right = col == PANEL_RIGHT;
            bool top = row == PANEL_TOP, bottom = row == PANEL_BOTTOM;
            int tile = (left || right) && (top || bottom) ? 0
                       : top || bottom                    ? 1
                       : left || right                    ? 2
                                                          : 3;
            *cell_se(metatiles, col, row) =
                MAP_SE(BG_PANEL + tile, BANK_UI,
                       (right ? MAP_SE_FLIP_H : 0) | (bottom ? MAP_SE_FLIP_V : 0));
        }
}

// The panel's four tiles: a corner (top left), a top edge, a left edge and
// the inside; the others are these flipped.
static void build_panel_tiles(void) {
    u32* out = bg_tiles + BG_PANEL * 8;
    for (int t = 0; t < 4; t++) {
        canvas_begin(8, 8);
        bool top = t == 0 || t == 1, left = t == 0 || t == 2;
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++) {
                int edge = int_min(top ? y : 8, left ? x : 8); // pixels from the panel's edge
                if (t == 0 && x + y < 3)                       // a clipped corner
                    continue;
                put(x, y,
                    edge == 0   ? UI_BORDER
                    : edge == 1 ? UI_BORDER_LIGHT
                    : edge == 2 ? UI_BORDER
                                : UI_PANEL);
            }
        out = canvas_pack(out);
    }
}

// The experience bar: a frame across the top of the screen, `filled` of its
// XP_BAR_W pixels lit. Its tiles are redrawn in a buffer and sent with
// tileset_set_tiles() (the copy happens in VBlank).
static u32 bar_tiles[TEXT_COLS * 8] SERVAL_EWRAM_BSS;
void art_xp_bar(int filled) {
    filled = int_clamp(filled, 0, XP_BAR_W);
    for (int col = 0; col < TEXT_COLS; col++)
        for (int y = 0; y < 8; y++) {
            u32 word = 0;
            for (int x = 0; x < 8; x++) {
                int px = col * 8 + x, color;
                if (y < 1 || y > 6 || px < 1 || px > SCREEN_W - 2)
                    color = 0;
                else if (y == 1 || y == 6 || px == 1 || px == SCREEN_W - 2)
                    color = UI_BAR_FRAME;
                else if (px - 2 < filled)
                    color = y == 2 ? UI_BAR_SHINE : UI_BAR_FULL;
                else
                    color = UI_BAR_EMPTY;
                word |= (u32)color << (4 * x);
            }
            bar_tiles[col * 8 + y] = word;
        }
    tileset_set_tiles(BG_BAR, bar_tiles, TEXT_COLS);
}

// The title: "NIGHT PROWL" in a 5 x 7 font, each dot three pixels, gold
// going to orange down the letters, outlined, over a shadow.
static const u8 font[10][7] = {
    // the title's letters, in its order
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}, // N
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1F}, // I
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E}, // G
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, // H
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}, // T
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}, // P
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}, // R
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, // O
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}, // W
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}, // L
};
#define LOGO_ROW 1  // the text row of the title's top
#define LOGO_CUT 15 // a pixel to take away

static void build_logo(void) {
    canvas_begin(LOGO_COLS * 8, LOGO_ROWS * 8);
    for (int n = 0; n < 10; n++) {
        int left = 20 + n * 19 + (n >= 5 ? 12 : 0); // a gap between the words
        for (int y = 0; y < 21; y++)
            for (int x = 0; x < 15; x++)
                if (font[n][y / 3] & (0x10 >> (x / 3)))
                    put(left + x, 4 + y, UI_LOGO_TOP + y * 4 / 21);
    }
    // Round the letters: the pixel at each outer corner of a stroke is cut
    // (marked first, so that one cut doesn't make the next corner).
    for (int y = 0; y < canvas_h; y++)
        for (int x = 0; x < canvas_w; x++)
            for (int k = 0; k < 4 && at(x, y); k++)
                if (!at(x + (k & 1 ? 1 : -1), y) && !at(x, y + (k & 2 ? 1 : -1)))
                    put(x, y, LOGO_CUT);
    for (int i = 0; i < canvas_w * canvas_h; i++)
        if (canvas[i] == LOGO_CUT)
            canvas[i] = 0;
    // The shadow, down and to the right, then the outline around the letters.
    for (int y = canvas_h - 1; y >= 0; y--)
        for (int x = canvas_w - 1; x >= 0; x--)
            if (!at(x, y) && at(x - 2, y - 3) >= UI_LOGO_TOP && at(x - 2, y - 3) < UI_LOGO_SHADOW)
                put(x, y, UI_LOGO_SHADOW);
    for (int y = 0; y < canvas_h; y++)
        for (int x = 0; x < canvas_w; x++) {
            int c = at(x, y);
            if (c >= UI_LOGO_TOP && c < UI_LOGO_SHADOW)
                continue;
            for (int k = 0; k < 9; k++) {
                int n = at(x + k % 3 - 1, y + k / 3 - 1);
                if (n >= UI_LOGO_TOP && n < UI_LOGO_SHADOW) {
                    put(x, y, UI_LOGO_OUTLINE);
                    break;
                }
            }
        }
    canvas_pack(bg_tiles + BG_LOGO * 8);
    for (int row = 0; row < LOGO_ROWS; row++)
        for (int col = 0; col < LOGO_COLS; col++)
            *cell_se(logo_metatiles, col, LOGO_ROW + row) =
                MAP_SE(BG_LOGO + row * LOGO_COLS + col, BANK_UI, 0);
}

static void build_screens(void) {
    for (int i = 0; i < PIC_W * PIC_H; i++)
        picture_cells[i] = (u16)i;
    build_panel_tiles();
    bar_row(hud_metatiles);
    bar_row(menu_metatiles);
    panel(menu_metatiles);
    build_logo();
}

const Tileset tileset = {.tiles = bg_tiles,
                         .tile_count = BG_COUNT,
                         .palettes = bg_palettes[0],
                         .palette_count = BANK_COUNT};

const MapLayer ground_layer = {
    .width = GROUND_SIZE,
    .height = GROUND_SIZE,
    .cells = ground_cells,
    .metatiles = ground_metatiles,
    .metatile_count = G_COUNT,
    .bg = 3,
    .flags = MAP_LAYER_WRAP,
};

#define SCREEN_LAYER(tiles)                                                                        \
    {.width = PIC_W,                                                                               \
     .height = PIC_H,                                                                              \
     .cells = picture_cells,                                                                       \
     .metatiles = tiles,                                                                           \
     .metatile_count = PIC_W * PIC_H,                                                              \
     .bg = 1,                                                                                      \
     .flags = MAP_LAYER_FIXED}
const MapLayer hud_layer = SCREEN_LAYER(hud_metatiles);
const MapLayer menu_layer = SCREEN_LAYER(menu_metatiles);
const MapLayer logo_layer = SCREEN_LAYER(logo_metatiles);

void art_build(void) {
    build_sprites();
    build_ground();
    build_screens();
}
