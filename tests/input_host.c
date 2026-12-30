#include "slot_protocol_host.c"
API float input_sample(int32_t q){frost_input_measure(&frost_input_meter,&q,1);return frost_input_float(q);}
/* The original meter, which updated memory for every sample: the reference for the block version. */
static void reference_count(uint32_t *n){if(*n!=UINT32_MAX)++*n;}
static float reference_sample(FrostInputMeter *m,int32_t q)
{
    uint32_t a=q<0?0u-(uint32_t)q:(uint32_t)q;
    reference_count(&m->frames);if(q)reference_count(&m->nonzero);
    if(q==2147483647 || q==(-2147483647-1))reference_count(&m->rails);
    if(q<m->minimum)m->minimum=q;if(q>m->maximum)m->maximum=q;if(a>m->peak)m->peak=a;
    return (float)q*4.656612873077392578125e-10f;
}
/* 1 when both versions leave the same meter and give the same floats, from any starting meter
 * (start: frames, peak, rails, nonzero, minimum, maximum). */
API unsigned input_matches_reference(const uint32_t *start,const int32_t *q,unsigned count)
{
    FrostInputMeter before,after;unsigned i;
    before.frames=start[0];before.peak=start[1];before.rails=start[2];before.nonzero=start[3];
    before.minimum=(int32_t)start[4];before.maximum=(int32_t)start[5];
    after=before;
    for(i=0;i<count;++i)if(reference_sample(&before,q[i])!=frost_input_float(q[i]))return 0;
    frost_input_measure(&after,q,count);
    return before.frames==after.frames && before.peak==after.peak && before.rails==after.rails
        && before.nonzero==after.nonzero && before.minimum==after.minimum && before.maximum==after.maximum;
}
API void input_inplace(uint8_t *p,unsigned n){frost_input_read(&frost_input_meter,frost_bench_mute,p,n,p);}
API void input_counts(uint32_t n){frost_input_meter.frames=frost_input_meter.rails=frost_input_meter.nonzero=n;}
API void input_empty(void){unsigned types[FROST_SLOT_COUNT],i;for(i=0;i<FROST_SLOT_COUNT;++i)types[i]=255;(void)frost_chain_configure(&frost_chain,types,FROST_SLOT_COUNT);}
API unsigned input_audio(const int32_t *p,unsigned blocks)
{int32_t left[64],right[64];unsigned i,b,before=reply_count;
 for(b=0;b<blocks;++b){fw_process(p,left,right);for(i=0;i<64;++i)if(left[i] || right[i])return 0;}
 return before==reply_count && frost_bench_mute;}
