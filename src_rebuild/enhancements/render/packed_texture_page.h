#pragma once
#include <cstddef>
#include <cstring>

// Permanent and special LEV pages store 256 x 256 four-bit texels back-to-front.
inline bool DecodePackedTexturePage(unsigned char *pixels, const unsigned char *data, size_t size) {
    size_t dest = 32768;
    while (dest && size) {
        const int code = *data++;
        --size;
        const size_t count = code < 128 ? code + 1 : 258 - code;
        const size_t bytes = code < 128 ? count : 1;
        if (count > dest || bytes > size) return false;
        if (code < 128) {
            for (size_t i = 0; i < count; ++i)
                pixels[--dest] = data[i];
        } else {
            dest -= count;
            std::memset(pixels + dest, *data, count);
        }
        data += bytes;
        size -= bytes;
    }
    return dest == 0;
}
