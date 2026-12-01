// voxel_bench: Voxel Valley's renderer timed, run headless by tools/bench.sh
// (not meant to be played).
//
// Draws the landscape (view.c) from 16 fixed eyes, around the world and at
// several heights and headings, at each of the three details with the fog on,
// in mGBA; logs the average CPU cycles a picture for each detail, and one
// number made of every pixel drawn, which tells whether a change to the
// renderer changed a picture. Deterministic for a given build; see
// docs/development.md.

#include "voxel.h"

#include "serval/debug.h"

#define BENCH_EYES 16

// The eye for picture `n`: a walk around the world, turning as it goes, up
// and down between 40 and 190 heights above the ground under it, the nose
// level, down and up. Every fourth one skims the ground with the nose up,
// where near hills are spans that reach above the top of the screen.
static Eye bench_eye(u32 n) {
    Eye eye = {.x = (600 + n * 197) * PLACE_ONE + PLACE_ONE / 3,
               .y = (420 + n * 331) * PLACE_ONE + PLACE_ONE / 5,
               .angle = (u16)(ANGLE_DEG(200) + n * 9973),
               .horizon = (int[]){44, 30, 60, HORIZON_MAX}[n % 4]};
    int above = n % 4 == 3 ? 10 : 40 + (int)(n % 4) * 50;
    eye.height = (terrain_height(eye.x, eye.y) + above) << 4;
    return eye;
}

// Every pixel of the picture just drawn, in one number.
static u32 picture_sum(u32 sum) {
    const u32* words = (const u32*)(const void*)surface_pixels();
    for (u32 col = 0; col < VIEW_COLS; col++) {
        for (u32 i = 0; i < VIEW_ROWS / 4; i++)
            sum = (sum << 5 | sum >> 27) ^ words[col * (SURFACE_W / 4) + i];
    }
    return sum;
}

int main(void) {
    serval_init();
    surface_begin();
    view_init();

    static const char* const names[DETAIL_COUNT] = {"FAST", "NORMAL", "FINE"};
    u32 average[DETAIL_COUNT];
    u32 sum = 0;
    for (int detail = 0; detail < DETAIL_COUNT; detail++) {
        view_set(detail, true);
        u32 total = 0;
        for (u32 n = 0; n < BENCH_EYES; n++) {
            Eye eye = bench_eye(n);
            frame_begin();
            view_draw(&eye, surface_pixels());
            frame_end();
            total += frame_cpu_cycles(); // the picture that just ended
            sum = picture_sum(sum);
        }
        average[detail] = total / BENCH_EYES;
    }
    debug_log(text_format("voxel: %d pictures each: %s avg %u cycles, %s %u, %s %u; pixels %x",
                          BENCH_EYES, names[0], average[0], names[1], average[1], names[2],
                          average[2], sum));

    if (!view_guard()) {
        debug_log("voxel: FAIL: a span was drawn past the top of the column's buffer");
        debug_exit(1);
    }
#ifdef SERVAL_GBA
    // The same pictures by view.c's C, which must be the same pixels.
    u32 plain = 0;
    for (int detail = 0; detail < DETAIL_COUNT; detail++) {
        view_set(detail, true);
        for (u32 n = 0; n < BENCH_EYES; n++) {
            Eye eye = bench_eye(n);
            frame_begin();
            view_draw_plain(&eye, surface_pixels());
            frame_end();
            plain = picture_sum(plain);
        }
    }
    if (plain != sum)
        debug_log(text_format("voxel: FAIL: the C columns' pixels are %x", plain));
    debug_exit(plain != sum);
#else
    debug_exit(0);
#endif
}
