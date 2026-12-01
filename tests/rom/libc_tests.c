// Tests for the engine's own memcpy/memset/memmove/memcmp (src/gba/libc.c)
// and its integer division (src/gba/divide.s).
// Calls go through volatile function pointers so GCC cannot inline builtins.

#include "../test.h"

#include <stdbool.h>
#include <stddef.h>

void* memcpy(void* restrict dst, const void* restrict src, size_t n);
void* memset(void* dst, int c, size_t n);
void* memmove(void* dst, const void* src, size_t n);
int memcmp(const void* a, const void* b, size_t n);
size_t strlen(const char* s);

static void* (*volatile p_memcpy)(void* restrict, const void* restrict, size_t) = memcpy;
static void* (*volatile p_memset)(void*, int, size_t) = memset;
static void* (*volatile p_memmove)(void*, const void*, size_t) = memmove;
static int (*volatile p_memcmp)(const void*, const void*, size_t) = memcmp;
static size_t (*volatile p_strlen)(const char*) = strlen;

static void fill_sequence(unsigned char* buf, unsigned n) {
    for (unsigned i = 0; i < n; i++)
        buf[i] = (unsigned char)i;
}

static void memcpy_copies_unaligned(void) {
    unsigned char src[40], dst[40] = {0};
    fill_sequence(src, sizeof src);
    p_memcpy(dst + 1, src + 3, 33);
    for (unsigned i = 0; i < 33; i++)
        CHECK(dst[1 + i] == src[3 + i]);
    CHECK(dst[0] == 0 && dst[34] == 0);
}

static void memset_fills_bytes(void) {
    unsigned char buf[37] = {0};
    p_memset(buf + 1, 0xAB, 35);
    CHECK(buf[0] == 0 && buf[36] == 0);
    for (unsigned i = 1; i <= 35; i++)
        CHECK(buf[i] == 0xAB);
}

static void memmove_handles_overlap(void) {
    unsigned char buf[32];
    fill_sequence(buf, sizeof buf);
    p_memmove(buf + 4, buf, 20); // forward overlap: copies backward
    for (unsigned i = 0; i < 20; i++)
        CHECK(buf[4 + i] == i);

    fill_sequence(buf, sizeof buf);
    p_memmove(buf, buf + 4, 20); // backward overlap
    for (unsigned i = 0; i < 20; i++)
        CHECK(buf[i] == 4 + i);
}

// An overlapping move upward inside video memory: stored a byte at a time,
// each byte would land in both halves of its halfword there. Even addresses
// and an even length move in halfwords.
static void memmove_backward_is_safe_in_video_memory(void) {
    unsigned short* tiles = (unsigned short*)0x06004000; // background tiles the tests don't show
    unsigned short saved[24];
    for (unsigned i = 0; i < 24; i++) {
        saved[i] = tiles[i];
        tiles[i] = (unsigned short)(0x1234 + i * 0x0101);
    }
    p_memmove(tiles + 4, tiles, 16 * 2);
    for (unsigned i = 0; i < 16; i++)
        CHECK(tiles[4 + i] == (unsigned short)(0x1234 + i * 0x0101));
    CHECK(tiles[20] == (unsigned short)(0x1234 + 20 * 0x0101)); // past the end: untouched
    for (unsigned i = 0; i < 24; i++)
        tiles[i] = saved[i];
}

static void zero_length_calls_touch_nothing(void) {
    unsigned char src[4] = {1, 2, 3, 4}, dst[4] = {9, 9, 9, 9};
    CHECK(p_memcpy(dst, src, 0) == dst);
    CHECK(p_memset(dst, 0, 0) == dst);
    CHECK(p_memmove(dst, src, 0) == dst);
    for (unsigned i = 0; i < 4; i++)
        CHECK(dst[i] == 9);
}

static void memmove_copies_forward_without_overlap(void) {
    unsigned char buf[32] = {0};
    fill_sequence(buf, 8);
    p_memmove(buf + 20, buf, 8); // dst after src, no overlap
    for (unsigned i = 0; i < 8; i++)
        CHECK(buf[20 + i] == i && buf[i] == i);
    CHECK(buf[19] == 0 && buf[28] == 0);
}

static void aligned_copies_handle_odd_tails(void) {
    // Word-aligned buffers with a length that isn't a multiple of 4: the
    // word loop, then a byte tail.
    unsigned int src_words[8], dst_words[8];
    unsigned char* src = (unsigned char*)src_words;
    unsigned char* dst = (unsigned char*)dst_words;
    fill_sequence(src, sizeof src_words);
    p_memset(dst, 0xEE, sizeof dst_words);
    p_memcpy(dst, src, 23);
    for (unsigned i = 0; i < 23; i++)
        CHECK(dst[i] == i);
    CHECK(dst[23] == 0xEE);

    p_memset(dst, 0x5A, 21);
    for (unsigned i = 0; i < 21; i++)
        CHECK(dst[i] == 0x5A);
    CHECK(dst[21] == 21 && dst[22] == 22 && dst[23] == 0xEE);
}

static void long_aligned_copies_take_words_then_a_tail(void) {
    // From 32 bytes, word-aligned calls go to memcpy32()/memset32() in IWRAM,
    // with the bytes past the last whole word done separately.
    unsigned int src_words[16], dst_words[16];
    unsigned char* src = (unsigned char*)src_words;
    unsigned char* dst = (unsigned char*)dst_words;
    fill_sequence(src, sizeof src_words);
    for (unsigned n = 32; n <= 47; n++) {
        CHECK(p_memset(dst, 0xEE, sizeof dst_words) == dst);
        CHECK(p_memcpy(dst, src, n) == dst);
        for (unsigned i = 0; i < n; i++)
            CHECK(dst[i] == i);
        CHECK(dst[n] == 0xEE);

        CHECK(p_memset(dst, 0x15A, n) == dst); // only the value's low byte
        for (unsigned i = 0; i < n; i++)
            CHECK(dst[i] == 0x5A);
        CHECK(dst[n] == 0xEE);
    }
    // An unaligned end of either keeps the byte path.
    p_memset(dst, 0xEE, sizeof dst_words);
    p_memcpy(dst, src + 1, 40);
    for (unsigned i = 0; i < 40; i++)
        CHECK(dst[i] == i + 1);
    CHECK(dst[40] == 0xEE);
}

static void memcmp_orders_bytes(void) {
    const unsigned char a[] = {1, 2, 3}, b[] = {1, 2, 4};
    CHECK(p_memcmp(a, a, 3) == 0);
    CHECK(p_memcmp(a, b, 3) < 0);
    CHECK(p_memcmp(b, a, 3) > 0);
}

static void strlen_counts_chars(void) {
    CHECK(p_strlen("") == 0);
    CHECK(p_strlen("serval") == 6);
}

// Integer division (src/gba/divide.s), called by the run-time ABI's names, as
// GCC does for / and %: a quotient in r0 and a remainder in r1, which is what
// a 64-bit return value's halves are.
unsigned long long __aeabi_uidivmod(unsigned a, unsigned b);
unsigned long long __aeabi_idivmod(int a, int b);
unsigned __aeabi_uidiv(unsigned a, unsigned b);
int __aeabi_idiv(int a, int b);

// The quotient and the remainder found a bit at a time, in C, without a
// division; b is not 0.
static unsigned reference_divide(unsigned a, unsigned b, unsigned* remainder) {
    unsigned q = 0, r = 0;
    for (int bit = 31; bit >= 0; bit--) {
        r = r << 1 | ((a >> bit) & 1);
        q <<= 1;
        if (r >= b) {
            r -= b;
            q |= 1;
        }
    }
    *remainder = r;
    return q;
}

static unsigned failed_divisions;

static void check_division(unsigned a, unsigned b) {
    unsigned r, q = reference_divide(a, b, &r);
    unsigned long long both = __aeabi_uidivmod(a, b);
    bool ok = (unsigned)both == q && (unsigned)(both >> 32) == r && __aeabi_uidiv(a, b) == q;

    // Signed: truncated toward zero, the remainder with the dividend's sign.
    unsigned ua = (int)a < 0 ? 0u - a : a, ub = (int)b < 0 ? 0u - b : b;
    q = reference_divide(ua, ub, &r);
    if ((int)(a ^ b) < 0)
        q = 0u - q;
    if ((int)a < 0)
        r = 0u - r;
    both = __aeabi_idivmod((int)a, (int)b);
    ok = ok && (unsigned)both == q && (unsigned)(both >> 32) == r &&
         (unsigned)__aeabi_idiv((int)a, (int)b) == q;
    failed_divisions += !ok;
}

static unsigned division_seed;

// A number of 1 to 32 bits, so quotients of every length come up.
static unsigned random_operand(void) {
    division_seed = division_seed * 1664525u + 1013904223u;
    unsigned bits = 1 + (division_seed >> 27);
    division_seed = division_seed * 1664525u + 1013904223u;
    return division_seed >> (32 - bits);
}

static void division_matches_a_bit_by_bit_one(void) {
    static const unsigned edges[] = {
        0,       1,         2,          3,          7,          9,          10,         255,
        256,     257,       0x7FFF,     0x8000,     0xFFFF,     0x10000,    0x10001,    0xFFFFFF,
        1 << 24, 0x1000001, 0x7FFFFFFE, 0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFE, 0xFFFFFFFF,
    };
    failed_divisions = 0;
    for (unsigned i = 0; i < sizeof edges / sizeof edges[0]; i++) {
        for (unsigned k = 1; k < sizeof edges / sizeof edges[0]; k++) // 0x80000000 / -1 included
            check_division(edges[i], edges[k]);
    }
    CHECK(failed_divisions == 0);
    division_seed = 12345;
    for (unsigned n = 0; n < 1500; n++) {
        unsigned a = random_operand(), b = random_operand();
        check_division(a, b ? b : 1);
        check_division(0u - a, b ? b : 1);
    }
    CHECK(failed_divisions == 0);
}

// Nothing traps: the largest quotient of the dividend's sign, 0 for 0 / 0,
// and no remainder.
static void division_by_zero_returns_the_largest_quotient(void) {
    CHECK(__aeabi_uidivmod(5, 0) == 0xFFFFFFFFu);
    CHECK(__aeabi_uidivmod(0, 0) == 0);
    CHECK(__aeabi_idivmod(5, 0) == 0x7FFFFFFFu);
    CHECK(__aeabi_idivmod(-5, 0) == 0x80000000u);
    CHECK(__aeabi_idivmod(0, 0) == 0);
}

// The compiler's own calls, from Thumb code and from ARM code (to which the
// routines must return in its state).
static volatile int division_operands[4] = {-1000, 7, 1000000, 37};

static void operators_divide_from_thumb_code(void) {
    CHECK(division_operands[0] / division_operands[1] == -142);
    CHECK(division_operands[0] % division_operands[1] == -6);
    CHECK((unsigned)division_operands[2] / (unsigned)division_operands[3] == 27027);
    CHECK((unsigned)division_operands[2] % (unsigned)division_operands[3] == 1);
}

__attribute__((target("arm"), noinline)) static int divided_in_arm_code(unsigned* unsigned_sum) {
    *unsigned_sum = (unsigned)division_operands[2] / (unsigned)division_operands[3] +
                    (unsigned)division_operands[2] % (unsigned)division_operands[3];
    return division_operands[0] / division_operands[1] +
           division_operands[0] % division_operands[1];
}

static void operators_divide_from_arm_code(void) {
    unsigned unsigned_sum = 0;
    CHECK(divided_in_arm_code(&unsigned_sum) == -148);
    CHECK(unsigned_sum == 27028);
}

static unsigned division_cycles(void) {
    volatile unsigned short* timers = (volatile unsigned short*)0x04000108; // timers 2 and 3
    unsigned hi, lo;
    do {
        hi = timers[2];
        lo = timers[0];
    } while (hi != timers[2]);
    return hi << 16 | lo;
}

// What the routines are for: a division with a short quotient (100 / 7 here)
// in about 190 cycles, where libgcc's, ARM code in ROM, takes about 290. In
// optimized builds: the operands' loads are part of what is timed.
static void a_short_division_is_fast(void) {
    static volatile int operands[2] = {100, 7};
    volatile int quotient = 0;
    unsigned t0 = division_cycles();
    for (int k = 0; k < 64; k++)
        quotient = operands[0] / operands[1];
    unsigned each = (division_cycles() - t0) / 64;
    CHECK(quotient == 14);
#ifdef __OPTIMIZE__
    CHECK(each < 250);
#else
    (void)each;
#endif
}

TEST_SUITE(libc_tests, "libc", {"memcpy_copies_unaligned", memcpy_copies_unaligned},
           {"division_matches_a_bit_by_bit_one", division_matches_a_bit_by_bit_one},
           {"division_by_zero_returns_the_largest_quotient",
            division_by_zero_returns_the_largest_quotient},
           {"operators_divide_from_thumb_code", operators_divide_from_thumb_code},
           {"operators_divide_from_arm_code", operators_divide_from_arm_code},
           {"a_short_division_is_fast", a_short_division_is_fast},
           {"memset_fills_bytes", memset_fills_bytes},
           {"memmove_handles_overlap", memmove_handles_overlap},
           {"memmove_backward_is_safe_in_video_memory", memmove_backward_is_safe_in_video_memory},
           {"zero_length_calls_touch_nothing", zero_length_calls_touch_nothing},
           {"memmove_copies_forward_without_overlap", memmove_copies_forward_without_overlap},
           {"aligned_copies_handle_odd_tails", aligned_copies_handle_odd_tails},
           {"long_aligned_copies_take_words_then_a_tail",
            long_aligned_copies_take_words_then_a_tail},
           {"memcmp_orders_bytes", memcmp_orders_bytes},
           {"strlen_counts_chars", strlen_counts_chars});
