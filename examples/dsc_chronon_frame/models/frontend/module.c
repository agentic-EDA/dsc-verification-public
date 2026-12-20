#include <stdbool.h>
#include <stdint.h>

static int32_t dsce_pf_imin(int32_t a, int32_t b)
{
    return (a < b) ? a : b;
}

void dsce_pixel_frontend_subc(bool convert_rgb, unsigned bpc,
                              const uint16_t pixels[4], uint32_t result[4])
{
    int32_t co = 0;
    int32_t cg = 0;
    int32_t temporary_value = 0;
    int32_t half = (int32_t)(1u << (bpc - 1u));
    int32_t c;

    for (c = 0; c < 4; c++) {
        result[c] = (uint32_t)((0u & 0xffffu) << 16 | (uint32_t)pixels[c]);
    }

    if (convert_rgb) {
        co = (int32_t)pixels[0] - (int32_t)pixels[2];
        temporary_value = (int32_t)pixels[2] + (co >> 1);
        cg = (int32_t)pixels[1] - temporary_value;
        result[0] = (uint32_t)(temporary_value + (cg >> 1));

        if (bpc == 16u) {
            result[1] = (uint32_t)dsce_pf_imin(65535, ((co + 1) >> 1) + half);
            result[2] = (uint32_t)dsce_pf_imin(65535, ((cg + 1) >> 1) + half);
        } else {
            result[1] = (uint32_t)(co + 2 * half);
            result[2] = (uint32_t)(cg + 2 * half);
        }
    }
}
