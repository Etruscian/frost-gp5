#include "green_pi.h"
#include "../common/frost_dsp.h"
#include "../../engine/hot_code.h"
#include "../../engine/overlay_far_on.h"
/* GREEN PI: see green_pi.h. Three transistor stages at 96 kHz, then the tone network and the last transistor at 48 kHz.
 *
 * A stage is a transistor (collector resistor GP_RC, emitter resistor) with 470 k and 500 pF from collector to base; the
 * two clipping stages also have two diodes there, in series with 47 nF. Volts are relative to the resting point. With
 * w = base - collector, the current i through the feedback parts obeys
 *     w = (gain * input current - i * R),   R = what the feedback parts see,
 * so a backward Euler step leaves one equation in the diode voltage v: v + K*id(v) = r. K hardly changes, so its
 * solution is one table, gp_diode. When the collector would pass its resting distance to the supply or to ground, the
 * transistor no longer amplifies: the collector stays there and the feedback parts see only the base's resistors. */
#define GP_FS2 (2.0f*FROST_FS)
#define GP_POT 100e3f
#define GP_RC 12e3f
#define GP_GM (1.0f/465.0f)          /* 390 ohm and the emitter's own 26 mV / 0.35 mA */
#define GP_BASE (1.0f/100e3f+GP_GM*(1.0f/300.0f))   /* the base resistor and the base current */
#define GP_GF (1.0f/470e3f)
#define GP_CF (500e-12f*GP_FS2)      /* a capacitor's conductance in a backward Euler step: C / T */
#define GP_CD (47e-9f*GP_FS2)
#define GP_CC (0.1e-6f*GP_FS2)
/* Where the transistors run out of volts, from their resting points. These five and GP_ZT are the only values fitted: to a
 * simulation of the whole circuit with real transistor and diode equations, not to a recording. */
#define GP_HIGH 3.5f                  /* a collector's way up to the supply */
#define GP_LOW (-4.36f)               /* and down to its emitter */
#define GP_SAT 0.23f                  /* the base of a transistor that is fully on */
#define GP_LAST_LOW (-0.88f)          /* the same limits for the last transistor, at its base */
#define GP_LAST_HIGH 1.2f
#define GP_LAST (-9.09e3f/2.78e3f)       /* the last transistor: 10 k with the 100 k pot, over 2.7 k and its own emitter */
#define GP_ZT 36e3f                   /* what the third stage sees of the tone network */
/* v for r = 0..2 V in steps of 1/32 V: two 1N914 (2.52 nA, n 1.752), K = 19.5 k. */
#define GP_HALF 64
static const float gp_diode[GP_HALF+1] FROST_XRODATA={
    0.000000f,0.031177f,0.062318f,0.093370f,0.124240f,0.154754f,0.184606f,0.213295f,0.240134f,0.264393f,
    0.285584f,0.303645f,0.318870f,0.331714f,0.342636f,0.352028f,0.360199f,0.367390f,0.373786f,0.379528f,
    0.384726f,0.389466f,0.393816f,0.397832f,0.401559f,0.405033f,0.408284f,0.411337f,0.414216f,0.416936f,
    0.419515f,0.421966f,0.424300f,0.426527f,0.428657f,0.430697f,0.432655f,0.434537f,0.436347f,0.438092f,
    0.439776f,0.441402f,0.442975f,0.444497f,0.445973f,0.447404f,0.448792f,0.450142f,0.451454f,0.452730f,
    0.453973f,0.455184f,0.456365f,0.457516f,0.458640f,0.459738f,0.460811f,0.461860f,0.462885f,0.463889f,
    0.464872f,0.465834f,0.466777f,0.467702f,0.468608f
};
/* t: the same from -2 V to 2 V. Above that, a curve within 1 mV of the diodes'. */
static inline __attribute__((always_inline)) float gp_clip(const float *t,float r)
{
    const float at=r*(0.5f*(float)GP_HALF)+(float)GP_HALF;const int piece=(int)at;
    if((unsigned)piece<2u*GP_HALF)return t[piece]+(at-(float)piece)*(t[piece+1]-t[piece]);
    {const float a=__builtin_fabsf(r),f=0.578475f+0.0013115f*a-0.516051f/(a+2.623594f);return r<0.0f?-f:f;}
}
/* What a stage's resistors make of one step, for its source resistance and its collector's load. Worked out once a block, so
 * that a step is a few products. u: volts over the base's side. next: the volts over the next stage's source resistance one
 * step ago; to_next (amperes a volt) makes them the current that stage took from this collector. */
typedef struct {
    float wu,wi,wf;       /* w before the diodes, from u, next and the last w */
    float cu,ci,cw;       /* the collector, from u, next and w */
    float kw,lkw;         /* from r - v, the volts over the diodes' resistance, off w; lkw: for a collector at a limit */
    float in;             /* the input capacitor's step, from u - base */
    float lu,lc,lf;       /* w again, for a collector at a limit; lc: from the collector's volts */
} FrostGreenPiCoef;
static inline __attribute__((always_inline)) void gp_coef(FrostGreenPiCoef *c,float source,float load,float to_next,unsigned diodes)
{
    const float rs=1.0f/source,g=1.0f/(rs+GP_BASE),gain=1.0f+GP_GM*load,see=gain*g+load,step=GP_GF+GP_CF,
        d=1.0f/(1.0f+see*step),dl=1.0f/(1.0f+g*step),back=g/see;
    c->wu=gain*g*rs*d;c->wi=load*d*to_next;c->wf=see*GP_CF*d;
    c->cu=g*rs-back*gain*g*rs;c->ci=-back*load*to_next;c->cw=back-1.0f;
    if(diodes){c->kw=1.0f-1.0f/(see*d*GP_CD+1.0f);c->lkw=1.0f-1.0f/(g*dl*GP_CD+1.0f);}
    c->lu=g*rs*dl;c->lc=dl;c->lf=g*GP_CF*dl;
    c->in=rs*(1.0f/GP_CC);
}
/* One 96 kHz step: volts in at the source, the collector out. next: see above, 0 when nothing loads this stage. t: the
 * diodes, 0 for the first stage, which has none. */
static inline __attribute__((always_inline)) float gp_stage(FrostGreenPiStage *s,const FrostGreenPiCoef *c,float x,const float *next,const float *t)
{
    const float u=x-s->in;float w=c->wu*u+c->wf*s->fb,vc=c->cu*u,v=0.0f,vb;
    if(next){w+=c->wi**next;vc+=c->ci**next;}
    if(t){const float r=w-s->di;v=gp_clip(t,r);w-=(r-v)*c->kw;}
    vc+=c->cw*w;vb=vc+w;
    if(__builtin_fabsf(vc-0.5f*(GP_HIGH+GP_LOW))>0.5f*(GP_HIGH-GP_LOW)){
        vc=vc>0.0f?GP_HIGH:GP_LOW;
        w=c->lu*u-c->lc*vc+c->lf*s->fb;
        if(t){const float r=w-s->di;v=gp_clip(t,r);w-=(r-v)*c->lkw;}
        if(t)s->di=w-v;
        vb=w+vc;
        if(vb>GP_SAT){vb=GP_SAT;w=vb-vc;}
    }
    else if(t)s->di=w-v;   /* the diodes' capacitor has what they do not */
    vb=u-vb;s->over=vb;s->in+=vb*c->in;
    s->fb=w;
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
        m=gt*gb*is,c3=3.9e-9f*k,c1=10e-9f*k,g3=1.0f/22e3f+gt-gt*gt*is,g1=1.0f/20e3f+gb-gb*gb*is,gi=1.0f/20e3f;
    /* (s c3 + g3) v3 - m v1 = s c3 x;  (s c1 + g1) v1 - m v3 = gi x;  base = (gt v3 + gb v1) is */
    const float a2=c3*c1,a1=c3*g1+c1*g3,a0=g3*g1-m*m,
        b2=gt*c3*c1,b1=gt*c3*g1+gb*m*c3+gb*gi*c3,b0=gt*m*gi+gb*gi*g3,n=1.0f/(a2+a1+a0),q=is*n;
    c[0]=(b2+b1+b0)*q;c[1]=2.0f*(b0-b2)*q;c[2]=(b2-b1+b0)*q;c[3]=2.0f*(a0-a2)*n;c[4]=(a2-a1+a0)*n;
}
/* The state in locals. In parts: a copy of all of it would be a call to memcpy, which a module cannot make. */
#define GP_COPY(to,from) do{(to).stage[0]=(from).stage[0];(to).stage[1]=(from).stage[1];(to).stage[2]=(from).stage[2];(to).rate=(from).rate;(to).end=(from).end;}while(0)
FROST_HOT FROST_NOINLINE FROST_OVL(greenpi) void frost_greenpi_block(void *state,const float *x,float *y,unsigned n,const float *p,const float *p_start)
{
    FrostGreenPi *s=(FrostGreenPi *)state;FrostGreenPi z;FrostGreenPiCoef c1,c2,c3;float table[2*GP_HALF+1];float tone[5];unsigned i,j;
    const float su=p[0]*0.01f,below=su*GP_POT+1e3f,above=(1.0f-su)*GP_POT,wiper=below/(above+below),source2=10e3f+gp_par(above,below),
        pot_a=1.0f/((GP_POT+1e3f)*GP_CC),pot_d=wiper/(source2*GP_CC),
        a_in=frost_onepole(14.5f),a_out=frost_onepole(14.5f),out=GP_LAST*p[2]*0.01f;
    (void)p_start;
    GP_COPY(z,*s);
    for(i=0;i<=(unsigned)GP_HALF;++i){const float v=gp_diode[i];table[(unsigned)GP_HALF-i]=-v;table[(unsigned)GP_HALF+i]=v;}
    gp_coef(&c1,39e3f,gp_par(GP_RC,GP_POT+1e3f),wiper/source2,0u);
    gp_coef(&c2,source2,GP_RC,1.0f/10e3f,1u);
    gp_coef(&c3,10e3f,gp_par(GP_RC,GP_ZT),0.0f,1u);
    gp_tone(tone,p[1]*0.01f);
    for(i=0;i<n;++i){
        const float xi=x[i];float h[2],v;
        h[0]=0.5625f*(z.rate.up[0]+z.rate.up[1])-0.0625f*(xi+z.rate.up[2]);h[1]=z.rate.up[0];
        z.rate.up[2]=z.rate.up[1];z.rate.up[1]=z.rate.up[0];z.rate.up[0]=xi;
        for(j=0;j<2u;++j){
            const float d=z.stage[1].over;float a=gp_stage(&z.stage[0],&c1,h[j],&d,0)-z.end.pot;
            z.end.pot+=a*pot_a+d*pot_d;
            a=gp_stage(&z.stage[1],&c2,wiper*a,&z.stage[2].over,table);
            h[j]=gp_stage(&z.stage[2],&c3,a,0,table);
        }
        /* half-band decimation: 3 0 -25 0 150 256 150 0 -25 0 3, summed as the samples come */
        {const float a=0.005859375f*h[0],b=0.048828125f*h[0],c=0.29296875f*h[0];float *sum=z.rate.down;
         v=sum[0]+a;sum[0]=sum[1]-b;sum[1]=sum[2]+c;sum[2]=sum[3]+c+0.5f*h[1];sum[3]=sum[4]-b;sum[4]=a;}
        {const float o=tone[0]*v+z.end.tone[0];z.end.tone[0]=tone[1]*v-tone[3]*o+z.end.tone[1];z.end.tone[1]=tone[2]*v-tone[4]*o;v=o;}
        v=frost_hp(&z.end.hp[0],v,a_in);
        if(__builtin_fabsf(v-0.5f*(GP_LAST_HIGH+GP_LAST_LOW))>0.5f*(GP_LAST_HIGH-GP_LAST_LOW))v=v>0.0f?GP_LAST_HIGH:GP_LAST_LOW;
        y[i]=out*frost_hp(&z.end.hp[1],v,a_out);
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
