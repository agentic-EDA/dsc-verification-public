#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

void dsce_pixel_frontend_subc(bool convert_rgb, unsigned bpc,
                             const uint16_t pixels[4], uint32_t result[4]);

__attribute__((visibility("default"))) void frontend_model(
    int bpc, int convert, int r, int g, int b, int p3,
    uint32_t *y, uint32_t *co, uint32_t *cg, uint32_t *lane3)
{
    if (bpc < 8 || bpc > 16 || convert < 0 || convert > 2 ||
        r < 0 || r > UINT16_MAX || g < 0 || g > UINT16_MAX ||
        b < 0 || b > UINT16_MAX || p3 < 0 || p3 > UINT16_MAX)
        abort();

    const uint16_t pixels[4] = {(uint16_t)r, (uint16_t)g, (uint16_t)b, (uint16_t)p3};
    uint32_t result[4];
    dsce_pixel_frontend_subc(convert != 0, (unsigned)bpc, pixels, result);
    *y = result[0];
    *co = result[1];
    *cg = result[2];
    *lane3 = result[3];
}
