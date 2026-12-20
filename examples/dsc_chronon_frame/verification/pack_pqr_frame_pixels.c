#include "vdo.h"
#include "utl.h"
#include "dsce_pixel_frontend.h"

#include <stdio.h>
#include <string.h>

static void emit(unsigned a, unsigned b, unsigned c, unsigned d)
{
    printf("%04x%04x%04x%04x\n", a, b, c, d);
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    const int native420 = !strcmp(argv[2], "native420");
    const int native422 = !strcmp(argv[2], "native422");
    const int simple422 = !strcmp(argv[2], "simple422");
    const int yuv444 = !strcmp(argv[2], "yuv444");
    if (!native420 && !native422 && !simple422 && !yuv444 && strcmp(argv[2], "rgb444")) return 2;
    pic_t *rgb = NULL;
    if (ppm_read(argv[1], &rgb) || !rgb || rgb->color != RGB || rgb->chroma != YUV_444 ||
        rgb->bits < 8 || rgb->bits > 16 || rgb->w % 2 || rgb->h % 2) return 3;

    if (!native420 && !native422 && !simple422 && !yuv444) {
        for (int y = 0; y < rgb->h; ++y)
            for (int x = 0; x < rgb->w; ++x)
                emit(rgb->data.rgb.r[y][x], rgb->data.rgb.g[y][x], rgb->data.rgb.b[y][x], 0);
        pdestroy(rgb);
        return ferror(stdout) ? 4 : 0;
    }

    pic_t *yuv = pcreate_ext(FRAME, YUV_HD, YUV_444, rgb->w, rgb->h, rgb->bits);
    rgb->alpha = 0;
    rgb2yuv(rgb, yuv);
    pic_t *pairs = NULL;
    pic_t *down = NULL;
    pic_t *samples = yuv;
    if (native420 || native422 || simple422) {
        pairs = pcreate_ext(FRAME, YUV_HD, YUV_422, rgb->w, rgb->h, rgb->bits);
        yuv_444_422(yuv, pairs);
        samples = pairs;
    }
    if (native420) {
        down = pcreate_ext(FRAME, YUV_HD, YUV_420, rgb->w, rgb->h, rgb->bits);
        yuv_422_420(pairs, down);
        samples = down;
    } else if (simple422) {
        dsce_pixel_frontend_simple422to444(pairs, yuv);
        samples = yuv;
    }

    for (int y = 0; y < samples->h; ++y) {
        const int packed = native420 || native422;
        for (int x = 0; x < (samples->w >> packed); ++x) {
            if (native420) {
                const unsigned chroma = y % 2 ? down->data.yuv.v[y/2][x] : down->data.yuv.u[y/2][x];
                emit(down->data.yuv.y[y][2*x], down->data.yuv.y[y][2*x+1], chroma, 0);
            } else if (native422) {
                emit(pairs->data.yuv.y[y][2*x], pairs->data.yuv.u[y][x],
                     pairs->data.yuv.v[y][x], pairs->data.yuv.y[y][2*x+1]);
            } else {
                emit(yuv->data.yuv.y[y][x], yuv->data.yuv.u[y][x], yuv->data.yuv.v[y][x], 0);
            }
        }
    }
    if (down) pdestroy(down);
    if (pairs) pdestroy(pairs);
    pdestroy(yuv);
    pdestroy(rgb);
    return ferror(stdout) ? 4 : 0;
}
