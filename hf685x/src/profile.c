/* Parameter widths in bits. The compact profile removes up to four
 * bits from the last three fields. */
#include "fixed.h"
int codec_get(void *p) { return ((int16_t *)p)[2]; }
int codec_version(void *p) { return ((int16_t *)p)[1]; }

void *codec_control(void *p,int compact,int reduction)
{
    uint16_t *v=p;
    v[0]=compact!=0;
    v[1]=1;
    if (compact) {
        if (reduction<0) reduction=0;
        if (reduction>4) reduction=4;
        v[3]=reduction;
        v[4]=5;
        v[5]=7;
        v[6]=5;
        v[7]=9;
        v[8]=7;
        v[9]=5;
        v[10]=reduction>=4 ? 3 : 4;
        v[11]=reduction>=3 ? 3 : 4;
        v[12]=reduction>=2 ? 1 : 3-reduction;
    } else {
        v[3]=0;
        v[4]=12;
        v[5]=8;
        v[6]=6;
        v[7]=62;
        for (int i=8;i<=12;i++) v[i]=0;
    }
    unsigned width=0;
    for (int i=4;i<=12;i++) width+=v[i];
    v[2]=width;
    return p;
}

int codec_configure(int profile,void *config,void *state)
{
    uint16_t *v=state;
    fill_samples(v,0,73);
    v[0]=1;
    v[1]=255;
    v[2]=15;
    v[6]=0x4027;
    v[64]=0x3333;
    v[65]=0x3800;
    codec_control(config,profile,0);
    return 0;
}
