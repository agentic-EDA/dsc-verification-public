#include "dsce_pred_quant_recon.h"
#include "project_qlevel_tables.h"

#include <stdio.h>

int main(void) {
    int bpc, native420, c, d0, d1, qp;
    const int *luma[] = {qlevel_luma_8bpc, qlevel_luma_10bpc, qlevel_luma_12bpc,
                         qlevel_luma_14bpc, qlevel_luma_16bpc};
    const int *chroma[] = {qlevel_chroma_8bpc, qlevel_chroma_10bpc, qlevel_chroma_12bpc,
                           qlevel_chroma_14bpc, qlevel_chroma_16bpc};
    int status;
    while ((status=scanf("%d %d %d %d %d %d",&bpc,&native420,&c,&d0,&d1,&qp))==6) {
        if (bpc<8 || bpc>16 || bpc%2 || c<0 || c>=4 || qp<0 || qp>=2*bpc) return 2;
        dsc_cfg_t cfg = {.bits_per_component=bpc,.native_420=native420,.dsc_version_minor=2};
        dsce_io_MapQpToQlevel state = {
            .cpntBitDepth={d0,d1,d1,d0},.quantTableLuma=luma[(bpc-8)/2],.quantTableChroma=chroma[(bpc-8)/2],
        };
        const int result=dsce_pred_quant_recon_map_qp_to_qlevel(&cfg,&state,qp,c);
        printf("%d %d %d %d %d %d %d\n",bpc,native420,c,d0,d1,qp,result);
    }
    return status==EOF ? 0 : 3;
}
