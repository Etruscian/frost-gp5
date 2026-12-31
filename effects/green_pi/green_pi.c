#include "green_pi.h"
#include "../common/frost_dsp.h"
#include "../../engine/hot_code.h"
#include "../../engine/overlay_far_on.h"
/* GREEN PI: see green_pi.h. The first transistor stage at 48 kHz, the two with diodes at 96 kHz, then the tone network and the last transistor at 48 kHz.
 *
 * A stage is a transistor (collector resistor GP_RC, emitter resistor) with 470 k and 500 pF from collector to base; the
 * two clipping stages also have two diodes there, in series with 47 nF. Volts are relative to the resting point. With
 * w = base - collector, the current i through the feedback parts obeys
 *     w = (gain * input current - i * R),   R = what the feedback parts see,
 * so a backward Euler step leaves one equation in the diode voltage v: v + K*id(v) = r. K hardly changes, so its
 * solution is one table, gp_diode. When the collector would pass its resting distance to the supply or to ground, the
 * transistor no longer amplifies: the collector stays there and the feedback parts see only the base's resistors.
 *
 * The parts started from the schematic in green_pi.h. Their values here are that pedal's: fitted to a recording of a real one
 * at six settings of its knobs, most of them within 7 % of the schematic, the 0.1 uF capacitors 34 % above it. */
#define GP_FS2 (2.0f*FROST_FS)
#define GP_VOLTS 2.5f                 /* volts from the guitar for an input of 1.0 */
#define GP_POT 100e3f
#define GP_END 1.1e3f                 /* between the SUSTAIN pot and ground */
#define GP_RC 12.7e3f
#define GP_GM (1.0f/481.0f)          /* 390 ohm and the emitter's own 26 mV / 0.35 mA */
#define GP_BASE (1.0f/100e3f+GP_GM*(1.0f/300.0f))   /* the base resistor and the base current */
#define GP_GF (1.0f/470e3f)
#define GP_CF (478e-12f*GP_FS2)      /* a capacitor's conductance in a backward Euler step: C / T */
#define GP_CD (48.2e-9f*GP_FS2)
#define GP_CC (0.134e-6f*GP_FS2)
/* Where the transistors run out of volts, from their resting points. These five are fitted to a
 * simulation of the whole circuit with real transistor and diode equations. */
#define GP_HIGH 3.5f                  /* a collector's way up to the supply */
#define GP_LOW (-4.36f)               /* and down to its emitter */
#define GP_SAT 0.23f                  /* the base of a transistor that is fully on */
#define GP_LAST_LOW (-0.88f)          /* the same limits for the last transistor, at its base */
#define GP_LAST_HIGH 1.2f
#define GP_LAST (-9.09e3f/2.78e3f)       /* the last transistor: 10 k with the 100 k pot, over 2.7 k and its own emitter */
#define GP_ZT 25.3e3f                  /* what the third stage sees of the tone network */
/* v for r = 0..2 V in steps of 1/16 V: two diodes (2.82 nA, n 1.962), K = 19.5 k. The first 5 points are on the curve, for
 * quiet notes; the others lie a little beside it, so that the straight pieces between them stay within 1.1 mV of it. */
#define GP_HALF 32
static const float gp_diode[GP_HALF+1] FROST_XRODATA={
    0.000000f,0.062328f,0.124366f,0.185374f,0.243332f,0.295149f,0.335356f,0.365194f,0.387256f,0.404281f,0.417823f,
    0.428999f,0.438427f,0.446561f,0.453690f,0.460026f,0.465719f,0.470883f,0.475604f,0.479951f,0.483975f,0.487721f,
    0.491223f,0.494511f,0.497608f,0.500535f,0.503310f,0.505946f,0.508457f,0.510855f,0.513148f,0.515345f,0.517454f
};
typedef struct { float slope,at0; } FrostGreenPiLine;   /* a straight piece, over r * 16 + 32 */
/* line: from -2 V to 2 V. Above that, a curve up to 6 V and a line up to 16 V (more than any signal
 * reaches here), within 3 mV of the diodes'. */
static inline __attribute__((always_inline)) float gp_clip(const FrostGreenPiLine *line,float r)
{
    const float at=r*(0.5f*(float)GP_HALF)+(float)GP_HALF;const unsigned piece=(unsigned)(int)at;
    if(piece<2u*GP_HALF)return line[piece].at0+line[piece].slope*at;
    {const float a=__builtin_fabsf(r),f=a<6.0f?0.455832f+a*(0.036477f-0.0025715f*a):0.554816f+0.0052885f*a;return r<0.0f?-f:f;}
}
/* What a stage's resistors make of one step, for its source resistance and its collector's load. Worked out once a block, so
 * that a step is a few products. u: volts over the base's side. next: the volts over the next stage's source resistance one
 * step ago; to_next (amperes a volt) makes them the current that stage took from this collector. */
typedef struct {
    float wu,wi,wf;       /* w, the volts from base to collector, before the diodes: from u, next and the last w */
    float cu,ci,cw;       /* the collector, from u, next and w */
    float kw;             /* from r - v, the volts over the diodes' resistance, off w */
    float in;             /* the input capacitor's step, from u - base */
    float lu,lc,lf;       /* w again, for a collector at a limit; lc: from the collector's volts */
} FrostGreenPiCoef;
/* step: in 96 kHz steps. */
static inline __attribute__((always_inline)) void gp_coef(FrostGreenPiCoef *c,float source,float load,float to_next,float step)
{
    const float rs=1.0f/source,g=1.0f/(rs+GP_BASE),gain=1.0f+GP_GM*load,see=gain*g+load,cf=GP_CF/step,
        d=1.0f/(1.0f+see*(GP_GF+cf)),dl=1.0f/(1.0f+g*(GP_GF+cf)),back=g/see;
    c->wu=gain*g*rs*d;c->wi=load*d*to_next;c->wf=see*cf*d;
    c->cu=g*rs-back*gain*g*rs;c->ci=-back*load*to_next;c->cw=back-1.0f;
    c->kw=1.0f-1.0f/(see*d*GP_CD+1.0f);
    c->lu=g*rs*dl;c->lc=dl;c->lf=g*cf*dl;
    c->in=rs*step*(1.0f/GP_CC);
}
/* The first stage: volts in, the collector out. It has no diodes, so its transistor can reach its limits. */
static inline __attribute__((always_inline)) float gp_first(FrostGreenPiStage *s,const FrostGreenPiCoef *c,float x,float next)
{
    const float u=x-s->in;float w=c->wu*u+c->wf*s->fb+c->wi*next,vc=c->cu*u+c->ci*next+c->cw*w,vb=vc+w;
    if(__builtin_fabsf(vc-0.5f*(GP_HIGH+GP_LOW))>0.5f*(GP_HIGH-GP_LOW)){
        vc=vc>0.0f?GP_HIGH:GP_LOW;
        w=c->lu*u-c->lc*vc+c->lf*s->fb;
        vb=w+vc;
        if(vb>GP_SAT){vb=GP_SAT;w=vb-vc;}
    }
    s->in+=(u-vb)*c->in;s->fb=w;
    return vc;
}
/* A stage with diodes. They hold the collector within its limits. next: 0 when what follows is part of the load. */
static inline __attribute__((always_inline)) float gp_stage(FrostGreenPiStage *s,const FrostGreenPiCoef *c,float x,const float *next,const FrostGreenPiLine *line)
{
    const float u=x-s->in;float w=c->wu*u+c->wf*s->fb,vc=c->cu*u,r,v;
    if(next){w+=c->wi**next;vc+=c->ci**next;}
    r=w-s->di;v=gp_clip(line,r);w-=(r-v)*c->kw;
    vc+=c->cw*w;
    s->di=w-v;s->over=u-(vc+w);s->in+=s->over*c->in;s->fb=w;   /* the diodes' capacitor has what they do not */
    return vc;
}
static inline __attribute__((always_inline)) float gp_par(float a,float b){return a*b/(a+b);}
/* tiny states to exact zero, so silence stays silence */
#define gp_flush(v) do{if((v)<1e-15f && (v)>-1e-15f)(v)=0.0f;}while(0)
/* The tone network from the third collector to the last base: 20 k and 10 nF for the bass end of the pot, 3.9 nF and 22 k
 * for the treble end, bilinear at 48 kHz. c: b0 b1 b2 a1 a2. */
static inline __attribute__((always_inline)) void gp_tone(float *c,float tone)
{
    const float k=2.0f*FROST_FS,gt=1.0f/((1.0f-tone)*GP_POT+100.0f),gb=1.0f/(tone*GP_POT+100.0f),is=1.0f/(gt+gb+1.0f/75e3f),
        m=gt*gb*is,c3=3.72e-9f*k,c1=10.7e-9f*k,g3=1.0f/23e3f+gt-gt*gt*is,g1=1.0f/20.4e3f+gb-gb*gb*is,gi=1.0f/20.4e3f;
    /* (s c3 + g3) v3 - m v1 = s c3 x;  (s c1 + g1) v1 - m v3 = gi x;  base = (gt v3 + gb v1) is */
    const float a2=c3*c1,a1=c3*g1+c1*g3,a0=g3*g1-m*m,
        b2=gt*c3*c1,b1=gt*c3*g1+gb*m*c3+gb*gi*c3,b0=gt*m*gi+gb*gi*g3,n=1.0f/(a2+a1+a0),q=is*n;
    c[0]=(b2+b1+b0)*q;c[1]=2.0f*(b0-b2)*q;c[2]=(b2-b1+b0)*q;c[3]=2.0f*(a0-a2)*n;c[4]=(a2-a1+a0)*n;
}
/* The state in locals. In parts: a copy of all of it would be a call to memcpy, which a module cannot make. */
#define GP_COPY(to,from) do{(to).stage[0]=(from).stage[0];(to).stage[1]=(from).stage[1];(to).stage[2]=(from).stage[2];(to).rate=(from).rate;(to).end=(from).end;}while(0)
FROST_HOT FROST_NOINLINE FROST_OVL(greenpi) void frost_greenpi_block(void *state,const float *x,float *y,unsigned n,const float *p,const float *p_start)
{
    FrostGreenPi *s=(FrostGreenPi *)state;FrostGreenPi z;FrostGreenPiLine line[2*GP_HALF];unsigned i,j;
    (void)p_start;
    GP_COPY(z,*s);
    {   /* the three stages, at 48 kHz in y */
        const float su=p[0]*0.01f,below=su*GP_POT+GP_END,above=(1.0f-su)*GP_POT,wiper=below/(above+below),source2=10e3f+gp_par(above,below),
            pot_a=2.0f/((GP_POT+GP_END)*GP_CC),pot_d=wiper/(source2*GP_CC);
        FrostGreenPiCoef c1,c2,c3;
        {float last=0.0f;for(i=0;i<GP_HALF;++i){   /* a piece and its mirror image */
            const float v=gp_diode[i+1u],slope=v-last,at0=last-slope*(float)(GP_HALF+i);
            line[GP_HALF+i].slope=line[GP_HALF-1u-i].slope=slope;line[GP_HALF+i].at0=at0;
            line[GP_HALF-1u-i].at0=-at0-slope*(float)(2*GP_HALF);last=v;}}
        gp_coef(&c1,39e3f,gp_par(GP_RC,GP_POT+GP_END),0.5f*wiper/source2,2.0f);
        gp_coef(&c2,source2,GP_RC,1.0f/10e3f,1.0f);
        gp_coef(&c3,10e3f,gp_par(GP_RC,GP_ZT),0.0f,1.0f);
        for(i=0;i<n;++i){
            float h[2],a=gp_first(&z.stage[0],&c1,GP_VOLTS*x[i],z.stage[0].over)-z.end.pot;
            z.end.pot+=a*pot_a+z.stage[0].over*pot_d;
            a*=wiper;
            h[0]=0.5625f*(z.rate.up[0]+z.rate.up[1])-0.0625f*(a+z.rate.up[2]);h[1]=z.rate.up[0];
            z.rate.up[2]=z.rate.up[1];z.rate.up[1]=z.rate.up[0];z.rate.up[0]=a;
            z.stage[0].over=0.0f;
            for(j=0;j<2u;++j){
                h[j]=gp_stage(&z.stage[2],&c3,gp_stage(&z.stage[1],&c2,h[j],&z.stage[2].over,line),0,line);
                z.stage[0].over+=z.stage[1].over;
            }
            /* half-band decimation: -1 0 9 16 9 0 -1, summed as the samples come */
            {const float b=0.03125f*h[0],c=0.28125f*h[0];float *sum=z.rate.down;
             y[i]=sum[0]-b;sum[0]=sum[1]+c;sum[1]=sum[2]+c+0.5f*h[1];sum[2]=-b;}
        }
    }
    {   /* the tone network and the last transistor */
        float tone[5];const float a=frost_onepole(12.8f),out=GP_LAST*p[2]*0.01f;
        gp_tone(tone,p[1]*0.01f);
        for(i=0;i<n;++i){
            float v=y[i];const float o=tone[0]*v+z.end.tone[0];
            z.end.tone[0]=tone[1]*v-tone[3]*o+z.end.tone[1];z.end.tone[1]=tone[2]*v-tone[4]*o;
            v=frost_hp(&z.end.hp[0],o,a);
            if(__builtin_fabsf(v-0.5f*(GP_LAST_HIGH+GP_LAST_LOW))>0.5f*(GP_LAST_HIGH-GP_LAST_LOW))v=v>0.0f?GP_LAST_HIGH:GP_LAST_LOW;
            y[i]=out*frost_hp(&z.end.hp[1],v,a);
        }
    }
    gp_flush(z.stage[0].in);gp_flush(z.stage[0].fb);gp_flush(z.end.pot);gp_flush(z.end.hp[0]);gp_flush(z.end.hp[1]);
    for(i=1;i<3u;++i){gp_flush(z.stage[i].in);gp_flush(z.stage[i].fb);gp_flush(z.stage[i].di);}
    gp_flush(z.end.tone[0]);gp_flush(z.end.tone[1]);
    GP_COPY(*s,z);
}
FROST_HOT FROST_NOINLINE FROST_OVL(greenpi) float frost_greenpi_sample(FrostGreenPi *s,float x,const float *p)
{float y;frost_greenpi_block(s,&x,&y,1u,p,0);return y;}
void frost_greenpi_reset(FrostGreenPi *s){__builtin_memset(s,0,sizeof *s);}
#include "../../engine/overlay_far_off.h"
