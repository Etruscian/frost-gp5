#ifndef FROST_GREENPI_H
#define FROST_GREENPI_H
/* GREEN PI ("GREEN PI FUZZ"): the green Russian Big Muff Pi, modelled from its circuit, part by part, over the whole
 * range of its three knobs. BIG PI (effects/extras) is the simpler sketch of the same family and stays as it is.
 *
 * Parts: Kit Rae's trace of the "Tall Font" Green Russian (version 7C), bigmuffpage.com, part 3. Reviews of the small
 * reissue describe it as that circuit with BC547 transistors; its own values have not been traced here.
 *
 * SUSTAIN and VOLUME are the pedal's linear 100 k pots, 0..100 from end to end: VOLUME is not the other drives' LEVEL,
 * and 100 is far above unity, as on the pedal. TONE 0 is the bass end. 
 * An input of 1.0 counts as 2.5 V from the guitar: measured on a GP-5 with its output and input wired to a real pedal,
 * at INPUT +0 dB. With that one number the model follows that pedal within 0.9 dB on average, at seven settings of its knobs. */
typedef struct { float in,fb,di,over; } FrostGreenPiStage;   /* volts on its input, feedback and diode capacitors, and over its source resistance (stage 0: over the next stage's, two steps summed) */
typedef struct {
    FrostGreenPiStage stage[3];
    struct {
        float up[3];           /* the second stage's last inputs, for the step to 96 kHz */
        float down[3];         /* sums of the third stage's last outputs, for the step back to 48 kHz */
    } rate;
    struct {
        float pot;             /* the capacitor before the SUSTAIN pot */
        float tone[2];         /* tone network (biquad) */
        float hp[2];           /* the capacitors before and after the last transistor */
    } end;
} FrostGreenPi;
void frost_greenpi_reset(FrostGreenPi *s);
float frost_greenpi_sample(FrostGreenPi *s,float x,const float *p);
void frost_greenpi_block(void *state,const float *x,float *y,unsigned n,const float *p,const float *p_start);   /* settled block entry */
#endif
