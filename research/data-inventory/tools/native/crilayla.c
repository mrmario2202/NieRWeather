/* CRILAYLA decompressor (same algorithm as tools/cpk.py, for speed). Build:
   zig cc -O2 -target x86_64-windows-gnu -shared -o crilayla.dll crilayla.c */
#include <stdint.h>
#include <stddef.h>
#include <string.h>

typedef struct { const uint8_t *src; ptrdiff_t pos; uint32_t pool; int left; } br_t;

static inline uint32_t bits(br_t *b, int n) {
    uint32_t r = 0;
    while (n) {
        if (b->left == 0) {
            if (b->pos < 0) return r; /* corrupt input guard */
            b->pool = b->src[b->pos--];
            b->left = 8;
        }
        int take = n < b->left ? n : b->left;
        r = (r << take) | ((b->pool >> (b->left - take)) & ((1u << take) - 1));
        b->left -= take;
        n -= take;
    }
    return r;
}

/* returns output size (usize + 0x100) or negative on error */
__declspec(dllexport) int64_t crilayla_decompress(const uint8_t *src, size_t srclen, uint8_t *dst, size_t dstlen) {
    if (srclen < 0x110 || memcmp(src, "CRILAYLA", 8) != 0) return -1;
    uint32_t usize, hoff;
    memcpy(&usize, src + 8, 4);
    memcpy(&hoff, src + 12, 4);
    if ((size_t)usize + 0x100 > dstlen) return -2;
    if ((size_t)hoff + 0x10 + 0x100 > srclen) return -3;
    memcpy(dst, src + hoff + 0x10, 0x100);
    br_t b = { src, (ptrdiff_t)hoff + 0x10 - 1, 0, 0 };
    int64_t out_end = 0x100 + (int64_t)usize - 1;
    int64_t written = 0;
    static const int vle[4] = {2, 3, 5, 8};
    while (written < usize) {
        if (bits(&b, 1)) {
            int64_t ref = out_end - written + bits(&b, 13) + 3;
            int64_t length = 3;
            int maxed = 1;
            for (int i = 0; i < 4; i++) {
                uint32_t v = bits(&b, vle[i]);
                length += v;
                if (v != (1u << vle[i]) - 1) { maxed = 0; break; }
            }
            if (maxed) {
                uint32_t v;
                do { v = bits(&b, 8); length += v; } while (v == 255);
            }
            for (int64_t i = 0; i < length && written < usize; i++) {
                if (ref < 0 || ref >= (int64_t)dstlen) return -4;
                dst[out_end - written] = dst[ref];
                ref--;
                written++;
            }
        } else {
            dst[out_end - written] = (uint8_t)bits(&b, 8);
            written++;
        }
    }
    return (int64_t)usize + 0x100;
}
