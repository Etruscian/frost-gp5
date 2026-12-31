"""GREEN PI (117): the green Russian Big Muff's circuit, through the real registry and its block entry
(tests/new_effects_host.c), against a recording of a real pedal."""
import math,unittest
from new_effect_probe import FS,Probe,rms,sine,tone
SUSTAIN,TONE,VOLUME=range(3)
db=lambda v:20*math.log10(max(v,1e-9))
# ((Hz, level at the GP-5's input), (SUSTAIN, TONE), dB of harmonics 1, 3, 5 and 7) of a small green Big Muff between a GP-5's
# output and input. SUSTAIN and TONE are read off its knobs. Its VOLUME is not known: one level for all rows is taken out.
PEDAL=[
    ((110,0.0435),(100,87),(-1.5,-18.3,-24.7,-27.4)), ((440,0.0069),(100,87),(-9.9,-16.7,-18.5,-20.8)),
    ((1000,0.0435),(100,87),(-7.8,-10.4,-13.8,-17.1)), ((110,0.0435),(52,87),(-4.4,-20.7,-27.9,-30.5)),
    ((440,0.0069),(52,87),(-11.3,-18.6,-21.3,-24.7)), ((1000,0.0435),(52,87),(-7.9,-11.2,-15.2,-19.1)),
    ((110,0.0435),(0,87),(-13.2,-28.8)), ((440,0.0069),(0,87),(-24.0,)),
    ((1000,0.0435),(0,87),(-12.1,-24.9)), ((110,0.0435),(52,0),(7.2,-9.4,-17.1,-21.3)),
    ((440,0.0069),(52,0),(0.7,-14.9,-24.3,-31.9)), ((1000,0.0435),(52,0),(-0.7,-17.7,-27.3,-34.5)),
    ((110,0.0435),(52,51),(0.9,-15.8,-24.0,-28.8)), ((440,0.0069),(52,51),(-6.5,-22.1,-26.9,-30.7)),
    ((1000,0.0435),(52,51),(-8.6,-16.8,-21.0,-24.9)), ((110,0.0435),(52,99),(-7.3,-22.8,-28.1,-29.4)),
    ((440,0.0069),(52,99),(-12.3,-16.7,-19.5,-23.1)), ((1000,0.0435),(52,99),(-6.1,-9.2,-13.3,-17.2))]
class GreenPiTests(Probe,unittest.TestCase):
    TYPE=117;NAME='greenpi'
    SETS=[{},{SUSTAIN:0.,TONE:0.,VOLUME:100.},{SUSTAIN:100.,TONE:100.,VOLUME:100.},{SUSTAIN:20.,TONE:60.}]
    def test_registry(self):
        self.check_registry(b'GREEN PI',['SUSTAIN','TONE','VOLUME'],'DISTORTION',workspace=False)
    def test_block_equals_sample(self):
        for params in self.SETS:self.check_parity(params)
    def test_follows_a_real_pedal_over_the_knobs(self):
        for (f,a),(sustain,tone_knob),want in PEDAL:
            y=self.render(sine(f,FS//5,a),{SUSTAIN:sustain,TONE:tone_knob,VOLUME:100.})[FS//10:]
            for h,level in zip((1,3,5,7),want):
                self.assertAlmostEqual(db(tone(y,f*h)),level,delta=1.5,msg=(f,a,sustain,tone_knob,h))
    def test_volume_is_a_linear_pot(self):
        x=sine(220,FS//5,.2);full=rms(self.render(x,{VOLUME:100.})[FS//10:])
        self.assertAlmostEqual(rms(self.render(x,{VOLUME:50.})[FS//10:])/full,.5,places=4)
        self.assertEqual(max(map(abs,self.render(x,{VOLUME:0.}))),0.)
    def test_silence_stays_silence(self):
        self.assertEqual(self.render([0.]*FS,{SUSTAIN:100.,VOLUME:100.}),[0.]*FS)
        y=self.render(sine(110,FS//4,.5)+[0.]*(4*FS),{SUSTAIN:100.,VOLUME:100.})
        self.assertLess(max(map(abs,y[-FS//2:])),1e-6)
    def test_hot_input_stays_bounded(self):
        s=1;x=[]
        for _ in range(FS//2):s=(s*1103515245+12345)&0x7fffffff;x.append(16.*(s/0x3fffffff-1.))
        for params in self.SETS:self.assertLess(max(map(abs,self.render(x,params))),8.,params)
if __name__=='__main__':unittest.main()
