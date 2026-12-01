// The few C library routines GCC may emit calls to, even in code that never
// calls them directly (struct copies, zero-initialized locals, loops it
// recognizes as strlen). Providing them here keeps newlib, and its license
// notices, out of every ROM. See docs/licensing.md.
//
// Compiled with -fno-builtin -fno-tree-loop-distribute-patterns so GCC does
// not turn these loops back into calls to the functions being defined.

#include <tonc_core.h>

#include <stddef.h>
#include <stdint.h>

// From this size on, word-aligned copies and fills go to libtonc's
// memcpy32() and memset32(): ARM code in IWRAM, eight words an instruction,
// several times as fast as tonccpy()'s and toncset()'s Thumb loops in ROM.
// Every ROM links both already (frame_end()'s OAM copy, the sprite table's
// reset). Below it the call into IWRAM costs what it saves.
#define WORDS_FROM 32

void* memcpy(void* restrict dst, const void* restrict src, size_t n);
void* memset(void* dst, int c, size_t n);
void* memmove(void* dst, const void* src, size_t n);
int memcmp(const void* a, const void* b, size_t n);
size_t strlen(const char* s);

// a * b in 64 bits, which Thumb code calls for every (int64_t)a * b: it has
// no long multiply (fx_mul(), random_range(), the VM's FXMUL). As ARM code it
// is one, and two short ones for the high words; libgcc's, written for
// Thumb, does six multiplies and costs about twice as much. In ROM: from
// IWRAM it would be reached through a veneer that costs what IWRAM saves.
long long __aeabi_lmul(long long a, long long b);
__attribute__((target("arm"))) long long __aeabi_lmul(long long a, long long b) {
    return (long long)((unsigned long long)a * (unsigned long long)b);
}

void* memcpy(void* restrict dst, const void* restrict src, size_t n) {
    if (n >= WORDS_FROM && (((uintptr_t)dst | (uintptr_t)src) & 3) == 0) {
        size_t words = n / 4;
        memcpy32(dst, src, words);
        if (n & 3)
            tonccpy((u8*)dst + words * 4, (const u8*)src + words * 4, n & 3);
        return dst;
    }
    return tonccpy(dst, src, n);
}

void* memset(void* dst, int c, size_t n) {
    if (n >= WORDS_FROM && ((uintptr_t)dst & 3) == 0) {
        size_t words = n / 4;
        memset32(dst, (u8)c * 0x01010101u, words);
        if (n & 3)
            toncset((u8*)dst + words * 4, (u8)c, n & 3);
        return dst;
    }
    return toncset(dst, (u8)c, n);
}

void* memmove(void* dst, const void* src, size_t n) {
    unsigned char* d = dst;
    const unsigned char* s = src;
    if (d <= s || d >= s + n)
        return tonccpy(dst, src, n); // tonccpy copies forward
    // Backward, in halfwords when everything is even: video memory stores 16
    // bits at a time, and a byte stored there lands in both halves of its
    // halfword. (tonccpy never stores a byte there either.)
    if ((((uintptr_t)dst | (uintptr_t)src | n) & 1) == 0) {
        u16* d16 = dst;
        const u16* s16 = src;
        for (size_t k = n / 2; k--;)
            d16[k] = s16[k];
        return dst;
    }
    while (n--)
        d[n] = s[n];
    return dst;
}

int memcmp(const void* a, const void* b, size_t n) {
    const unsigned char* x = a;
    const unsigned char* y = b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i])
            return x[i] - y[i];
    }
    return 0;
}

size_t strlen(const char* s) {
    const char* p = s;
    while (*p)
        p++;
    return (size_t)(p - s);
}
