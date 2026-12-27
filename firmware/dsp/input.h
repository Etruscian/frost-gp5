#ifndef FROST_INPUT_H
#define FROST_INPUT_H
#include "engine/hot_code.h"
#include "firmware/protocol/input_wire.h"
#ifdef FROST_AUDIO_ADC
#if FROST_AUDIO_ADC != 1
#error FROST_AUDIO_ADC must be1 when enabled
#endif
#define FROST_AUDIO_SOURCE 2u
#else
#define FROST_AUDIO_SOURCE 1u
#endif
/* Measures the platform mono argument, not the individual ADC/DMA lanes. */
typedef struct {uint32_t frames,peak,rails,nonzero;int32_t minimum,maximum;} FrostInputMeter;
static void frost_input_init(FrostInputMeter *m)
{m->frames=m->peak=m->rails=m->nonzero=0;m->minimum=2147483647;m->maximum=(-2147483647-1);}
/* Counters stop at UINT32_MAX instead of wrapping: adding n here equals n single saturating steps. */
static uint32_t frost_input_add(uint32_t total,uint32_t more)
{return more>UINT32_MAX-total?UINT32_MAX:total+more;}
static uint32_t frost_input_magnitude(int32_t q){return q<0?0u-(uint32_t)q:(uint32_t)q;}
/* Meter a whole block. The meter in memory is updated once, at the end, with exactly the values that
 * one update per sample would leave there (tests/test_input.py compares the two). */
FROST_HOT FROST_CORE static void frost_input_measure(FrostInputMeter *m,const int32_t *input,unsigned count)
{
    const int32_t rail_low=-2147483647-1,rail_high=2147483647;
    int32_t lowest,highest;
    uint32_t nonzero=0,rails=0,peak;
    unsigned i;
    if(!count)return;
    lowest=highest=input[0];
    for(i=0;i<count;++i){
        int32_t q=input[i];
        if(q<lowest)lowest=q;
        if(q>highest)highest=q;
        if(q)++nonzero;
    }
    /* Only a block that reaches a rail can hold rail samples, so others skip this count. */
    if(lowest==rail_low || highest==rail_high){
        for(i=0;i<count;++i)if(input[i]==rail_low || input[i]==rail_high)++rails;
    }
    /* The largest magnitude in the block always belongs to its lowest or its highest sample. */
    peak=frost_input_magnitude(lowest);
    if(frost_input_magnitude(highest)>peak)peak=frost_input_magnitude(highest);
    m->frames=frost_input_add(m->frames,count);
    m->nonzero=frost_input_add(m->nonzero,nonzero);
    m->rails=frost_input_add(m->rails,rails);
    if(lowest<m->minimum)m->minimum=lowest;
    if(highest>m->maximum)m->maximum=highest;
    if(peak>m->peak)m->peak=peak;
}
/* Signed Q31 to binary32; INT32_MAX rounds to +1.0f. No integer negation,
 * signed overflow, division, allocation or IO, including INT32_MIN. */
FROST_HOT FROST_CORE static float frost_input_float(int32_t q){return (float)q*4.656612873077392578125e-10f;}
static void frost_input_read(const FrostInputMeter *m,unsigned mute,const uint8_t *p,unsigned n,uint8_t *reply)
{
    uint32_t v[11]={1,0,FROST_SLOT_BAD_FRAME};unsigned i;
    if(p && n>=12)v[1]=frost_wire_get32(p+8);
    if(p && n==12 && p[0]==0x36 && p[1]==0x7f && p[2]==12 && !p[3]){
        if(frost_wire_get32(p+4)!=1)v[2]=FROST_SLOT_BAD_VERSION;
        else if(!v[1])v[2]=FROST_SLOT_BAD_REQUEST_ID;
        else v[2]=FROST_SLOT_APPLIED;
    }
    if(v[2]==FROST_SLOT_APPLIED){
        v[3]=m->frames;v[4]=m->frames?(uint32_t)m->minimum:0;v[5]=m->frames?(uint32_t)m->maximum:0;
        v[6]=m->peak;v[7]=m->rails;v[8]=m->nonzero;v[9]=!!mute;v[10]=FROST_AUDIO_SOURCE;
    }
    reply[0]=0x36;reply[1]=0x7f;reply[2]=48;reply[3]=0;
    for(i=0;i<11;++i)frost_wire_put32(reply+4+4*i,v[i]);
}
#endif
