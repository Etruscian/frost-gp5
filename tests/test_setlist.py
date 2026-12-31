"""Website song storage and real controller navigation on simulated flash."""
import ctypes as ct
import os
import copy
import json
import shutil
import subprocess
import unittest
from pathlib import Path
import test_web_store as W
import settings_nav

ROOT=Path(__file__).resolve().parents[1]

@unittest.skipUnless(shutil.which('node'),'Node.js needed')
class SetlistTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        c=cls.lib=ct.CDLL(str(W.build(ROOT/('build/setlist_editor.dll' if os.name=='nt' else 'build/setlist_editor.so'),ROOT/'tests/slot_editor_host.c',includes=[ROOT/'tests/stubs'])))
        c.ge_host.argtypes=[ct.POINTER(ct.c_uint8),ct.c_uint,ct.POINTER(ct.c_uint8)]
        c.ge_preset_label.restype=ct.c_char_p
        for name in ('ge_song_name','ge_part_name'):
            getattr(cls.lib,name).restype=ct.c_char_p
    js=W.WebStoreTests.js
    host=W.WebStoreTests.host
    files=W.WebStoreTests.files
    idle=W.WebStoreTests.idle
    def settle(self,n=500):
        c=self.lib
        for _ in range(n):
            c.ge_pump(1);c.ge_tick_draw()
            if c.ge_ready() and not self.host([0x7e,0x1b])[7]:return
        self.fail('controller did not settle')
    def setUp(self):
        c=self.lib;c.ge_init();self.settle()
        for i in (0,1,2):self.assertEqual(c.ge_flash_save(i),1);self.settle()
        self.data={'format':'frost-setlist','version':1,'name':'Friday gig','songs':[
            {'id':3,'name':'First song','parts':[{'name':'Intro','preset':0},{'name':'Solo','preset':1}]},
            {'id':7,'name':'Second song','parts':[{'name':'Verse','preset':2}]}], 'order':[3,7,3]}
    def install(self):
        self.js(['setPut',self.data]);self.settle();self.lib.ge_set_global(0,3);self.lib.ge_reboot();self.settle()
        self.assertEqual(self.lib.ge_view(),15)
    def test_website_roundtrip_settings_preserve_and_reboot(self):
        c=self.lib;self.install()
        self.assertEqual(self.js(['setGet'])[0],self.data)
        self.assertEqual(c.ge_set_count(),3);self.assertEqual(c.ge_current_preset(),0)
        self.assertEqual(c.ge_song_name(),b'FIRST SONG');self.assertEqual(c.ge_part_name(),b'INTRO');self.assertEqual(c.ge_paint(),0)
        c.ge_set_global(1,0);c.ge_reboot();self.settle();self.assertEqual(c.ge_set_hold(),0)
        self.assertEqual(self.js(['setGet'])[0],self.data)
        self.assertEqual(self.files(),['glb-0',W.PST+'0'])   # the preset file of the slot layout
    def at(self):c=self.lib;return c.ge_set_order(),c.ge_set_part(),c.ge_current_preset()
    def arrive(self):
        c=self.lib
        for _ in range(500):
            if not c.ge_set_wanted():break
            c.ge_pump(1);c.ge_tick_draw()
        self.assertEqual(c.ge_set_wanted(),0);self.settle()
    def cc(self,n,v):self.lib.ge_midi(0xb,0xb0,n,v);self.arrive()
    def test_loop_setlist_crosses_songs_and_goes_round(self):
        c=self.lib;self.install();self.assertEqual(c.ge_set_hold(),0);c.ge_set_global(1,1);c.ge_set_global(2,1)   # HOLD BACK, LOOP SETLIST
        for want in ((0,1,1),(1,0,2),(2,0,0),(2,1,1),(0,0,0)):
            c.ge_foot();self.settle();self.assertEqual(self.at(),want)
        for want in ((2,1,1),(2,0,0),(1,0,2),(0,1,1),(0,0,0)):
            c.ge_foot_hold();self.settle();self.assertEqual(self.at(),want)
    def test_loop_song_is_the_default_and_stays_in_the_song(self):
        c=self.lib;self.install();self.assertEqual(c.ge_set_loop(),0);c.ge_set_global(1,1)
        for want in ((0,1,1),(0,0,0),(0,1,1)):
            c.ge_foot();self.settle();self.assertEqual(self.at(),want)
        for want in ((0,0,0),(0,1,1)):
            c.ge_foot_hold();self.settle();self.assertEqual(self.at(),want)
        c.ge_turn(1);c.ge_foot();self.settle();self.assertEqual(self.at(),(1,0,2))
        revision=c.ge_actual_revision();c.ge_foot();self.settle()                       # one part: no reload, no gap
        self.assertEqual((self.at(),c.ge_actual_revision()),((1,0,2),revision))
    def scenes(self,*scenes,preset=0):
        """One song whose parts all play `preset`, each with a scene (None = as saved)."""
        self.data['songs']=[{'id':3,'name':'One sound','parts':[{'name':f'Part {i}','preset':preset,**({} if s is None else {'scene':s})} for i,s in enumerate(scenes)]}]
        self.data['order']=[3];self.install()
    def filled(self):return sum(1<<i for i in range(9) if self.lib.ge_type(i)!=255)
    def turn_a_knob(self):
        """Turn the first knob of the first effect by hand: only a load of the preset brings the stored value back."""
        c=self.lib;slot=next(i for i in range(9) if c.ge_type(i)!=255);old=c.ge_value(slot,0);new=old+(5 if old<50 else -5)
        self.assertTrue(c.ge_queue(slot,0,new));self.settle();self.assertEqual(c.ge_value(slot,0),new);return slot,new
    def test_parts_of_one_preset_only_change_the_scene(self):
        c=self.lib;saved=c.ge_enabled_mask();full=self.filled();one=full&-full
        self.scenes(None,0,one,0x1ff);self.assertEqual(self.js(['setGet'])[0],self.data);self.assertEqual(c.ge_enabled_mask(),saved)
        slot,turned=self.turn_a_knob()
        for part,mask in ((1,0),(2,one),(3,full),(0,saved)):
            revision=c.ge_actual_revision();c.ge_foot();self.settle()
            self.assertEqual((self.at(),c.ge_enabled_mask()),((0,part,0),mask));self.assertEqual(c.ge_paint(),0)
            self.assertEqual((c.ge_actual_revision(),c.ge_value(slot,0)),(revision+1,turned))   # one command; a load would bring the stored knob back
        self.cc(115,127);self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,0),0));self.assertEqual(c.ge_value(slot,0),turned)   # the same over MIDI
    def test_an_effect_changed_by_hand_is_loaded_back(self):
        c=self.lib;types=[c.ge_type(i) for i in range(9)];order=[c.ge_order(i) for i in range(9)];self.scenes(None,0)
        slot=next(i for i in range(9) if types[i]!=255);self.assertTrue(c.ge_type_change(slot,1 if types[slot]!=1 else 2));self.settle()
        self.assertNotEqual([c.ge_type(i) for i in range(9)],types);c.ge_foot();self.settle()
        self.assertEqual(([c.ge_type(i) for i in range(9)],[c.ge_order(i) for i in range(9)]),(types,order));self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,0),0))
    def test_part_of_another_preset_loads_with_its_scene(self):
        c=self.lib;full=self.filled();self.data['songs'][0]['parts'][1]['scene']=0;self.data['songs'][1]['parts'][0]['scene']=full;self.install()
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,1),0))
        c.ge_turn(1);c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((1,0,2),full))
        c.ge_reboot();self.settle();self.assertEqual(self.at(),(0,0,0))
    def test_scene_of_the_first_part_plays_at_power_on(self):
        c=self.lib;self.scenes(0,None);self.assertEqual((self.at(),c.ge_enabled_mask()),((0,0,0),0))
    def test_preset_stored_again_from_the_website_is_loaded(self):
        c=self.lib;self.scenes(None,0);self.js(['rename',0,'NEW NAME']);self.settle()        # its record changed: the DSP no longer has it for sure
        while not c.ge_set_count():c.ge_pump(1);c.ge_tick_draw()
        slot,turned=self.turn_a_knob();c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,0),0));self.assertNotEqual(c.ge_value(slot,0),turned)
        slot,turned=self.turn_a_knob();c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_value(slot,0)),((0,0,0),turned))   # now it is known again
    def test_without_scenes_every_part_loads_its_preset(self):
        """Setlists made before scenes play as before: the stored knobs come back, and the part that plays is left alone."""
        c=self.lib;self.data['songs'][0]['parts']=[{'name':'A','preset':0},{'name':'B','preset':0}];self.data['songs'][1]['parts']=[{'name':'C','preset':0}];self.install()
        slot,turned=self.turn_a_knob();c.ge_foot();self.settle();self.assertEqual(self.at(),(0,1,0));self.assertNotEqual(c.ge_value(slot,0),turned)
        slot,turned=self.turn_a_knob();c.ge_turn(1);c.ge_foot();self.settle();self.assertEqual(self.at(),(1,0,0));self.assertNotEqual(c.ge_value(slot,0),turned)
        c.ge_midi(0xb,0xb0,106,0);self.settle();c.ge_foot();self.settle();self.cc(118,2);self.assertEqual((self.at(),c.ge_enabled_mask()),((1,0,0),0))
    def saved_again(self,preset=0):
        c=self.lib;self.assertEqual(c.ge_flash_save(preset),1);self.settle()
        while not c.ge_set_count():c.ge_pump(1);c.ge_tick_draw()
    def test_save_in_a_scene_keeps_the_saved_blocks(self):
        c=self.lib;saved=c.ge_enabled_mask();full=self.filled();self.scenes(None,0,None);c.ge_foot();self.settle();self.assertEqual(c.ge_enabled_mask(),0)
        slot,turned=self.turn_a_knob();new=next(i for i in range(9) if not full>>i&1);self.assertTrue(c.ge_type_change(new,1));self.settle();self.assertTrue(c.ge_enable(new,1));self.settle()
        self.saved_again();self.assertEqual(c.ge_enabled_mask(),1<<new)                      # the sound does not change
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask(),c.ge_value(slot,0)),((0,2,0),saved|1<<new,turned))   # an effect added is saved as it is heard
    def test_save_in_a_scene_keeps_what_was_switched_by_hand(self):
        c=self.lib;saved=c.ge_enabled_mask();on=[i for i in range(9) if saved>>i&1];self.scenes(None,1<<on[0],None);c.ge_foot();self.settle();self.assertEqual(c.ge_enabled_mask(),1<<on[0])
        self.assertTrue(c.ge_enable(on[0],0));self.settle();self.saved_again();self.assertEqual(c.ge_enabled_mask(),0)
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,2,0),saved&~(1<<on[0])))   # only the block switched by hand
    def test_a_nam_with_a_custom_cabinet_stays_gapless(self):
        c=self.lib;self.js(['namCab',1,0]);self.settle();self.scenes(None,0,None,preset=1);cab=next(i for i in range(9) if c.ge_type(i)==3)
        self.assertEqual(self.host([0x7e,0x1a,cab,2])[2],1);self.settle();self.assertTrue(c.ge_queue(0,0,7));self.settle();self.saved_again(1);self.assertEqual((c.ge_ir_cab(cab),c.ge_value(0,0)),(2,7))
        for part in (1,2,0):
            revision=c.ge_actual_revision();c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_actual_revision()),((0,part,1),revision+1))
    def test_a_scene_right_after_a_load_counts_as_the_scene(self):
        """Quick steps, each before the controller has closed off the load before it: SAVE still leaves the scene out."""
        c=self.lib;saved=c.ge_enabled_mask();self.data['songs'][0]['parts']=[{'name':n,'preset':p,**s} for n,p,s in (('A',1,{}),('B',0,{}),('C',0,{}),('D',0,{'scene':0}),('E',0,{}))];self.install()
        for part in (1,2,3):self.cc(115,127)
        self.assertEqual((self.at(),c.ge_enabled_mask()),((0,3,0),0));self.saved_again();self.cc(115,127);self.assertEqual((self.at(),c.ge_enabled_mask()),((0,4,0),saved))
    def test_save_in_a_scene_that_came_with_its_preset(self):
        c=self.lib;self.data['songs'][0]['parts']=[{'name':'A','preset':0},{'name':'B','preset':1,'scene':0},{'name':'C','preset':1}];self.install();c.ge_foot();self.settle()
        self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,1),0));self.saved_again(1);c.ge_foot();self.settle();self.assertEqual(self.at(),(0,2,1));self.assertNotEqual(c.ge_enabled_mask(),0)
    def test_save_in_a_scene_as_another_preset_saves_what_is_heard(self):
        c=self.lib;self.scenes(None,0)
        for place in (5,1):                                                                # an empty one, and one with the same effects
            self.cc(118,1);self.cc(115,127);self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,0),0));self.saved_again(place)
            c.ge_midi(0xc,0xc0,0,0);self.settle();self.assertNotEqual(c.ge_enabled_mask(),0);c.ge_midi(0xc,0xc0,place,0);self.settle();self.assertEqual((c.ge_current_preset(),c.ge_enabled_mask()),(place,0))
    def test_save_after_the_preset_itself_was_loaded_saves_its_blocks(self):
        c=self.lib;self.scenes(None,0);c.ge_foot();self.settle()
        for preset in (1,0):c.ge_midi(0xc,0xc0,preset,0);self.settle()
        c.ge_midi(0xb,0xb0,106,1);self.settle();heard=c.ge_enabled_mask();self.saved_again()
        for preset in (1,0):c.ge_midi(0xc,0xc0,preset,0);self.settle()
        self.assertEqual(c.ge_enabled_mask(),heard)
    def test_an_effect_changed_and_changed_back_is_loaded_back(self):
        c=self.lib;self.scenes(None,0);slot,turned=self.turn_a_knob();self.saved_again();kind=c.ge_type(slot)
        for t in (1 if kind!=1 else 2,kind):self.assertTrue(c.ge_type_change(slot,t));self.settle()
        self.assertNotEqual(c.ge_value(slot,0),turned);c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_value(slot,0),c.ge_enabled_mask()),((0,1,0),turned,0))
    def test_back_to_the_part_that_plays_loads_a_changed_effect_back(self):
        c=self.lib;self.data['songs'][0]['parts']=[{'name':'All','preset':0,'scene':0}];self.install();kind=c.ge_type(0)
        for back in (c.ge_foot,lambda:self.cc(118,1)):
            self.assertTrue(c.ge_type_change(0,1 if kind!=1 else 2));self.settle();self.assertNotEqual(c.ge_type(0),kind)
            back();self.settle();self.assertEqual((self.at(),c.ge_type(0),c.ge_enabled_mask()),((0,0,0),kind,0))
        slot,turned=self.turn_a_knob();c.ge_dsp_reset();self.settle();c.ge_foot();self.settle();self.assertEqual(c.ge_enabled_mask(),0)
    def test_a_cabinet_chosen_by_hand_is_loaded_back(self):
        c=self.lib;self.scenes(None,0);cab=next(i for i in range(9) if c.ge_type(i)==3);old=c.ge_ir_cab(cab)
        self.assertEqual(self.host([0x7e,0x1a,cab,old+1])[2],1);self.settle();self.assertEqual(c.ge_ir_cab(cab),old+1)
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_ir_cab(cab),c.ge_enabled_mask()),((0,1,0),old,0))
    def test_a_capture_chosen_by_hand_is_loaded_back(self):
        c=self.lib;self.js(['namCab',1,0]);self.settle();self.scenes(None,0,preset=1);self.assertEqual(c.ge_type(0),33);old=c.ge_value(0,0)
        self.assertTrue(c.ge_queue(0,0,old+1));self.settle();self.assertEqual(c.ge_value(0,0),old+1)
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_value(0,0),c.ge_enabled_mask()),((0,1,1),old,0))
    def test_backup_with_scenes_on_firmware_without_them(self):
        self.scenes(None,0);p=ROOT/'build/setlist-scenes.frostbackup';self.js(['backup',str(p)]);self.assertEqual(self.js(['restore',str(p)]),[{'scenes':True}]);self.assertEqual(self.js(['setGet'])[0],self.data)
        self.js(['delete',0]);real=self.host;self.host=lambda q:None if list(q)==[0x7e,0x1b,2] else real(q)
        try:self.assertEqual(self.js(['restore',str(p)]),[{'scenes':False}])
        finally:del self.host
        for part in self.data['songs'][0]['parts']:part.pop('scene',None)
        self.assertEqual(self.js(['setGet'])[0],self.data);self.assertEqual(self.lib.ge_store_preset(0),1)
    def test_scene_stays_gapless_after_a_save_on_the_pedal(self):
        c=self.lib;self.scenes(None,0);self.assertEqual(c.ge_flash_save(0),1);self.settle()
        while not c.ge_set_count():c.ge_pump(1);c.ge_tick_draw()
        slot,turned=self.turn_a_knob();c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask(),c.ge_value(slot,0)),((0,1,0),0,turned))
    def test_songs_that_share_a_preset_change_without_a_load(self):
        c=self.lib;self.data['songs'][0]['parts']=[{'name':'Intro','preset':0}];self.data['songs'][1]['parts']=[{'name':'Verse','preset':0,'scene':0}];self.install()
        slot,turned=self.turn_a_knob();c.ge_turn(1);c.ge_foot();self.settle()
        self.assertEqual((self.at(),c.ge_enabled_mask(),c.ge_value(slot,0)),((1,0,0),0,turned))
    def test_blocks_switched_by_hand_follow_the_next_part(self):
        c=self.lib;saved=c.ge_enabled_mask();self.scenes(0,None,0)
        c.ge_midi(0xb,0xb0,106,63);self.settle();self.assertNotEqual(c.ge_enabled_mask(),0)
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,0),saved))
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,2,0),0))
    def test_the_part_that_plays_gets_its_scene_back(self):
        c=self.lib;saved=c.ge_enabled_mask();self.data['songs'][0]['parts']=[{'name':'All','preset':0,'scene':0}];self.data['songs'][1]['parts']=[{'name':'Saved','preset':0}];self.install()
        slot,turned=self.turn_a_knob()
        c.ge_midi(0xb,0xb0,106,63);self.settle();self.assertNotEqual(c.ge_enabled_mask(),0)
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask(),c.ge_value(slot,0)),((0,0,0),0,turned))   # one part: back to itself
        revision=c.ge_actual_revision();c.ge_foot();self.settle();self.cc(118,1);self.assertEqual(c.ge_actual_revision(),revision)   # right already: nothing is sent
        for preset in (1,0):c.ge_midi(0xc,0xc0,preset,0);self.settle()                     # the preset itself: as saved, on the chain
        self.assertEqual((self.at(),c.ge_enabled_mask(),c.ge_view()),((0,0,0),saved,0))
        slot,turned=self.turn_a_knob();self.cc(118,1);self.assertEqual((self.at(),c.ge_enabled_mask(),c.ge_view(),c.ge_value(slot,0)),((0,0,0),0,15,turned))
        self.cc(118,2);c.ge_midi(0xb,0xb0,106,0);self.settle();self.assertEqual(c.ge_enabled_mask(),0)
        self.cc(118,2);self.assertEqual((self.at(),c.ge_enabled_mask()),((1,0,0),saved))    # a part without a scene: as saved
    def test_effect_added_later_is_on_in_a_scene_that_leaves_its_slot_on(self):
        c=self.lib;full=self.filled();slot=next(i for i in range(9) if not full>>i&1);self.scenes(None,0x1ff&~full)   # as the website makes it: all blocks off
        self.assertTrue(c.ge_type_change(slot,1));self.settle();self.assertTrue(c.ge_enable(slot,1));self.settle();self.assertEqual(c.ge_flash_save(0),1);self.settle()
        while not c.ge_set_count():c.ge_pump(1);c.ge_tick_draw()
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,0),1<<slot))
    def test_blocks_moved_by_hand_are_loaded_back(self):
        c=self.lib;order=[c.ge_order(i) for i in range(9)];self.scenes(None,0);moved=(ct.c_uint8*9)(order[1],order[0],*order[2:])
        self.assertTrue(c.ge_web_order(moved,9));self.settle();self.assertNotEqual([c.ge_order(i) for i in range(9)],order)
        c.ge_foot();self.settle();self.assertEqual((self.at(),[c.ge_order(i) for i in range(9)],c.ge_enabled_mask()),((0,1,0),order,0))
    def test_scene_stays_gapless_after_saving_a_changed_knob(self):
        c=self.lib;self.scenes(None,0);self.turn_a_knob();self.assertEqual(c.ge_flash_save(0),1);self.settle()   # another record than before
        while not c.ge_set_count():c.ge_pump(1);c.ge_tick_draw()
        slot,turned=self.turn_a_knob();c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_value(slot,0)),((0,1,0),turned))
    def test_after_a_failed_save_the_next_part_is_loaded(self):
        c=self.lib;self.scenes(None,0);slot,turned=self.turn_a_knob();c.ge_flash_cut(1,60);c.ge_flash_save(0)
        for _ in range(300):c.ge_pump(1);c.ge_tick_draw()
        c.ge_flash_cut(0,0);self.assertEqual(c.ge_capture_error(),1)
        while not c.ge_set_count():c.ge_pump(1);c.ge_tick_draw()
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,1,0),0));self.assertNotEqual(c.ge_value(slot,0),turned)
    def test_after_a_refused_load_the_part_is_loaded(self):
        c=self.lib;c.ge_load_budget.argtypes=[ct.c_uint32];c.ge_load_default.restype=ct.c_uint32
        self.data['songs'][0]['parts'][0]['scene']=0;self.install();slot,turned=self.turn_a_knob()
        try:
            c.ge_load_budget(1);c.ge_foot();self.settle();c.ge_pump(2);c.ge_tick_draw();self.assertEqual((self.at(),c.ge_set_error(),c.ge_value(slot,0)),((0,0,0),1,turned))   # DSP LIMIT: the sound stays
        finally:c.ge_load_budget(c.ge_load_default())
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_set_error(),c.ge_enabled_mask()),((0,0,0),0,0));self.assertNotEqual(c.ge_value(slot,0),turned)
    def test_a_scene_clears_the_missing_preset_message(self):
        c=self.lib;self.data['songs'][0]['parts'][1]['preset']=59;self.data['songs'][1]['parts']=[{'name':'Verse','preset':0,'scene':0}];self.install()
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_set_error()),((0,0,0),1))
        self.cc(117,127);self.assertEqual((self.at(),c.ge_set_error(),c.ge_enabled_mask()),((1,0,0),0,0))
    def test_cabinet_of_an_older_nam_block_follows_its_scene(self):
        """A NAM block that played its own cabinet becomes two blocks; its scene has a bit for the NAM only."""
        c=self.lib;self.js(['namCab',1,0]);self.settle();self.scenes(0x1ff,0,1,preset=1)
        cab=next(i for i in range(9) if c.ge_type(i)==3);self.assertEqual(c.ge_type(0),33);self.assertEqual(c.ge_enabled_mask(),self.filled())
        for part,mask in ((1,0),(2,1|1<<cab)):
            c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_enabled_mask()),((0,part,1),mask))
        self.scenes(1<<cab,0,preset=1);self.assertEqual(c.ge_enabled_mask(),0)             # the cabinet's own bit says nothing
    def test_after_a_dsp_restart_the_next_part_is_loaded(self):
        """The DSP may have lost the preset, so the same preset is no reason to skip the load."""
        c=self.lib;self.scenes(None,0)
        for restart,part,mask in ((c.ge_reconnect,1,0),(c.ge_dsp_reset,0,c.ge_enabled_mask())):
            slot,turned=self.turn_a_knob();restart();self.settle();c.ge_foot();self.settle()
            self.assertEqual((self.at(),c.ge_enabled_mask()),((0,part,0),mask));self.assertNotEqual(c.ge_value(slot,0),turned)
    def test_invalid_scene_with_a_valid_crc_is_not_activated(self):
        c=self.lib;self.scenes(0,None)
        for scene,count in ((0x1ff,1),(0xffff,1),(0x200,0),(0xfffe,0)):
            self.js(['setScene',scene]);self.settle();c.ge_reboot();self.settle();self.assertEqual(c.ge_set_count(),count,hex(scene));self.assertEqual(c.ge_paint(),0)
    def test_setlist_version_queries(self):
        self.install()
        self.assertEqual(self.host([0x7e,0x1b,2]),bytes([0x7e,0x1b,2]));self.assertEqual(self.host([0x7e,0x1b])[:4],bytes([0x7e,0x1b,1,1]))
    def test_loop_and_song_hold_settings_persist(self):
        c=self.lib;self.install();c.ge_long_press()
        settings_nav.set_value(c,settings_nav.LOOP,1);settings_nav.set_value(c,settings_nav.HOLD,2);self.assertEqual(c.ge_paint(),0)
        settings_nav.leave(c);self.settle();c.ge_reboot();self.settle()
        self.assertEqual((c.ge_set_loop(),c.ge_set_hold(),c.ge_view()),(1,2,15));self.assertEqual(self.js(['setGet'])[0],self.data)
    def test_picked_song_waits_for_a_tap(self):
        c=self.lib;self.install();revision=c.ge_actual_revision()
        for turn,pick in ((1,1),(1,2),(1,-1),(-1,2),(-1,1)):                              # round both ways; the playing song is no pick
            c.ge_turn(turn);self.settle();self.assertEqual((c.ge_view(),c.ge_set_pick()),(15,pick));self.assertEqual(c.ge_paint(),0)
        self.assertEqual((self.at(),c.ge_actual_revision()),((0,0,0),revision))            # nothing loaded while turning
        c.ge_foot();self.settle();self.assertEqual((self.at(),c.ge_set_pick()),((1,0,2),-1))
        c.ge_turn(1);c.ge_press();self.settle();self.assertEqual((self.at(),c.ge_view()),((2,0,0),15))
    def test_picked_song_survives_the_tuner_and_back_drops_it(self):
        c=self.lib;self.install();c.ge_turn(1);c.ge_foot_hold();self.settle();self.assertEqual(c.ge_view(),14)
        c.ge_foot();self.settle();self.assertEqual((c.ge_view(),c.ge_set_pick()),(15,1))
        c.ge_set_global(1,1);c.ge_foot_hold();self.settle();self.assertEqual((c.ge_set_pick(),self.at()),(-1,(0,0,0)))
        c.ge_turn(1);c.ge_long_press();self.settle();self.assertEqual(c.ge_set_pick(),-1)
    def test_picked_song_with_a_missing_preset_keeps_the_sound(self):
        c=self.lib;self.data['songs'][1]['parts'][0]['preset']=59;self.install();revision=c.ge_actual_revision()
        c.ge_turn(1);c.ge_foot();self.settle();self.assertEqual((c.ge_set_pick(),c.ge_set_pick_error()),(1,1));self.assertEqual(c.ge_paint(),0)
        self.assertEqual((self.at(),c.ge_actual_revision()),((0,0,0),revision))
        c.ge_turn(1);self.assertEqual(c.ge_set_pick_error(),0);c.ge_foot();self.settle();self.assertEqual(self.at(),(2,0,0))
    def test_hold_song_goes_to_the_next_song(self):
        c=self.lib;self.install();c.ge_set_global(1,2)
        for want in ((1,0,2),(2,0,0),(0,0,0)):
            c.ge_foot_hold();self.settle();self.assertEqual((self.at(),c.ge_view()),(want,15))
        c.ge_turn(-1);c.ge_foot_hold();self.settle();self.assertEqual(self.at(),(2,0,0))   # a picked song: that one
        c.ge_press();c.ge_foot_hold();self.settle();self.assertEqual((self.at(),c.ge_view()),((0,0,0),0))   # on the chain too
        c.ge_set_global(3,0);c.ge_foot_hold();self.settle();self.assertEqual(c.ge_view(),14)   # LIST = PRESETS: the tuner
    def test_midi_moves_through_the_setlist(self):
        c=self.lib;self.install()
        for n,v,want in ((115,127,(0,1,1)),(115,0,(0,1,1)),(115,127,(0,0,0)),(114,127,(0,1,1)),(117,127,(1,0,2)),(116,127,(0,0,0)),(116,127,(2,0,0)),
                         (118,2,(1,0,2)),(118,0,(1,0,2)),(118,4,(1,0,2)),(118,1,(0,0,0))):
            self.cc(n,v);self.assertEqual(self.at(),want,(n,v))
        c.ge_set_global(2,1)
        while not c.ge_set_count():c.ge_pump(1);c.ge_tick_draw()                          # the song list is back after a storage write
        self.cc(114,127);self.assertEqual(self.at(),(2,1,1))
        for _ in range(2):c.ge_midi(0xb,0xb0,117,127)                                     # two at once: both count
        self.arrive();self.assertEqual(self.at(),(1,0,2))
    def test_midi_songs_with_list_on_presets(self):
        """Song commands show the song card, preset commands the chain; the place in the setlist is kept."""
        c=self.lib;self.install();c.ge_set_global(3,0);c.ge_reboot();self.settle();self.assertEqual(c.ge_view(),0)
        self.cc(117,127);self.assertEqual((self.at(),c.ge_view()),((0,0,0),15))           # the first one starts the setlist
        self.cc(117,127);self.assertEqual((self.at(),c.ge_view()),((1,0,2),15))
        c.ge_midi(0xc,0xc0,1,0);self.settle();self.assertEqual((self.at(),c.ge_view()),((1,0,1),0))
        self.cc(117,127);self.assertEqual((self.at(),c.ge_view()),((2,0,0),15))
        c.ge_press();self.assertEqual(c.ge_view(),0);c.ge_turn(-1);self.assertEqual(c.ge_view(),12)
    def test_midi_song_waits_for_the_tuner_and_a_later_preset_wins(self):
        c=self.lib;self.install();c.ge_foot_hold();self.settle();c.ge_midi(0xb,0xb0,117,127);self.settle();self.assertEqual((self.at(),c.ge_view()),((0,0,0),14))
        c.ge_foot();self.arrive();self.assertEqual((self.at(),c.ge_view()),((1,0,2),15))
        c.ge_midi(0xb,0xb0,117,127);c.ge_midi(0xc,0xc0,1,0);self.settle();self.assertEqual((self.at(),c.ge_view()),((1,0,1),0))
    def test_midi_without_a_setlist_does_nothing(self):
        c=self.lib;self.js(['setPut',{**self.data,'songs':[],'order':[]}]);self.settle();before=(c.ge_view(),c.ge_current_preset())
        for n in range(114,119):self.cc(n,127)
        self.assertEqual((c.ge_view(),c.ge_current_preset()),before)
    def test_upload_while_home_is_painting_refreshes_without_reboot(self):
        c=self.lib;self.install();old_host=self.host
        updated=copy.deepcopy(self.data);updated['name']='New live set';updated['order'].append(7)
        writes=[]
        def interleaved(q):
            reply=old_host(q);c.ge_tick_draw()
            if q[:2] in (b'\x7e\x07',b'\x7e\x08'):
                writes.append(1)
                self.assertEqual(c.ge_set_count(),0)
                self.assertEqual(c.ge_song_name(),b'')
                c.ge_foot() # ignore navigation against an in-flight replacement
                self.assertEqual(c.ge_current_preset(),0)
            return reply
        self.host=interleaved
        try:self.js(['setPut',updated])
        finally:self.host=old_host
        self.assertTrue(writes);self.settle()
        self.assertEqual(c.ge_set_count(),4)
        self.assertEqual(c.ge_song_name(),b'FIRST SONG')
        self.assertEqual(self.js(['setGet'])[0],updated)
        self.assertEqual(c.ge_paint(),0)
    def test_para_song_selection_and_edit_return(self):
        # PARA turn picks a song, a press starts it; with none picked, a press opens the chain at its first block
        c=self.lib;self.install();c.ge_turn(1);c.ge_press();self.settle();self.assertEqual(c.ge_set_order(),1);self.assertEqual(c.ge_current_preset(),2)
        order=[c.ge_order(i) for i in range(9)]
        c.ge_press();self.assertEqual((c.ge_view(),c.ge_selected()),(0,order[0]))
        c.ge_turn(-1);self.assertEqual(c.ge_view(),15);self.assertEqual(c.ge_set_order(),1);self.assertEqual(c.ge_paint(),0)
    def test_hold_can_open_tuner_without_advancing_part(self):
        c=self.lib;self.install();c.ge_set_global(1,0);c.ge_foot_hold();self.settle()
        self.assertEqual(c.ge_view(),14);self.assertEqual((c.ge_set_order(),c.ge_set_part()),(0,0))
        c.ge_foot();self.settle();self.assertEqual(c.ge_view(),15);self.assertEqual(c.ge_current_preset(),0)
        c.ge_foot();self.settle();self.assertEqual(c.ge_set_part(),1)
    def test_missing_preset_does_not_advance_or_replace_sound(self):
        c=self.lib;self.data['songs'][0]['parts'][1]['preset']=59;self.install()
        revision=c.ge_actual_revision();c.ge_foot();self.settle()
        self.assertEqual(c.ge_current_preset(),0);self.assertEqual(c.ge_set_part(),0);self.assertEqual(c.ge_set_error(),1);self.assertEqual(c.ge_actual_revision(),revision)
    def test_hold_setting_on_pedal_and_persistence(self):
        c=self.lib;self.install();self.assertEqual(c.ge_set_hold(),0)
        c.ge_long_press();settings_nav.set_value(c,settings_nav.HOLD,1);settings_nav.leave(c);self.settle()
        self.assertEqual(c.ge_set_hold(),1);c.ge_reboot();self.settle();self.assertEqual(c.ge_set_hold(),1);self.assertEqual(c.ge_view(),15)
    def test_hold_back_on_chain_steps_to_previous_part(self):
        """FOOTSWITCH -> HOLD = BACK with LIST = SETLIST: a hold on the chain goes to the previous part (the view stays
        on the chain); HOLD = TUNER opens the tuner there and leaves the part."""
        c=self.lib;self.install();c.ge_set_global(1,1);c.ge_set_global(2,1)
        c.ge_foot();self.settle();c.ge_foot();self.settle();self.assertEqual((c.ge_set_order(),c.ge_set_part(),c.ge_current_preset()),(1,0,2))
        c.ge_press();self.assertEqual(c.ge_view(),0)
        c.ge_foot_hold();self.settle();self.assertEqual(c.ge_view(),0)
        self.assertEqual((c.ge_set_order(),c.ge_set_part(),c.ge_current_preset()),(0,1,1))
        c.ge_set_global(1,0);c.ge_foot_hold();self.settle();self.assertEqual(c.ge_view(),14);self.assertEqual((c.ge_set_order(),c.ge_set_part()),(0,1))
        c.ge_foot();self.settle();self.assertEqual(c.ge_view(),0)
    def test_backup_restore_includes_songs(self):
        self.install();p=str(ROOT/'build/setlist-test.frostbackup');self.js(['backup',p]);changed=copy.deepcopy(self.data);changed['name']='Other set'
        self.js(['setPut',changed]);self.assertEqual(self.js(['setGet'])[0]['name'],'Other set');self.js(['restore',p]);self.assertEqual(self.js(['setGet'])[0],self.data)
    def test_global_save_power_cuts_keep_complete_song_library(self):
        c=self.lib
        for cut in (1,2,3,4):
            for partial in (0,60,2048):
                c.ge_init();self.settle()
                for i in (0,1,2):c.ge_flash_save(i);self.settle()
                self.install();c.ge_flash_cut(cut,partial);c.ge_set_global(1,0)
                c.ge_flash_cut(0,0);c.ge_reboot();self.settle()
                self.assertEqual(self.js(['setGet'])[0],self.data,(cut,partial))
                self.assertEqual(c.ge_set_count(),3)
                self.assertIn(c.ge_set_hold(),(0,1,2))
    def test_malformed_song_with_valid_crcs_is_not_activated(self):
        c=self.lib;self.install();self.js(['setDamage']);c.ge_reboot();self.settle()
        self.assertEqual(c.ge_set_count(),0);self.assertEqual(c.ge_view(),15);self.assertEqual(c.ge_paint(),0)
    def test_older_backup_does_not_erase_setlist(self):
        self.install();p=ROOT/'build/setlist-old-backup.frostbackup';self.js(['backup',str(p)])
        backup=json.loads(p.read_text());backup['files']=[f for f in backup['files'] if f['kind']!='glb'];p.write_text(json.dumps(backup),encoding='utf-8')
        self.js(['restore',str(p)]);self.assertEqual(self.js(['setGet'])[0],self.data)
    def test_setlist_page_in_node(self):
        subprocess.run(['node',str(ROOT/'tests/js/setlist_view.mjs')],cwd=ROOT,check=True,capture_output=True,text=True)
    def test_format_validation_in_node(self):
        subprocess.run(['node',str(ROOT/'tests/js/setlist.mjs')],cwd=ROOT,check=True,capture_output=True,text=True)

if __name__=='__main__':unittest.main()
