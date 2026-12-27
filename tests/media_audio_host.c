/* The recording and playback half of the output, with the audio link's real state at its real addresses (Linux). */
#define _GNU_SOURCE 1
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <sys/mman.h>
__asm__(".macro dmb x:vararg\n.endm");
#define FROST_USB_AUDIO 1
#define FROST_IR_LINK 1
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#include "line_host.c"
/* The shared RAM and the registers the link touches; 0 if the computer has something there. */
API int media_map(void)
{
    static const uintptr_t at[]={0x1001E000u,0x4000C000u,0x40020000u,0xE0001000u};static int done;unsigned i;
    for(i=0;!done && i<4u;++i)
        if(mmap((void *)at[i],0x2000,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)!=(void *)at[i])return 0;
    done=1;return 1;
}
API void media_render(float l,float r,unsigned frame,unsigned off,unsigned valid,unsigned volume)
{
    int32_t left[64],right[64];unsigned i;FrostIrlState *s=FROST_IRL;
    s->frame_ok=valid;s->usb_direct_off=off;
    for(i=0;i<64;++i){left[i]=frost_output_pack(l);right[i]=frost_output_pack(r);
        FROST_MEDIA_PLAY[i]=frame;}
    fw_output_block(left,right,left_buffer+1,right_buffer+1,volume);
}
/* As the platform lays the blocks out (audio.h ABUF, in words): inL 0, inR 128, outL 256, outR 384, two halves of 64. */
API void media_render_dry(float l,float r,int in_a,int in_b,unsigned half)
{
    static uint32_t abuf[512];int32_t left[64],right[64];unsigned i;FROST_IRL->frame_ok=1;FROST_IRL->usb_direct_off=0;
    for(i=0;i<512;++i)abuf[i]=0x5a5a5a5au;
    for(i=0;i<64;++i){left[i]=frost_output_pack(l);right[i]=frost_output_pack(r);FROST_MEDIA_PLAY[i]=0x20002000u;
        abuf[64u*half+i]=(uint32_t)(in_a+(int)i*65536);abuf[128u+64u*half+i]=(uint32_t)in_b;}
    fw_output_block(left,right,abuf+256u+64u*half,abuf+384u+64u*half,65536);
}
API unsigned media_recorded(unsigned i){return FROST_MEDIA_RECORD[i];}
API int media_right(unsigned i){return (int32_t)right_buffer[i+1];}
/* Both frames of the exchange: one may be on the wire while a block is recorded. */
API void media_dma_sentinel(void){for(unsigned i=0;i<FROST_NAM_BUFFER/4u;++i)frost_nam_tx(0)[i]=frost_nam_tx(1)[i]=0xdeadbeefu;}
API unsigned media_dma_untouched(void)
{for(unsigned i=0;i<FROST_NAM_BUFFER/4u;++i)if(frost_nam_tx(0)[i]!=0xdeadbeefu || frost_nam_tx(1)[i]!=0xdeadbeefu)return 0;return 1;}
/* frost_media_output (one pass) against frost_media_output_careful: random blocks, each played by both from the same
 * state. Returns 0 when the outputs, the recording, the meter and the line's state agree in every bit. */
#ifndef MEDIA_REFERENCE
#define MEDIA_REFERENCE frost_media_output_careful
#endif
static uint32_t media_seed;
static uint32_t media_random(void){media_seed^=media_seed<<13;media_seed^=media_seed>>17;media_seed^=media_seed<<5;return media_seed;}
typedef struct {uint32_t out[512],record[64];FrostOutputMeter meter;FrostLineOutput line;float direct;} MediaResult;
static void media_play_block(void (*render)(const int32_t *,const int32_t *,volatile uint32_t *,volatile uint32_t *,uint32_t),
                             const int32_t *left,const int32_t *right,const uint32_t *abuf,unsigned half,uint32_t volume,MediaResult *r)
{
    unsigned i;memset(r,0,sizeof *r);memcpy(r->out,abuf,sizeof r->out);
    render(left,right,r->out+256u+64u*half,r->out+384u+64u*half,volume);
    for(i=0;i<64u;++i)r->record[i]=FROST_MEDIA_RECORD[i];
    r->meter=frost_output_meter;r->line=line_output;r->direct=FROST_IRL->usb_direct_gain;
}
static float media_sample(unsigned kind)
{
    static const float edge[]={0.0f,-0.0f,1.0f,-1.0f,0.99999994f,-0.99999994f,1.0000001f,-1.0000001f,15.0f,-15.0f,15.000001f,
        16.0f,-16.0f,16.000002f,-16.000002f,1e-40f,-1e-40f,32767.0f/32768.0f,-32767.5f/32768.0f,INFINITY,-INFINITY,NAN};
    const float noise=(float)(int32_t)media_random()*(1.0f/2147483648.0f);
    switch(kind){
    case 0:return 0.5f*noise;
    case 1:return 4.0f*noise;
    case 2:return 1e-6f*noise;
    case 3:return edge[media_random()%19u];                        /* everything a healthy chain can give, and more */
    case 4:return media_random()%200u?noise:edge[media_random()%22u];  /* now and then a fault */
    default:return 0.0f;
    }
}
/* seen: blocks that used the one pass, faulted, moved the volume, faded the direct sound, clipped, had a record mode. */
API unsigned media_compare(uint32_t seed,unsigned blocks,unsigned *seen)
{
    static uint32_t abuf[512];static MediaResult a,b;unsigned n,i;uint32_t volume=65536u,off=0,valid=1;
    const unsigned mode_before=frost_global_mode;
    media_seed=seed?seed:1u;
    for(n=0;n<blocks;++n){
        int32_t left[64],right[64];MediaResult start;
        const unsigned kind=media_random()%6u,stereo=media_random()%4u,half=n&1u;
        if(!(media_random()%40u))volume=(media_random()&1u)?media_random()%65537u:(media_random()&1u)?65536u:0u;
        if(!(media_random()%900u))volume=65537u;                    /* a wrong level latches */
        if(!(media_random()%20u))off^=1u;
        if(!(media_random()%30u))valid^=1u;
        if(!(media_random()%50u))frost_global_mode=media_random()%16u;
        if(line_output.flags && !(media_random()%4u)){line_output.flags=0;if(volume>65536u)volume=65536u;}
        if(!(media_random()%300u))frost_output_meter.frames=frost_output_meter.outside_unity=frost_output_meter.pcm_rails=UINT32_MAX-media_random()%100u;
        if(!line_output.flags && volume<=65536u && media_random()%3u)line_output.gain=volume;   /* the glide is over: loud blocks clip */
        if(!(media_random()%25u))frost_output_meter.peak=0.0f;         /* the website's meter read it */
        for(i=0;i<64u;++i){
            const float l=media_sample(kind),r=stereo==0u?l:stereo==1u?-l:stereo==2u?media_sample(kind):(i&7u?l:0.5f*l);
            left[i]=frost_output_pack(l);right[i]=frost_output_pack(r);FROST_MEDIA_PLAY[i]=(n>>5)&1u?media_random():0u;
        }
        for(i=0;i<512u;++i)abuf[i]=media_random();
        FROST_IRL->frame_ok=valid;FROST_IRL->usb_direct_off=off;
        start.meter=frost_output_meter;start.line=line_output;start.direct=FROST_IRL->usb_direct_gain;
        media_play_block(MEDIA_REFERENCE,left,right,abuf,half,volume,&a);
        frost_output_meter=start.meter;line_output=start.line;FROST_IRL->usb_direct_gain=start.direct;
        media_play_block(frost_media_output,left,right,abuf,half,volume,&b);
        if(memcmp(&a,&b,sizeof a)){frost_global_mode=mode_before;return n+1u;}
        if(seen){
            seen[0]+=!b.line.flags;seen[1]+=b.line.flags && !start.line.flags;seen[2]+=b.line.gain!=start.line.gain;
            seen[3]+=b.direct!=start.direct;seen[4]+=b.meter.pcm_rails!=start.meter.pcm_rails;seen[5]+=frost_global_mode>>2!=0u;
        }
    }
    frost_global_mode=mode_before;return 0;
}
