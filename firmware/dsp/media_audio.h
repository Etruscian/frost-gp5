#include "firmware/protocol/media_audio.h"
/* Called after the finished stereo chain and before the listening master.
 * USB words use staging buffers outside the SPI DMA frames. The next early
 * IR exchange carries this recording block; playback was snapshotted before
 * that exchange began. No in-flight DMA buffer is modified here. */
/* The guitar of the block being output, before INPUT and the effects. The platform (audio.h) keeps the
 * finished input half 0x400 bytes before the output half of the same block and channel, and hands the
 * chain inL/2 - inR/2; that half is not written again until the next block has finished. */
#define FROST_MEDIA_DRY(out_left,out_right,i) \
    (((int32_t)(out_left)[(int)(i)-256]>>1)-((int32_t)(out_right)[(int)(i)-256]>>1))
/* Recording other than the two outputs as they are. REC WET+DRY: the effects in mono on the left, the dry
 * guitar on the right, sample-aligned. BALANCED: the mono signal on both channels (the right output is
 * its negative, and a mono mix of the recording would cancel). A latched line records silence.
 * In the dsp-data flash tail, so no existing function moves (see frost_media_output below). */
void frost_media_record_mode(volatile const uint32_t *out_left,volatile const uint32_t *out_right);
FROST_XCODE_TAIL_APPEND FROST_NOINLINE void frost_media_record_mode(volatile const uint32_t *out_left,volatile const uint32_t *out_right)
{
    unsigned i,mode=frost_global_mode;
    for(i=0;i<GP5_BLOCK;++i){
        /* the two outputs, as just recorded (16 bits each) */
        int32_t word=(int32_t)FROST_MEDIA_RECORD[i],l=(int16_t)word,r=word>>16,d;
        if(line_output.flags){FROST_MEDIA_RECORD[i]=0;continue;}
        if(!(mode&FROST_GLOBAL_BALANCED))l=(l+r)>>1;
        d=mode&FROST_GLOBAL_USB_DRY?FROST_MEDIA_DRY(out_left,out_right,i)>>16:l;
        FROST_MEDIA_RECORD[i]=(int32_t)(((uint32_t)l&0xffffu)|((uint32_t)d<<16));
    }
}
/* The output stage for every case, one step after the other: check, record, mix in the USB playback, volume, meter.
 * frost_media_output below gives the same result in one pass and calls this for a block it does not handle: a latched
 * line, a sample that is not a number, or one close to the chain's limit. tests/media_audio_host.c compares the two. */
void frost_media_output_careful(const int32_t *left,const int32_t *right,
                                volatile uint32_t *out_left,volatile uint32_t *out_right,uint32_t requested);
FROST_XCODE_AFTER_RODATA FROST_NOINLINE void frost_media_output_careful(const int32_t *left,const int32_t *right,
                                volatile uint32_t *out_left,volatile uint32_t *out_right,uint32_t requested)
{
    FrostIrlState *s=FROST_IRL;int32_t lmix[GP5_BLOCK],rmix[GP5_BLOCK];unsigned i;

    float g0=s->usb_direct_gain,target=1.0f;
    if(s->frame_ok && s->usb_direct_off)target=0.0f;
    for(i=0;i<GP5_BLOCK;++i){
        float l=frost_output_unpack(left[i]),r=frost_output_unpack(right[i]);
        uint32_t play=s->frame_ok?FROST_MEDIA_PLAY[i]:0u;
        float g=g0+(target-g0)*(float)(i+1u)*(1.0f/GP5_BLOCK);
        if(!(l>=-16.0f && l<=16.0f && r>=-16.0f && r<=16.0f))
            {frost_output_count(&frost_output_meter.invalid);frost_line_latch(&line_output,FROST_LINE_INVALID); }
        if(line_output.flags)l=r=0.0f;
        FROST_MEDIA_RECORD[i]=(int32_t)frost_media_record(l,r);
        l=l*g+frost_media_play(play,0);r=r*g+frost_media_play(play,1);
        /* A valid chain plus playback can exceed the chain-only envelope. */
        if(l>16.0f)l=16.0f;if(l< -16.0f)l=-16.0f;
        if(r>16.0f)r=16.0f;if(r< -16.0f)r=-16.0f;
        lmix[i]=frost_output_pack(l);rmix[i]=frost_output_pack(r);
    }
    s->usb_direct_gain=target;
    /* Fail the whole recording block closed, just as the line output does. */
    if(line_output.flags|(frost_global_mode>>2))frost_media_record_mode(out_left,out_right);   /* >>2 = BALANCED or USB_DRY */
    frost_line_render(&line_output,&frost_output_meter,lmix,rmix,out_left,out_right,GP5_BLOCK,requested);
}

#define FROST_MEDIA_EASY 15.0f   /* up to here a sample plus full-scale playback stays inside the +/-16 envelope */
#define FROST_MEDIA_RAIL 0.999999940395355224609375f   /* the largest float below 1 */

/* A loud sample: count it, and give the value for the converter. Same rules as frost_output_sample. */
static inline int32_t frost_media_loud(float y,uint32_t *over,uint32_t *rails)
{
    if(y>1.0f || y<-1.0f)++*over;
    if(y>=FROST_MEDIA_RAIL){++*rails;return 2147483520;}
    if(y<=-1.0f){++*rails;return -2147483647-1;}
    return (int32_t)(y*2147483648.0f);
}
static inline int32_t frost_media_convert(float y,float *peak,uint32_t *over,uint32_t *rails)
{
    const float level=__builtin_fabsf(y);

    if(level>*peak)*peak=level;
    if(level>=FROST_MEDIA_RAIL)return frost_media_loud(y,over,rails);
    return (int32_t)(y*2147483648.0f);
}
static inline uint32_t frost_media_add_count(uint32_t total,uint32_t more)
{return more>UINT32_MAX-total?UINT32_MAX:total+more;}

/* 9-slot work (2026-12-02): in LARGE, not dsp-data flash: it runs every block, and from flash its speed depended on
 * where other code landed there.
 * One pass over the block (2026-12-27). Nothing is stored in the meter or the line's state until the whole block is
 * done, so the careful version can still start from the beginning. */
FROST_LARGE_ONLY __attribute__((noinline)) static void frost_media_output(const int32_t *left,const int32_t *right,
                              volatile uint32_t *out_left,volatile uint32_t *out_right,uint32_t requested)
{
    FrostIrlState *s=FROST_IRL;
    const unsigned playing=s->frame_ok;
    const float direct_from=s->usb_direct_gain,direct_to=playing && s->usb_direct_off?0.0f:1.0f;
    float direct=direct_from,peak=frost_output_meter.peak;
    uint32_t gain=line_output.gain,frames=GP5_BLOCK,over=0,rails=0;
    float volume=(float)gain*(1.0f/65536.0f);
    unsigned i;

    if(line_output.flags || requested>65536u)goto careful;

    for(i=0;i<GP5_BLOCK;++i){
        float l=frost_output_unpack(left[i]),r=frost_output_unpack(right[i]);
        const uint32_t play=playing?FROST_MEDIA_PLAY[i]:0u;
        int32_t converted;

        if(!(__builtin_fabsf(l)<=FROST_MEDIA_EASY) || !(__builtin_fabsf(r)<=FROST_MEDIA_EASY))goto careful;

        /* The recording: before the volume and without the playback. */
        FROST_MEDIA_RECORD[i]=frost_media_record(l,r);

        /* The computer's sound, and the guitar's own, which the computer can switch off (over one block). */
        if(direct_from!=direct_to)direct=direct_from+(direct_to-direct_from)*(float)(i+1u)*(1.0f/GP5_BLOCK);
        l=l*direct+frost_media_play(play,0);
        r=r*direct+frost_media_play(play,1);

        /* The volume glides, four steps a sample. */
        if(gain!=requested){
            if(gain<requested)gain+=requested-gain<4u?requested-gain:4u;
            else gain-=gain-requested<4u?gain-requested:4u;
            volume=(float)gain*(1.0f/65536.0f);
        }

        converted=frost_media_convert(l*volume,&peak,&over,&rails);
        out_left[i]=(uint32_t)converted;
        if(frost_output_pack(l)!=frost_output_pack(r)){   /* mono is converted and counted once */
            converted=frost_media_convert(r*volume,&peak,&over,&rails);
            ++frames;
        }
        out_right[i]=(uint32_t)converted;
    }

    s->usb_direct_gain=direct_to;
    line_output.requested=requested;
    line_output.gain=gain;
    if(requested)line_output.opened=1;
    frost_output_meter.peak=peak;
    frost_output_meter.frames=frost_media_add_count(frost_output_meter.frames,frames);
    frost_output_meter.outside_unity=frost_media_add_count(frost_output_meter.outside_unity,over);
    frost_output_meter.pcm_rails=frost_media_add_count(frost_output_meter.pcm_rails,rails);
    if(frost_global_mode>>2)FROST_FAR(frost_media_record_mode)(out_left,out_right);   /* BALANCED or USB_DRY */
    return;
careful:
#if defined(__arm__) && defined(GP5_FIRMWARE)
    /* Only here to keep this function's length, so the hot code after it in LARGE stays where it was measured. */
    __asm__ volatile(".rept 18\n nop\n .endr");
#endif
    FROST_FAR(frost_media_output_careful)(left,right,out_left,out_right,requested);
}
#undef FROST_MEDIA_EASY
#undef FROST_MEDIA_RAIL
