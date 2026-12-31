"""GREEN PI (117): the green Russian Big Muff's circuit, through the real registry and its block entry
(tests/new_effects_host.c), against a simulation of the whole circuit and a recording of a real pedal."""
import math,unittest
from new_effect_probe import FS,Probe,rms,sine,tone
SUSTAIN,TONE,VOLUME=range(3)
VOLTS=2.5   # volts from the guitar for an input of 1.0
db=lambda v:20*math.log10(max(v,1e-9))
# ((Hz, volts), (SUSTAIN, TONE), dB of harmonics 1, 3, 5 and 7) at VOLUME 100. From a transient simulation at 384 kHz of
# Kit Rae's V7C schematic, all 24 nodes, with Ebers-Moll transistors (beta 300) and 1N914 diodes (2.52 nA, n 1.752).
CIRCUIT=[
    ((220,.3),(0,50),(-6.3,-21.0,-29.4,-35.1)),((220,.3),(20,60),(-3.3,-18.3,-24.8,-27.6)),
    ((220,.3),(60,0),(4.9,-9.0,-15.7,-20.5)),((220,.3),(100,50),(2.7,-15.1,-22.8,-27.3)),
    ((220,.3),(40,100),(-9.9,-19.3,-20.5,-21.1)),
    ((80,.1),(20,60),(-3.1,-24.8,-28.3,-32.0)),((80,.1),(60,0),(6.2,-9.7,-18.9,-23.1)),
    ((80,.1),(100,50),(2.1,-13.7,-22.0,-27.2)),((80,.1),(40,100),(-9.4,-26.4,-34.3,-34.7)),
    ((1000,.05),(20,60),(-10.2,-18.8,-24.3,-29.6)),((1000,.05),(60,0),(-1.4,-18.5,-28.4,-35.8)),
    ((1000,.05),(100,50),(-8.3,-17.4,-21.2,-24.5)),((1000,.05),(40,100),(-7.1,-11.1,-16.0,-20.5))]
# The same from a real small green Big Muff between a GP-5's output and input: (Hz, level at the GP-5's input), and SUSTAIN
# and TONE read off its knobs' positions. The VOLUME of the recording is not known: one level for all rows is taken out.
PEDAL=[
    ((110,.0435),(100,85),(-2.3,-19.1,-25.5,-28.2)),((1000,.0435),(100,85),(-8.6,-11.2,-14.7,-17.9)),
    ((110,.0435),(48,85),(-5.2,-21.6,-28.7,-31.3)),((1000,.0435),(48,85),(-8.7,-12.0,-16.0,-19.9)),
    ((110,.0435),(0,85),(-14.1,-29.6)),((1000,.0435),(0,85),(-12.9,-25.7)),
    ((110,.0435),(48,0),(6.4,-10.2,-17.9,-22.1)),((1000,.0435),(48,0),(-1.5,-18.5,-28.1,-35.3)),
    ((110,.0435),(48,50),(.1,-16.6,-24.8,-29.6)),((1000,.0435),(48,50),(-9.4,-17.6,-21.8,-25.7)),
    ((110,.0435),(48,100),(-8.1,-23.6,-28.9,-30.2)),((1000,.0435),(48,100),(-6.9,-10.0,-14.1,-18.0))]
class GreenPiTests(Probe,unittest.TestCase):
    TYPE=117;NAME='greenpi'
    SETS=[{},{SUSTAIN:0.,TONE:0.,VOLUME:100.},{SUSTAIN:100.,TONE:100.,VOLUME:100.},{SUSTAIN:20.,TONE:60.}]
    def test_registry(self):
        self.check_registry(b'GREEN PI',['SUSTAIN','TONE','VOLUME'],'DISTORTION',workspace=False)
    def test_block_equals_sample(self):
        for params in self.SETS:self.check_parity(params)
    def test_follows_the_circuit_over_the_knobs(self):
        for (f,a),(sustain,tone_knob),want in CIRCUIT:
            y=self.render(sine(f,FS//5,a/VOLTS),{SUSTAIN:sustain,TONE:tone_knob,VOLUME:100.})[FS//10:]
            for h,level in zip((1,3,5,7),want):
                self.assertAlmostEqual(db(tone(y,f*h)),level,delta=1.,msg=(f,a,sustain,tone_knob,h))
    def test_follows_a_real_pedal_over_the_knobs(self):
        for (f,a),(sustain,tone_knob),want in PEDAL:
            y=self.render(sine(f,FS//5,a),{SUSTAIN:sustain,TONE:tone_knob,VOLUME:100.})[FS//10:]
            for h,level in zip((1,3,5,7),want):
                self.assertAlmostEqual(db(tone(y,f*h)),level,delta=2.,msg=(f,a,sustain,tone_knob,h))
    def test_volume_is_a_linear_pot(self):
        x=sine(220,FS//5,.2);full=rms(self.render(x,{VOLUME:100.})[FS//10:])
        self.assertAlmostEqual(rms(self.render(x,{VOLUME:50.})[FS//10:])/full,.5,places=4)
        self.assertEqual(max(map(abs,self.render(x,{VOLUME:0.}))),0.)
    def test_silence_stays_silence(self):
        self.assertEqual(self.render([0.]*FS,{SUSTAIN:100.,VOLUME:100.}),[0.]*FS)
        y=self.render(sine(110,FS//4,.5)+[0.]*(3*FS),{SUSTAIN:100.,VOLUME:100.})
        self.assertLess(max(map(abs,y[-FS//2:])),1e-6)
    def test_hot_input_stays_bounded(self):
        s=1;x=[]
        for _ in range(FS//2):s=(s*1103515245+12345)&0x7fffffff;x.append(16.*(s/0x3fffffff-1.))
        for params in self.SETS:self.assertLess(max(map(abs,self.render(x,params))),8.,params)
if __name__=='__main__':unittest.main()
