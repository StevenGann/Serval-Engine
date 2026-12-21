// The screens and the night's flow: the title, the night itself with its HUD
// and its events, the level-up menu, the pause, the end and the results, and
// the records kept in save memory.

#include "game.h"

typedef enum {
    TITLE,
    PLAYING,
    LEVELUP, // the world stands still behind the menu
    PAUSED,
    ENDING, // the serval is down, or dawn has come: a moment before the results
    RESULTS,
} State;

// Where the serval starts, in world pixels: further from 0 than a night's
// running at full speed (35,000 pixels), and a multiple of the grass's 512.
#define WORLD_START 65536
#define FADE_STEP 2   // brightness per frame: 8 frames from black to normal
#define DAWN_NEAR 300 // the second the sky starts to pale
#define MENU_WAIT 20  // frames before a menu takes A: it opens in mid-run
#define LOSE_FRAMES 90
#define DAWN_FRAMES 150
#define DEMO_AFTER 600 // frames the title waits before the game plays itself
#define DEMO_PICK 50   // frames the demo looks at a level-up menu
#define DEMO_ROW 16

// Text styles (text_set_style): TEXT_NORMAL white, TEXT_HIGHLIGHT yellow, and
// these two, set in game_init().
#define TEXT_LABEL 2 // pale blue: the HUD's labels, what an upgrade does
#define TEXT_ALERT 3 // red

// Text rows.
#define HUD_ROW 1
#define MESSAGE_ROW 3
#define PANEL_COL 3 // the panel's inside: columns 3 to 26, rows 4 to 16
#define PANEL_ROW 4
#define PANEL_COLS 24
#define PANEL_ROWS 13

bool demo;
int night_frames, night_seconds;
int kills;
int level, xp;
u8 upgrades[PROWL_UPGRADES];
u8 foe_slots[MAX_ENT], glimmer_slots[MAX_ENT], thorn_slots[MAX_ENT];
u8 fx_slots[MAX_ENT], pickup_slots[MAX_ENT];
int foe_count, glimmer_count, thorn_count, fx_count, pickup_count;

static State state;
static int state_timer;
static bool won;          // ENDING, RESULTS: the serval saw the dawn
static bool new_best;     // RESULTS
static int pending;       // level-ups whose menu is still to open
static u8 offer[3];       // LEVELUP: the upgrades to choose from
static int offer_count;   //
static int cursor;        //
static int message_timer; // frames the message under the HUD stays
static int shake;         // frames of camera shake left
static int title_x;       // TITLE: how far the grass has drifted
static int demo_timer;    // LEVELUP in the demo: frames until it picks
static int fade = SCREEN_BRIGHTNESS_MIN;
static int flash_level; // a white flash fading out (dawn)
static bool fading_out;
static void (*next_screen)(void);
static int shown_level, shown_time, shown_kills, shown_bar;
static bool show_load; // SELECT: the frame's load, under the field
static u32 load_peak;

// --- Records -------------------------------------------------------------------

// One small struct in slot 0, tagged with a version to raise whenever the
// struct changes: save_read() then reports an older save as another version,
// and the game starts from no records.
#define RECORDS_SLOT 0
#define RECORDS_VERSION 1
static ProwlRecords records;

static void records_load(void) {
    if (save_read(RECORDS_SLOT, &records, sizeof records, RECORDS_VERSION) != SAVE_OK)
        records = (ProwlRecords){0};
}

// --- Entities ------------------------------------------------------------------

u32 spawn(u32 components, u16 sprite, int w, int h, FIXED cx, FIXED cy, s16 depth) {
    Entity e = entity_create(C_POS | C_SPR | components);
    if (e == ENTITY_NONE)
        return MAX_ENT;
    u32 i = entity_index(e);
    pos_x[i] = cx - FX(w) / 2;
    pos_y[i] = cy - FX(h) / 2;
    body_w[i] = (u8)w;
    body_h[i] = (u8)h;
    spr_id[i] = sprite;
    spr_depth[i] = depth;
    return i;
}

// Each kind's slots, listed at the start of the frame. ecs_gather scans the
// pool in IWRAM, about a quarter of what an ECS_FOR_EACH costs from ROM.
static void gather(void) {
    foe_count = (int)ecs_gather(C_FOE, foe_slots);
    glimmer_count = (int)ecs_gather(C_GLIMMER, glimmer_slots);
    thorn_count = (int)ecs_gather(C_THORN, thorn_slots);
    fx_count = (int)ecs_gather(C_FX, fx_slots);
    pickup_count = (int)ecs_gather(C_PICKUP, pickup_slots);
}

void gain_xp(int amount) {
    xp += amount;
    while (xp >= prowl_xp_need(level)) {
        xp -= prowl_xp_need(level);
        level++;
        pending++;
    }
}

void shake_screen(int frames) {
    shake = int_max(shake, frames);
}

// The camera keeps the serval in the middle. The grass repeats for ever and
// nothing else is on a map, so the camera has no edge to stop at. A shake
// moves it a pixel or two in a fixed pattern (not random: the same input must
// play the same game everywhere).
static void follow_camera(void) {
    static const s8 shake_x[8] = {2, -2, 1, -1, 2, 0, -2, 1};
    static const s8 shake_y[8] = {1, 0, -1, 1, 0, -1, 1, 0};
    int dx = 0, dy = 0;
    if (shake > 0) {
        shake--;
        dx = shake_x[shake % 8];
        dy = shake_y[shake % 8];
    }
    camera_set(fx_to_int(player_x()) - SCREEN_W / 2 + dx,
               fx_to_int(player_y()) - SCREEN_H / 2 + dy);
}

// --- Fades and blending --------------------------------------------------------

// Fades to black, then calls show() to set up the next screen, which fades in.
static void fade_to(void (*show)(void)) {
    next_screen = show;
    fading_out = true;
}

// Once per frame, right after frame_begin(), so a whole frame has the new
// brightness. A fade wins over dawn's white flash.
static void update_brightness(void) {
    if (fading_out) {
        fade = int_max(fade - FADE_STEP, SCREEN_BRIGHTNESS_MIN);
        if (fade == SCREEN_BRIGHTNESS_MIN) {
            fading_out = false;
            next_screen();
        }
    } else {
        fade = int_min(fade + FADE_STEP, 0);
    }
    if (flash_level > 0)
        flash_level--;
    screen_set_brightness(fade < 0 ? fade : flash_level);
}

// In the night: moonlight and the pounce's ring (SPRITE_BLEND) are added to
// the grass behind them.
static void blend_glow(void) {
    screen_set_blend(0, LAYER_BACKGROUND | LAYER_BACKDROP, 16, 16);
}

// Behind a panel: the night shows dimly through it.
static void blend_panel(void) {
    screen_set_blend(LAYER_FOREGROUND, LAYER_BACKGROUND | LAYER_SPRITES | LAYER_BACKDROP, 13, 4);
}

// --- The HUD --------------------------------------------------------------------

static void message(const char* text, int style, int frames) {
    text_set_style(style);
    text_print_centered(MESSAGE_ROW, text);
    text_set_style(TEXT_NORMAL);
    message_timer = frames;
}

static void hud_labels(void) {
    text_set_style(TEXT_LABEL);
    text_print(1, HUD_ROW, "LV");
    text_print(21, HUD_ROW, "FOES");
    text_set_style(TEXT_NORMAL);
    shown_level = shown_time = shown_kills = shown_bar = -1;
}

// The level, the time left until dawn and the foes beaten, rewritten only
// when they change; the bar across the top fills toward the next level.
static void draw_hud(void) {
    int left = PROWL_NIGHT - night_seconds;
    if (level != shown_level)
        text_print(4, HUD_ROW, text_format("%-3d", shown_level = level));
    if (left != shown_time) {
        shown_time = left;
        text_print(13, HUD_ROW, text_format("%d:%02d", left / 60, left % 60));
    }
    if (kills != shown_kills)
        text_print(25, HUD_ROW, text_format("%4d", shown_kills = kills));
    int bar = xp * XP_BAR_W / prowl_xp_need(level);
    if (bar != shown_bar)
        art_xp_bar(shown_bar = bar);
    if (message_timer > 0 && --message_timer == 0)
        text_clear_area(0, MESSAGE_ROW, TEXT_COLS, 1);

    // SELECT shows the frame's load: the CPU now and its peak since it was
    // switched on, in percent of a frame; the live entities; the hardware
    // sprites and the draws lost to the hardware's limits (should stay 0).
    if (button_pressed(BUTTON_SELECT)) {
        show_load = !show_load;
        load_peak = 0;
        sprite_stats_scanlines(show_load); // its cost shows in the load
        text_clear_area(0, 18, TEXT_COLS, 2);
    }
    if (show_load) {
        u32 p = frame_cpu_permille();
        load_peak = p > load_peak ? p : load_peak;
        SpriteStats st = sprite_stats();
        text_print(
            1, 18,
            text_format("CPU %3u.%u  PEAK %3u.%u", p / 10, p % 10, load_peak / 10, load_peak % 10));
        text_print(1, 19,
                   text_format("ENT %3u  SPR %3u  LOST %u ", ecs_count(0), st.drawn,
                               st.dropped + st.untransformed + st.cut_short));
    }
}

// --- The level-up menu ----------------------------------------------------------

static const char* const upgrade_names[PROWL_UPGRADES + 1] = {
    [PROWL_CLAWS] = "CLAWS",       [PROWL_THORNS] = "THORNS", [PROWL_FIREFLIES] = "FIREFLIES",
    [PROWL_MOONBEAM] = "MOONBEAM", [PROWL_POUNCE] = "POUNCE", [PROWL_PAWS] = "SWIFT PAWS",
    [PROWL_EARS] = "KEEN EARS",    [PROWL_FUR] = "THICK FUR", [PROWL_FISH] = "A FISH",
};

// What the next level of an upgrade brings (at most 20 characters).
static const char* const upgrade_text[PROWL_UPGRADES + 1][PROWL_MAX_LEVEL] = {
    [PROWL_CLAWS] = {"A SWIPE AHEAD", "SHARPER", "BEHIND YOU TOO", "FASTER, SHARPER",
                     "A WIDER SWIPE"},
    [PROWL_THORNS] = {"AT THE NEAREST FOE", "TWO THORNS", "THEY PIERCE", "THREE THORNS",
                      "FOUR, SHARPER"},
    [PROWL_FIREFLIES] = {"ONE CIRCLES YOU", "TWO FIREFLIES", "THREE, HOTTER", "FOUR, WIDER",
                         "FIVE, HOTTER"},
    [PROWL_MOONBEAM] = {"STRIKES A FOE", "TWO STRIKES", "STRONGER, SOONER", "THREE STRIKES",
                        "FOUR, STRONGER"},
    [PROWL_POUNCE] = {"A SHOCK RING", "A WIDER RING", "MORE OFTEN", "WIDER, HARDER",
                      "WIDEST, HARDEST"},
    [PROWL_PAWS] = {"RUN FASTER", "RUN FASTER", "RUN FASTER", "RUN FASTER", "RUN FASTER"},
    [PROWL_EARS] = {"GLIMMERS FROM AFAR", "FROM FURTHER", "FROM FURTHER", "FROM FURTHER",
                    "FROM FURTHER"},
    [PROWL_FUR] = {"+20 HEALTH, ARMOUR", "+20 HEALTH, ARMOUR", "+20 HEALTH, ARMOUR",
                   "+20 HEALTH, ARMOUR", "+20 HEALTH, ARMOUR"},
    [PROWL_FISH] = {"HEALS 30"},
};

static int option_row(int n) {
    return PANEL_ROW + 3 + 4 * n;
}

static void draw_menu(void) {
    for (int n = 0; n < offer_count; n++) {
        int u = offer[n], row = option_row(n);
        int next = u == PROWL_FISH ? 1 : upgrades[u] + 1;
        text_set_style(n == cursor ? TEXT_HIGHLIGHT : TEXT_NORMAL);
        text_print(PANEL_COL + 3, row, n == cursor ? ">" : " ");
        text_print(PANEL_COL + 4, row,
                   u == PROWL_FISH ? upgrade_names[u]
                   : next == 1     ? text_format("%s  NEW", upgrade_names[u])
                                   : text_format("%s  LV %d", upgrade_names[u], next));
        text_set_style(TEXT_LABEL);
        text_print(PANEL_COL + 4, row + 1, upgrade_text[u][next - 1]);
    }
    text_set_style(TEXT_NORMAL);
}

// An upgrade's picture beside its name: its own sprite, shrunk or enlarged to
// 16 x 16, above the panel (which is in front of ordinary sprites).
static void draw_icon(int u, int x, int y) {
    const u16 above = SPRITE_ABOVE_FOREGROUND;
    switch (u) {
    case PROWL_CLAWS:
        sprite_draw_ex(SPR_CLAWS, 1, x - 8, y - 8, 0, FX_ONE / 2, FX_ONE / 2, above);
        break;
    case PROWL_THORNS:
        sprite_draw_ex(SPR_THORN, 0, x + 4, y + 4, 0, FX(2), FX(2), above);
        break;
    case PROWL_FIREFLIES:
        sprite_draw(SPR_FIREFLY, 0, x, y, above);
        break;
    case PROWL_MOONBEAM:
        sprite_draw_ex(SPR_BEAM, BEAM_FOOT, x, y - 8, 0, FX_ONE / 2, FX_ONE / 2, above);
        break;
    case PROWL_POUNCE:
        sprite_draw_ex(SPR_RING, 0, x - 24, y - 24, 0, FX_ONE / 4, FX_ONE / 4, above);
        break;
    case PROWL_PAWS:
        sprite_draw(SPR_ICON_PAWS, 0, x, y, above);
        break;
    case PROWL_EARS:
        sprite_draw(SPR_ICON_EARS, 0, x, y, above);
        break;
    case PROWL_FUR:
        sprite_draw(SPR_ICON_FUR, 0, x, y, above);
        break;
    default:
        sprite_draw(SPR_FISH, 0, x, y, above);
        break;
    }
}

static void open_menu(void) {
    state = LEVELUP;
    pending--;
    offer_count = prowl_offer(upgrades, random_u32(), offer);
    cursor = 0;
    state_timer = MENU_WAIT;
    demo_timer = DEMO_PICK;
    map_load(&menu_layer);
    blend_panel();
    text_clear_area(0, MESSAGE_ROW, TEXT_COLS, 1);
    message_timer = 0;
    text_set_style(TEXT_HIGHLIGHT);
    text_print_centered_in(PANEL_COL, PANEL_COLS, PANEL_ROW + 1,
                           text_format("LEVEL %d!  CHOOSE", level - pending));
    text_set_style(TEXT_NORMAL);
    draw_menu();
    button_repeat_reset(); // a direction held from the run doesn't move the cursor
    psg_play(SND_LEVEL);
}

static void close_panel(void) {
    text_clear_area(PANEL_COL, PANEL_ROW, PANEL_COLS, PANEL_ROWS);
    map_load(&hud_layer);
    blend_glow();
}

static void update_menu(void) {
    if (state_timer > 0)
        state_timer--;
    int move = (button_repeat(BUTTON_DOWN) ? 1 : 0) - (button_repeat(BUTTON_UP) ? 1 : 0);
    if (move && offer_count > 1) {
        cursor = (cursor + move + offer_count) % offer_count;
        draw_menu();
        psg_play(SND_MOVE);
    }
    bool pick = state_timer == 0 && button_pressed(BUTTON_A);
    if (demo && --demo_timer == 0) { // the demo takes any of them
        cursor = random_range(0, offer_count - 1);
        pick = true;
    }
    if (pick) {
        int u = offer[cursor];
        if (u == PROWL_FISH) {
            player_heal(PROWL_FISH_HEAL);
        } else {
            upgrades[u]++;
            if (u == PROWL_FUR) // the new health comes filled
                player_heal(prowl_max_hp(upgrades[u]) - prowl_max_hp(upgrades[u] - 1));
        }
        psg_play(SND_PICK);
        close_panel();
        if (pending > 0)
            open_menu();
        else
            state = PLAYING;
    }
}

// --- Screens ----------------------------------------------------------------------

static void print_time(int col, int row, int seconds) {
    text_print(col, row, text_format("%d:%02d", seconds / 60, seconds % 60));
}

static void show_title(void) {
    state = TITLE;
    state_timer = 0;
    demo = false;
    ecs_reset();
    shake = 0;
    title_x = 0;
    camera_set(WORLD_START, WORLD_START);
    art_dawn(0);
    map_load(&logo_layer);
    screen_set_blend(0, 0, 0, 0);
    text_clear();
    text_set_style(TEXT_LABEL);
    text_print_centered(6, "SURVIVE UNTIL DAWN");
    text_set_style(TEXT_NORMAL);
    text_print_centered(16, "D-PAD: RUN   START: PAUSE");
    if (records.nights) {
        text_set_style(TEXT_LABEL);
        text_print_centered(18, text_format("BEST %d:%02d  LEVEL %d  FOES %d", records.seconds / 60,
                                            records.seconds % 60, records.level, records.kills));
        if (records.dawns)
            text_print_centered(19, text_format("DAWNS SEEN: %d", records.dawns));
        text_set_style(TEXT_NORMAL);
    }
    if (!psg_music_playing())
        psg_music_play(&night_song);
}

static void begin_night(void) {
    state = PLAYING;
    ecs_reset();
    night_frames = night_seconds = 0;
    kills = xp = pending = 0;
    level = 1;
    for (int u = 0; u < PROWL_UPGRADES; u++)
        upgrades[u] = 0;
    upgrades[PROWL_CLAWS] = 1;
    foes_reset();
    drops_reset();
    weapons_reset();
    gather(); // nothing: the counts start at zero
    player_spawn(FX(WORLD_START), FX(WORLD_START));
    shake = 0;
    follow_camera();
    art_dawn(0);
    map_load(&hud_layer);
    blend_glow();
    text_clear();
    hud_labels();
    load_peak = 0;
    message("SURVIVE UNTIL DAWN", TEXT_HIGHLIGHT, 150);
    if (!demo) // the demo goes on with the title's tune
        psg_music_play(&night_song);
}

static void start_night(void) {
    // Every night differs, and the same input plays the same night on the GBA
    // and the web: random_entropy() depends only on the buttons pressed so far.
    random_seed(random_entropy());
    psg_play(SND_START);
    fade_to(begin_night);
}

// The night is over, one way or the other: a moment to see it, then the results.
static void end_night(bool dawn) {
    state = ENDING;
    won = dawn;
    state_timer = dawn ? DAWN_FRAMES : LOSE_FRAMES;
    weapons_reset(); // no swipe left hanging in the air
    vel_x[player] = vel_y[player] = 0;
    spr_frame[player] = 0; // standing, and not caught in mid-blink by a last bite
    spr_flags[player] = facing_left ? SPRITE_FLIP_H : 0;
    psg_music_stop();
    if (dawn) {
        foes_flee();
        art_dawn(256);
        flash_level = 16; // a white flash, fading
        message("DAWN!", TEXT_HIGHLIGHT, DAWN_FRAMES);
        psg_play(SND_DAWN);
    } else {
        puff(player_x(), player_y());
        spr_flags[player] |= SPRITE_HIDDEN;
        message("THE NIGHT WINS", TEXT_ALERT, LOSE_FRAMES);
        psg_play(SND_LOSE);
    }
}

static void show_results(void) {
    state = RESULTS;
    state_timer = 30;
    new_best = prowl_records_add(&records, night_seconds, kills, level, won);
    save_write(RECORDS_SLOT, &records, sizeof records, RECORDS_VERSION);
    map_load(&menu_layer);
    blend_panel();
    text_clear_area(0, MESSAGE_ROW, TEXT_COLS, 1);
    text_set_style(won ? TEXT_HIGHLIGHT : TEXT_ALERT);
    text_print_centered_in(PANEL_COL, PANEL_COLS, PANEL_ROW + 1,
                           won ? "YOU SAW THE DAWN" : "THE NIGHT WINS");
    text_set_style(TEXT_LABEL);
    text_print(PANEL_COL + 5, PANEL_ROW + 4, "TIME");
    text_print(PANEL_COL + 5, PANEL_ROW + 6, "LEVEL");
    text_print(PANEL_COL + 5, PANEL_ROW + 8, "FOES");
    text_set_style(TEXT_NORMAL);
    print_time(PANEL_COL + 14, PANEL_ROW + 4, night_seconds);
    text_print(PANEL_COL + 14, PANEL_ROW + 6, text_format("%d", level));
    text_print(PANEL_COL + 14, PANEL_ROW + 8, text_format("%d", kills));
    if (new_best) {
        text_set_style(TEXT_HIGHLIGHT);
        text_print_centered_in(PANEL_COL, PANEL_COLS, PANEL_ROW + 10, "A NEW BEST!");
        text_set_style(TEXT_NORMAL);
    }
    text_print_centered_in(PANEL_COL, PANEL_COLS, PANEL_ROW + 12, "PRESS START");
}

// --- Each frame --------------------------------------------------------------------

// What a second brings: a flock, a ring, a giant, the dawn.
static void on_second(void) {
    ProwlEvent event = prowl_event(night_seconds);
    foes_event(event);
    switch (event) {
    case PROWL_EVENT_BATS:
        message("A FLOCK OF BATS!", TEXT_ALERT, 120);
        psg_play(SND_FLOCK);
        break;
    case PROWL_EVENT_RING:
        message("THEY CLOSE IN!", TEXT_ALERT, 120);
        psg_play(SND_FLOCK);
        break;
    case PROWL_EVENT_GIANT_RAT:
    case PROWL_EVENT_GIANT_SCORPION:
        message(event == PROWL_EVENT_GIANT_RAT ? "A GIANT RAT!" : "A GIANT SCORPION!", TEXT_ALERT,
                180);
        shake_screen(16);
        psg_play(SND_GIANT);
        break;
    case PROWL_EVENT_DAWN:
        end_night(true);
        break;
    default:
        if (night_seconds == DAWN_NEAR)
            message("THE SKY PALES...", TEXT_HIGHLIGHT, 150);
        break;
    }
}

// Everything that moves. `night` is false once the night has ended: nothing
// new comes and no weapon fires, but what is there plays on.
static void update_world(bool night) {
    gather();
    if (night)
        player_update();
    if (night || !won)
        foes_update();
    if (night)
        weapons_update();
    sys_movement();
    sys_animate();
    drops_update();
    follow_camera();
}

static void update_playing(void) {
    if (button_pressed(BUTTON_START) && !demo) {
        state = PAUSED;
        psg_music_pause(); // silent, and holding its place
        psg_play(SND_PAUSE);
        text_print_centered(9, "PAUSED");
        return;
    }
    update_world(true);
    night_frames++;
    // The last minute: the grass pales toward daybreak, a step every 8 frames.
    if (night_seconds >= DAWN_NEAR && night_frames % 8 == 0)
        art_dawn((night_frames - DAWN_NEAR * 60) * 256 / ((PROWL_NIGHT - DAWN_NEAR) * 60));
    if (night_frames % 60 == 0) {
        night_seconds++;
        on_second();
    }
    if (state != PLAYING) // dawn
        return;
    if (hp == 0)
        end_night(false);
    else if (pending > 0)
        open_menu();
}

static void update_title(void) {
    // The grass drifts by under a serval running on the spot.
    state_timer++;
    if (state_timer % 2 == 0)
        title_x++;
    camera_set(WORLD_START + title_x, WORLD_START);
    if (state_timer / 30 % 2)
        text_print_centered(14, "PRESS START");
    else
        text_clear_area(0, 14, TEXT_COLS, 1);
    if (button_pressed(BUTTON_START)) {
        start_night();
    } else if (state_timer == DEMO_AFTER) {
        // Nobody is playing: the game shows itself, until a button is pressed.
        demo = true;
        random_seed(random_entropy());
        fade_to(begin_night);
    }
}

void game_init(void) {
    screen_set_brightness(SCREEN_BRIGHTNESS_MIN); // black while loading; the title fades in
    art_build();
    sprite_table_set(sprite_table, SPRITE_COUNT);
    sprite_group_load(&sprite_group);
    tileset_load(&tileset);
    psg_table_set(sound_table, SOUND_COUNT);
    text_set_shadow(true); // readable over the grass and the horde
    text_set_style_color(TEXT_LABEL, COLOR_RGB(150, 200, 255), COLOR_RGB(0, 0, 24));
    text_set_style_color(TEXT_ALERT, COLOR_RGB(255, 90, 80), COLOR_RGB(40, 0, 0));
    records_load();
    camera_set(WORLD_START, WORLD_START); // before the grass loads, so it is drawn there
    map_load(&ground_layer);
    show_title();
}

void game_frame(void) {
    update_brightness();
    if (demo && state != TITLE && !fading_out) {
        if (button_pressed(BUTTON_START | BUTTON_A | BUTTON_B)) {
            psg_play(SND_PAUSE);
            fade_to(show_title);
        } else if (frame_count() % 64 == 0) {
            text_print_centered(DEMO_ROW, "DEMO - PRESS START");
        } else if (frame_count() % 64 == 40) {
            text_clear_area(0, DEMO_ROW, TEXT_COLS, 1);
        }
    }
    if (!fading_out) {
        switch (state) {
        case TITLE:
            update_title();
            break;
        case PLAYING:
            update_playing();
            break;
        case LEVELUP:
            update_menu();
            break;
        case PAUSED:
            if (button_pressed(BUTTON_START)) {
                state = PLAYING;
                psg_play(SND_PAUSE);
                psg_music_resume(); // where it stopped
                text_clear_area(0, 9, TEXT_COLS, 1);
            }
            break;
        case ENDING:
            update_world(false);
            if (--state_timer == 0) {
                if (demo) // a demo's night counts for nothing
                    fade_to(show_title);
                else
                    show_results();
            }
            break;
        case RESULTS:
            if (state_timer > 0)
                state_timer--;
            else if (button_pressed(BUTTON_START | BUTTON_A))
                fade_to(show_title);
            break;
        }
    }

    // Drawing. Sprites drawn by hand come first, so they are in front; then
    // every entity, higher spr_depth in front (game.h lists the depths).
    if (state == TITLE) {
        // The serval at twice its size (the 32 x 32 art's middle at 120, 84).
        sprite_draw_ex(SPR_SERVAL, (u8)(1 + state_timer / 3 % GALLOP_FRAMES), SCREEN_W / 2 - 16, 68,
                       0, FX(2), FX(2), 0);
    } else {
        if (state == LEVELUP)
            for (int n = 0; n < offer_count; n++)
                draw_icon(offer[n], (PANEL_COL + 1) * 8 - 4, option_row(n) * 8);
        draw_hud();
        if (state != RESULTS) {
            if (hp > 0)
                player_draw();
            weapons_draw();
        }
    }
    sys_render_by_depth();
}
