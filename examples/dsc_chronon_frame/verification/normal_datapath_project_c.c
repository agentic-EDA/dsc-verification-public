/* Field projections from the pinned DSC project C model. */
#include "vdo.h"
#include "utl.h"

#include "slang_abi.h"
#include "dsce_ich.h"
#include "dsce_pixel_frontend.h"
#include "dsce_rate_control.h"
#include "project_qlevel_tables.h"

#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int unpack(const char *hex, void *target, size_t bytes) {
    if (strlen(hex) != 2*bytes || bytes%4) return 0;
    for (size_t offset = 0; offset < bytes; offset += 4) {
        char part[9] = {0}, *end;
        memcpy(part,hex+offset*2,8);
        uint32_t v=(uint32_t)strtoul(part,&end,16);
        if (*end) return 0;
        memcpy((char*)target+offset,&v,4);
    }
    return 1;
}

static int frontend(FILE *in) {
    unsigned bpc, rgb, pixel[4];
    char tag[100];
    while (fscanf(in,"%99s %u %u %u %u %u %u",tag,&bpc,&rgb,pixel,pixel+1,pixel+2,pixel+3)==7) {
        if (bpc < 8 || bpc > 16 || rgb > 1) return 0;
        if (rgb) {
            dsc_cfg_t cfg={0};
            cfg.slice_width=1;
            cfg.slice_height=1;
            pic_t *ip=pcreate_ext(FRAME,RGB,YUV_444,1,1,bpc);
            pic_t *op=pcreate_ext(FRAME,YUV_HD,YUV_444,1,1,bpc);
            ip->data.rgb.r[0][0]=pixel[0];
            ip->data.rgb.g[0][0]=pixel[1];
            ip->data.rgb.b[0][0]=pixel[2];
            dsce_pixel_frontend_rgb2ycocg(ip,op,&cfg);
            pixel[0]=op->data.yuv.y[0][0];
            pixel[1]=op->data.yuv.u[0][0];
            pixel[2]=op->data.yuv.v[0][0];
            pdestroy(ip);
            pdestroy(op);
        }
        printf("%s %u %u %u %u\n",tag,pixel[0],pixel[1],pixel[2],pixel[3]);
    }
    return feof(in);
}

static int index_of(int index) {
    return index<0 ? 0 : index>31 ? 31 : index;
}

static int ich(unsigned enable, unsigned query, const cfg_t *hw, const work_t *work) {
    /* The registered vectors exercise the first line, 8 bpc and natural history. */
    if (hw->bits_per_component!=8 || hw->native_420 || hw->native_422 || work->y ||
        work->x<3 || work->x>64 || work->sample_index<0 || work->sample_index>=3 ||
        work->s.numComponents!=3 || work->s.primaryQp<0 || work->s.primaryQp>15) return 0;
    dsc_cfg_t cfg={0};
    cfg.bits_per_component=hw->bits_per_component;
    cfg.dsc_version_minor=hw->dsc_version_minor;
    cfg.slice_width=hw->slice_width;
    cfg.pic_width=hw->pic_width;
    int valid[32], within[MAX_PIXELS_PER_GROUP]={0};
    unsigned int pixels[NUM_COMPONENTS][32];
    dsc_history_t history={.valid=valid};
    int out_idx=work->s.ichLookup[work->sample_index];
    unsigned int out_pixel[NUM_COMPONENTS];
    for (unsigned c=0;c<NUM_COMPONENTS;++c) {
        out_pixel[c]=work->s.ichPixels[work->sample_index][c];
        history.pixels[c]=pixels[c];
        for (unsigned n=0;n<32;++n) pixels[c][n]=work->s.history_pixel[c][n];
    }
    memcpy(valid,work->s.history_valid,sizeof(valid));
    memcpy(within,work->s.origWithinQerr,sizeof(within));
    if (enable && !query) {
        dsce_io_UpdateHistoryElement input={
            .isEncoder=1,.history=history,.hPos=work->x,.vPos=0,
            .ichSelected=work->s.ichSelected,.prevIchSelected=work->s.prevIchSelected,
            .pixelsInGroup=3,.numComponents=3,.sliceWidth=work->s.sliceWidth,
        };
        for (int x=work->x-3;x<work->x;++x) {
            unsigned int recon[NUM_COMPONENTS];
            for (unsigned c=0;c<NUM_COMPONENTS;++c)
                recon[c]=work->m.curr[c][index_of(x-work->base+16)];
            dsce_ich_update_history_element(&cfg,&input,recon);
        }
    } else if (enable) {
        enum { LINE = 96 };
        int original[NUM_COMPONENTS][LINE];
        dsce_io_IsOrigWithinQerr input={
            .history=history,.vPos=0,.pixelsInGroup=3,.numComponents=3,.sliceWidth=work->s.sliceWidth,
            .quantTableLuma=qlevel_luma_8bpc,.quantTableChroma=qlevel_chroma_8bpc,
        };
        memcpy(input.origWithinQerr,within,sizeof(within));
        for (unsigned c=0;c<NUM_COMPONENTS;++c) {
            input.cpntBitDepth[c]=work->s.cpntBitDepth[c];
            input.origLine[c]=original[c];
            for (int i=0;i<LINE;++i)
                original[c][i]=work->m.orig[c][index_of(i-PADDING_LEFT-work->base)];
        }
        int hit=dsce_ich_is_orig_within_qerr(&cfg,&input,work->x,0,work->s.primaryQp,work->sample_index);
        memcpy(within,input.origWithinQerr,sizeof(within));
        if (hit) {
            unsigned int orig[NUM_COMPONENTS]={0};
            for (unsigned c=0;c<3;++c) orig[c]=original[c][work->x+PADDING_LEFT];
            dsce_io_PickBestHistoryValue pick={
                .history=history,.pixelsInGroup=3,.numComponents=3,.sliceWidth=work->s.sliceWidth,.vPos=0,
            };
            out_idx=dsce_ich_pick_best_history_value(&cfg,&pick,work->x,orig);
            dsce_io_HistoryLookup lookup={
                .history=history,.pixelsInGroup=3,.numComponents=3,.sliceWidth=work->s.sliceWidth,
            };
            dsce_ich_history_lookup(&cfg,&lookup,out_idx,out_pixel,work->x,1,0);
        }
    }
    printf(" %d %d",out_idx,within[work->sample_index]);
    for (unsigned c=0;c<NUM_COMPONENTS;++c) printf(" %u",out_pixel[c]);
    for (unsigned n=0;n<32;++n) printf(" %d",valid[n]);
    for (unsigned c=0;c<NUM_COMPONENTS;++c)
        for (unsigned n=0;n<32;++n) printf(" %u",pixels[c][n]);
    return 1;
}

static int rate(unsigned operation, const cfg_t *hw, const work_t *work) {
    dsc_cfg_t cfg={
        .bits_per_pixel=hw->bits_per_pixel,.slice_width=hw->slice_width,.slice_height=hw->slice_height,
        .vbr_enable=hw->vbr_enable,.chunk_size=hw->chunk_size,.initial_scale_value=hw->initial_scale_value,
        .scale_decrement_interval=hw->scale_decrement_interval,.scale_increment_interval=hw->scale_increment_interval,
        .first_line_bpg_ofs=hw->first_line_bpg_ofs,.second_line_bpg_ofs=hw->second_line_bpg_ofs,
        .nfl_bpg_offset=hw->nfl_bpg_offset,.nsl_bpg_offset=hw->nsl_bpg_offset,.slice_bpg_offset=hw->slice_bpg_offset,
        .initial_xmit_delay=hw->initial_xmit_delay,.second_line_ofs_adj=hw->second_line_ofs_adj,
        .final_offset=hw->final_offset,.rc_model_size=hw->rc_model_size,
    };
    const state_t *s=&work->s;
    if (operation==2) {
        if (s->chunkCount<0 || s->chunkCount>=64) return 0;
        int sizes[64]={0};
        dsce_io_RemoveBitsEncoderBuffer input={
            .isEncoder=1,.bufferFullness=s->bufferFullness,.bpgFracAccum=s->bpgFracAccum,
            .numBitsChunk=s->numBitsChunk,.chunkCount=s->chunkCount,.bitsClamped=s->bitsClamped,
            .chunkSizes=sizes,.chunkPixelTimes=s->chunkPixelTimes,.sliceWidth=s->sliceWidth,
        };
        dsce_rate_control_remove_bits_encoder_buffer(&cfg,&input);
        printf(" %d %d %d %d %d %d",input.bufferFullness,input.bpgFracAccum,input.numBitsChunk,input.chunkCount,
              input.bitsClamped,input.chunkPixelTimes);
    } else if (operation==0) {
        dsce_io_CalcFullnessOffset input={
            .rcXformOffset=s->rcXformOffset,.throttleFrac=s->throttleFrac,.currentScale=s->currentScale,
            .scaleAdjustCounter=s->scaleAdjustCounter,.pixelCount=s->pixelCount,.prevPixelCount=s->prevPixelCount,
            .rcOffsetClampEnable=s->rcOffsetClampEnable,.scaleIncrementStart=s->scaleIncrementStart,
            .pixelsInGroup=s->pixelsInGroup,.secondOffsetApplied=s->secondOffsetApplied,
        };
        int scale=0,bpg=0;
        dsce_rate_control_calc_fullness_offset(&cfg,&input,work->y,s->groupCount,&scale,&bpg);
        printf(" %d %d %d %d %d %d",input.currentScale,input.scaleAdjustCounter,input.rcXformOffset,
               input.throttleFrac,scale,bpg);
    } else return 0;
    return 1;
}

int main(int argc,char **argv) {
    if (argc!=3) return 2;
    FILE *in=fopen(argv[2],"r");
    if (!in) return 3;
    if (strcmp(argv[1],"frontend")==0) {
        int okay=frontend(in);
        fclose(in);
        return okay ? 0 : 4;
    }
    char tag[100],cfghex[849],workhex[7969];
    cfg_t config;
    work_t request;
    unsigned enable,aux,unused;
    int scanned;
    while ((scanned=fscanf(in,"%99s %u %u %u %848s %7968s",tag,&enable,&aux,&unused,cfghex,workhex))==6) {
        if (!unpack(cfghex,&config,sizeof(config)) || !unpack(workhex,&request,sizeof(request))) return 5;
        printf("%s",tag);
        int ok=1;
        if (strcmp(argv[1],"ich")==0) ok=ich(enable,aux,&config,&request);
        else if (strcmp(argv[1],"rate")==0 && enable) ok=rate(aux,&config,&request);
        if (!ok) return 6;
        putchar('\n');
    }
    const int okay=scanned==EOF && !ferror(in);
    fclose(in);
    return okay ? 0 : 7;
}
