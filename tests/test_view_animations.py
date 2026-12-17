"""Optional spring and push transitions: persistence, actual SDL rendering, input and idle cost."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT / 'build/host/rgds-launcher'


class ViewSpringTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('clang++'), 'C++ compiler required')
    def test_spring_bounds_interruptions_wraparound_and_hit_testing(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / 'spring.cpp'
            source.write_text(
                r'''#include "launcher/view_motion.hpp"
#include "launcher/settings.hpp"
#include <cassert>
int main(int argc,char**argv){
 assert(argc==2);
 rgds::Preferences saved;saved.view_style=rgds::ViewStyle::Push;saved.view_animations=true;
 auto pref_path=rgds::fs::path(argv[1])/"preferences.ini";rgds::save_preferences(pref_path,saved);
 auto loaded=rgds::load_preferences(pref_path);assert(loaded.view_style==rgds::ViewStyle::Push && loaded.view_animations);
 std::ofstream(pref_path.parent_path()/"ui.ini")<<"schema=1\nview_animations=1\nview_transition_style=future-style\n";
 loaded=rgds::load_preferences(pref_path);assert(loaded.view_style==rgds::ViewStyle::Spring && loaded.view_animations);
 rgds::Preferences prefs;assert(!prefs.view_animations && prefs.animations);
 rgds::ViewMotion panelMotion;
 panelMotion.world_duration=220;panelMotion.enter_x=96;
 for(double velocity : {1.05,1.25,1.4,1.55,1.8,1.9,2.2,2.6})
 for(auto route : {rgds::ViewTravel::Forward,rgds::ViewTravel::Back}){
  panelMotion.world_velocity=velocity;
  panelMotion.start(100,route);
  assert(panelMotion.pose(100).x==(route==rgds::ViewTravel::Forward?96:-96));
  for(unsigned n=101;n<=320;n++){
   assert(panelMotion.world_progress(n)>=panelMotion.world_progress(n-1));
   auto p=panelMotion.pose(n);
   assert(p.sx==1 && p.sy==1 && p.tilt==0);
   auto hit=panelMotion.unproject(200+int(std::round(p.x)),240,n);
   assert(std::abs(hit.first-200)<=1 && hit.second==240);
  }
  assert(panelMotion.world_progress(320)==1 && panelMotion.update(320) && !panelMotion.active());
 }
 rgds::ViewMotion m;assert(!m.update(100));assert(m.pose(100).sx==1);
 m.start(100);bool overshoot=false;
 for(unsigned n=100;n<640;n++){
  auto p=m.pose(n);assert(p.sx>.97 && p.sx<1.03 && p.sy>.97 && p.sy<1.03);assert(p.tilt==0);assert(std::abs(p.x)<35);
  if(p.x<0)overshoot=true;
  double angle=p.tilt*3.141592653589793/180;
  double dx=(180-320)*p.sx,dy=(220-240)*p.sy;
  int x=int(std::round(320+p.x+dx*std::cos(angle)-dy*std::sin(angle)));
  int y=int(std::round(240+p.y+dx*std::sin(angle)+dy*std::cos(angle)));
  auto hit=m.unproject(x,y,n);assert(std::abs(hit.first-180)<=1 && std::abs(hit.second-220)<=1);
 }
 rgds::ViewMotion screen;
 screen.enter_x = 84; screen.enter_y = -56; screen.bend = 36;
 for (auto travel : {rgds::ViewTravel::Forward, rgds::ViewTravel::Back}) {
  screen.start(100, travel);
  assert(screen.pose(100).x == (travel == rgds::ViewTravel::Forward ? 84 : -84));
  for (unsigned now = 100; now < 640; ++now) {
   auto p = screen.pose(now);
   auto hit = screen.unproject(int(std::round(320 + p.x - 140 * p.sx)),
                               int(std::round(240 + p.y - 20 * p.sy)), now);
   assert(std::abs(hit.first - 180) <= 1 && std::abs(hit.second - 220) <= 1);
  }
  assert(screen.pose(640).x == 0 && screen.pose(640).y == 0);
 }
 rgds::ViewMotion push;
 for(auto route:{rgds::ViewTravel::Forward,rgds::ViewTravel::Back,rgds::ViewTravel::Left,rgds::ViewTravel::Right}){
  push.start(100,route,rgds::ViewStyle::Push);double previous=1;
  for(unsigned n=100;n<520;n++){
   auto layers=push.push(n);auto p=push.pose(n);
   assert(p.y==0 && p.sx==1 && p.sy==1 && p.tilt==0 && p.trail==0);
   assert(std::abs(layers.incoming)<=640 && std::abs(layers.outgoing)<=640);
   assert(std::abs(layers.incoming)<=previous*640+0.001);previous=std::abs(layers.incoming)/640;
   assert(push.element(0,{24,96,566,66},true,n).x==0 && push.element(0,{24,96,566,66},true,n).y==0 && push.accent(0,n)==0);
   int x=int(std::round(180+p.x));auto hit=push.unproject(x,220,n);assert(std::abs(hit.first-180)<=1 && hit.second==220);
  }
  assert(push.pose(520).x==0);assert(push.update(520) && !push.active() && !push.update(521));
 }
 push.start(100,rgds::ViewTravel::Forward,rgds::ViewStyle::Push);auto enter=push.push(100);assert(enter.incoming==640 && enter.outgoing==0 && enter.incoming_above);
 push.start(100,rgds::ViewTravel::Back,rgds::ViewStyle::Push);auto leave=push.push(100);assert(leave.incoming==-160 && leave.outgoing==0 && !leave.incoming_above);
 push.start(UINT32_MAX-100,rgds::ViewTravel::Back,rgds::ViewStyle::Push);assert(push.update(30) && push.running);push.update(400);assert(!push.running);
 assert(overshoot);assert(m.update(720));assert(!m.running && !m.update(721));
 assert(m.pose(580).sx==1 && m.pose(580).x==0);
 m.start(800);auto forward=m.pose(800);m.start(820,rgds::ViewTravel::Back);auto back=m.pose(820);assert(back.x<0 && forward.x>0 && back.sx>1 && forward.sx<1);
 m.stop();assert(m.unproject(180,220,621)==std::make_pair(180,220));
 assert(m.fade(621)==1);m.start(1000);assert(m.fade(990)==0 && m.fade(1000)==0 && m.fade(1190)==.5 && m.fade(1380)==1);m.stop();
 m.start(UINT32_MAX-100);assert(m.update(30) && m.running);m.update(600);assert(!m.running);
 rgds::MotionRect first{24,96,566,66},last{24,342,566,66};
 m.interact(1000,60,120);assert(m.energy==1);m.interact(1060,60,120);assert(m.energy>1 && m.energy<=1.05);
 m.start(1060);auto variant=m.variant;auto e=m.element(0,first,true,1100);
 auto same=m.element(0,first,true,1100);assert(e.x==same.x && e.y==same.y);
 auto other=m.element(3,last,false,1130);assert(e.x!=other.x || e.y!=other.y);
 m.start(1200);assert(m.variant!=variant);
 for(unsigned t=1200;t<1820;t++)for(unsigned id=0;id<64;id++){
  auto offset=m.element(id,first,id==0,t);assert(std::abs(offset.x)<10 && std::abs(offset.y)<12);
 }
 m.update(1820);auto rest=m.element(0,first,true,1820);assert(!m.active() && rest.x==0 && rest.y==0);
 m.interact(2400);assert(m.energy==1);auto focus=m.element(0,first,true,2460),neighbour=m.element(1,last,false,2460);
 assert(std::abs(focus.y)>std::abs(neighbour.y));m.update(2700);assert(!m.active());
 rgds::MotionHits hits;hits.add(first,20,-10,96,412);
 assert(hits.unproject(60,100)==std::make_pair(40,110));
 assert(hits.unproject(60,90)==std::make_pair(60,90)); // clipped pixels never capture a tap
 hits.add({24,96,566,66},-3,2);assert(hits.unproject(60,100)==std::make_pair(63,98));
 for(int i=0;i<100;i++)hits.add(first,0,0);assert(hits.count==64);hits.clear();assert(hits.count==0);
}
'''
            )
            binary = Path(folder) / 'spring'
            subprocess.run(
                ['clang++', '-std=c++17', '-I' + str(ROOT / 'src'),
                 str(source), '-o', str(binary)],
                check=True,
                capture_output=True
            )
            subprocess.run([str(binary), folder], check=True)


@unittest.skipUnless(BINARY.exists(), 'Build the host launcher first')
class ViewAnimationUITests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        (self.root / 'preferences.ini').write_text('schema=1\nmode=light\nfont=rounded\n')

    def run_ui(self, script='', entry=('--settings',), seconds=2, env_extra=None):
        (self.root / 'input').write_text(script)
        result = subprocess.run(
            [
                str(BINARY), '--preview', '--data',
                str(self.root), '--state',
                str(self.root / 'state'), '--input-script',
                str(self.root / 'input'), '--seconds',
                str(seconds), '--cache-report',
                str(self.root / 'report'), *entry
            ],
            cwd=ROOT,
            env=dict(os.environ, SDL_VIDEODRIVER='dummy', **(env_extra or {})),
            capture_output=True,
            text=True,
            timeout=8
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads((self.root / 'report').read_text())

    def enable(self, enabled=True, general=True, style="spring"):
        (self.root / 'ui.ini').write_text(
            f'schema=1\nanimations={int(general)}\nview_animations={int(enabled)}\nview_transition_style={style}\n'
        )

    def assert_settled(self, report):
        self.assertFalse(report['view_animation_active'])
        self.assertFalse(report['view_canvas_failed'])
        self.assertEqual(report['render_file_reads'], 0)
        # Idle frames stay out; a transition is ~23 frames since animations pace at 60 fps (2026-11-25), not 30.
        self.assertLess(report['frames'], 180)

    def test_legacy_preferences_and_default_do_not_enable_view_motion(self):
        for entry in (('--settings',), ('--game-menu',)):
            report = self.run_ui('100 key A\n', entry)
            self.assertEqual(report['view_animations'], 0)
            self.assertEqual(report['view_animation_frames'], 0)
            self.assertEqual(report['element_moves'], 0)

    def test_touch_toggle_persists_and_keyboard_disables(self):
        report = self.run_ui('100 click 180 240\n', ('--settings', '--section', 'motion'))
        self.assertTrue(report['view_animations'])
        self.assertIn('view_animations=1\n', (self.root / 'ui.ini').read_text())
        self.assertGreater(report['view_animation_frames'], 0)
        self.assert_settled(report)
        report = self.run_ui('100 key Left\n', ())
        self.assertFalse(report['view_animations'])
        self.assertIn('view_animations=0\n', (self.root / 'ui.ini').read_text())

    def test_launcher_changes_animate_and_return_to_idle(self):
        self.enable()
        short = self.run_ui('100 key A\n800 key Escape\n')
        self.assertEqual(short['view_transitions'], 2)
        self.assertEqual(short['back_transitions'], 1)
        self.assertGreater(short['element_moves'], 0)
        self.assertGreater(short['view_animation_frames'], 10)
        self.assert_settled(short)
        long = self.run_ui('100 key A\n800 key Escape\n', seconds=3)
        self.assertLessEqual(long['frames'], short['frames'] + 12)

    def test_game_menu_subpage_and_back_animate(self):
        self.enable()
        report = self.run_ui('100 key Down\n140 key Down\n180 key Right\n220 key A\n900 key Escape\n', ('--game-menu',))
        self.assertIn(11, report['visited_pages'])  # Sound
        self.assertEqual(report['page'], 12)  # QuickMenu
        self.assertEqual(report['back_transitions'], 1)  # Back to a higher enum is still backwards.
        self.assertGreater(report['element_moves'], 0)
        self.assertEqual(report['view_transitions'], 2)
        self.assertGreater(report['view_animation_frames'], 10)
        self.assert_settled(report)

    def test_rapid_navigation_does_not_queue_or_block_input(self):
        self.enable()
        # Let the initial page render before reversing mid-transition.
        report = self.run_ui('400 key A\n480 key Escape\n560 key A\n640 key Escape\n')
        self.assertEqual(report['page'], 1)
        self.assertEqual(report['view_transitions'], 4)
        self.assert_settled(report)

    def test_focus_reacts_without_navigating_and_settles(self):
        self.enable()
        report = self.run_ui('200 key Down\n280 key Down\n')
        self.assertEqual(report['page'], 1)
        self.assertEqual(report['view_transitions'], 0)
        self.assertGreater(report['element_moves'], 0)
        self.assertGreater(report['view_energy'], 1)
        self.assert_settled(report)

    def test_touch_during_view_motion_still_opens_the_visible_control(self):
        self.enable()
        # Theme enters at 100 ms. At 340 ms the visible Accent colour row is
        # settling close to its final centre; the inverse map tracks both layers.
        report = self.run_ui('100 key A\n340 click 300 211\n')
        self.assertEqual(report['page'], 37)  # Colours
        self.assertEqual(report['view_transitions'], 2)
        self.assert_settled(report)

    def test_home_and_library_layout_changes_animate(self):
        self.enable()
        report = self.run_ui(
            '100 key A\n800 key Y\n1000 key Down\n1100 key Right\n1200 key A\n1800 key Escape\n', ('--home',),
            seconds=3
        )
        self.assertFalse(report['home_menu'])
        self.assertGreaterEqual(report['view_transitions'], 2)
        self.assertGreater(report['view_animation_frames'], 10)
        self.assert_settled(report)

    def test_back_from_home_bar_pages_returns_home(self):
        self.enable()
        (self.root / 'ui.ini').write_text('schema=1\nanimations=1\nview_animations=1\nhome_layout=column\n')
        for button, page in (('A', 5), ('Right\n700 key A', 27)):
            report = self.run_ui(
                f'100 key Up\n150 key Up\n200 key Up\n250 key Up\n300 key Down\n350 key Down\n400 key Down\n450 key Down\n500 key Down\n600 key {button}\n',
                ('--home',),
                seconds=2
            )
            self.assertEqual(report['page'], page, report)
            report = self.run_ui(
                f'100 key Up\n150 key Up\n200 key Up\n250 key Up\n300 key Down\n350 key Down\n400 key Down\n450 key Down\n500 key Down\n600 key {button}\n1500 key Escape\n',
                ('--home',),
                seconds=3
            )
            self.assertEqual(report['page'], 0, report)
            self.assertTrue(report['home_menu'])
            self.assertEqual(report['back_transitions'], 1)

    def test_push_selection_is_optional_and_persists_with_touch_and_controller(self):
        report = self.run_ui('100 click 430 290\n', ('--settings', '--section', 'motion'))
        self.assertEqual(report['view_transition_style'], 'push')
        self.assertFalse(report['view_animations'])  # Choosing a style leaves motion off.
        self.assertIn('view_transition_style=push\n', (self.root / 'ui.ini').read_text())
        report = self.run_ui('100 key Left\n', ())  # Restore focus on the style row.
        self.assertEqual(report['view_transition_style'], 'spring')
        self.assertFalse(report['view_animations'])
        report = self.run_ui('100 key Right\n', ())
        self.assertEqual(report['view_transition_style'], 'push')
        report = self.run_ui('100 key Right\n', ())
        self.assertEqual(report['view_transition_style'], 'zoom')
        self.assertIn('view_transition_style=zoom\n', (self.root / 'ui.ini').read_text())
        self.assert_settled(report)

    def test_zoom_navigation_composites_and_speed_persists(self):
        self.enable(style='zoom')
        script = '100 key A\n550 click 300 211\n1000 key Escape\n1450 key Escape\n'
        report = self.run_ui(script, seconds=3)
        self.assertEqual(report['view_transition_style'], 'zoom')
        self.assertEqual(report['view_transitions'], 4)
        self.assertGreater(report['push_animation_frames'], 20)
        self.assertEqual(report['element_moves'], 0)
        self.assert_settled(report)
        # Speed: the fourth card; Left picks Snappy and is saved.
        self.run_ui('100 click 320 372\n', ('--settings', '--section', 'motion'))
        self.assertIn('view_transition_speed=snappy\n', (self.root / 'ui.ini').read_text())

    def test_push_parent_navigation_and_idle(self):
        self.enable(style='push')
        script = '100 key A\n550 click 300 211\n1000 key Escape\n1450 key Escape\n'
        report = self.run_ui(script, seconds=3)
        self.assertEqual(report['view_transition_style'], 'push')
        self.assertEqual(report['view_transitions'], 4)
        self.assertEqual(report['back_transitions'], 2)
        self.assertEqual(report['page'], 1)
        self.assertGreater(report['push_animation_frames'], 20)
        self.assertEqual(report['element_moves'], 0)
        self.assert_settled(report)
        long = self.run_ui(script, seconds=4)
        self.assertLessEqual(long['frames'], report['frames'] + 12)

    def test_push_rapid_reversal_and_game_menu_back(self):
        self.enable(style='push')
        # Let the initial page render before reversing mid-transition.
        report = self.run_ui('400 key A\n480 key Escape\n560 key A\n640 key Escape\n')
        self.assertEqual(report['page'], 1)
        self.assertEqual(report['view_transitions'], 4)
        self.assertGreater(report['push_animation_frames'], 0)
        self.assert_settled(report)
        report = self.run_ui('100 key Down\n140 key Down\n180 key Right\n220 key A\n700 key Escape\n', ('--game-menu',))
        self.assertEqual(report['page'], 12)
        self.assertEqual(report['back_transitions'], 1)
        self.assertEqual(report['view_transitions'], 2)
        self.assertGreater(report['push_animation_frames'], 10)
        self.assert_settled(report)

    def test_pictochat_opens_and_closes_with_the_view_transition(self):
        (self.root / 'state').write_text('1 0 0 ""\nhome 4\n')
        (self.root /
         'ui.ini').write_text('schema=1\nhome_layout=carousel\nbackground=plain\nanimations=1\nview_animations=1\n')
        report = self.run_ui('100 key A\n160 key-up A\n600 key Escape\n', ('--home',), seconds=3)
        self.assertEqual(report['view_transitions'], 2)
        self.assertEqual(report['back_transitions'], 1)
        self.assert_settled(report)

    def test_pictochat_rooms_travel_like_pages(self):
        # Lobby -> Room A -> Lobby -> out: each step in travels forward, each Back travels out.
        (self.root / 'state').write_text('1 0 0 ""\nhome 4\n')
        for style in ('spring', 'push'):
            (self.root / 'ui.ini').write_text(
                'schema=1\nhome_layout=carousel\nbackground=plain\nanimations=1\nview_animations=1\n'
                f'view_transition_style={style}\n'
            )
            report = self.run_ui(
                '100 key A\n160 key-up A\n700 key A\n760 key-up A\n1300 key Escape\n1900 key Escape\n', ('--home',),
                seconds=3
            )
            self.assertFalse(report['chat_open'], style)
            self.assertEqual(report['view_transitions'], 4, style)
            self.assertEqual(report['back_transitions'], 2, style)
            self.assert_settled(report)

    def test_push_touch_only_activates_the_incoming_page(self):
        self.enable(style='push')
        report = self.run_ui('100 key A\n130 click 70 50\n')
        self.assertEqual(report['page'], 2)  # The old Settings page is still visible on the left.
        self.assertEqual(report['view_transitions'], 1)
        self.assert_settled(report)
        report = self.run_ui('100 key A\n430 click 312 211\n')
        self.assertEqual(report['page'], 37)  # Visible Accent colour row during the push.
        self.assertGreaterEqual(report['view_transitions'], 2)
        self.assert_settled(report)

    def test_push_restored_subpage_back_then_reopen_is_forward(self):
        self.enable(style='push')
        (self.root / 'state').write_text('1 0 1 ""\n33 0 0\n')
        report = self.run_ui('100 key Escape\n600 key A\n', ())
        self.assertEqual(report['page'], 33)
        self.assertEqual(report['back_transitions'], 1)
        self.assertEqual(report['view_transitions'], 2)
        self.assertGreater(report['push_animation_frames'], 10)
        self.assert_settled(report)

    def test_push_master_off_and_unknown_style_fallback(self):
        self.enable(general=False, style='push')
        report = self.run_ui('100 key A\n')
        self.assertEqual(report['push_animation_frames'], 0)
        self.assert_settled(report)
        self.enable(style='future-style')
        report = self.run_ui('100 key Escape\n700 key A\n')
        self.assertEqual(report['view_transition_style'], 'spring')
        self.assertGreater(report['view_animation_frames'], 0)
        self.assertEqual(report['push_animation_frames'], 0)
        self.assert_settled(report)

    @unittest.skipUnless(shutil.which('clang++') and shutil.which('sdl2-config'), 'SDL compiler required')
    def test_renderer_without_targets_falls_back_to_instant_views(self):
        self.enable()
        source = self.root / 'fallback.cpp'
        library = self.root / 'fallback.dylib'
        source.write_text(
            '#include <SDL.h>\nextern "C" int SDL_SetRenderTarget(SDL_Renderer*,SDL_Texture*){return -1;}\n'
        )
        flags = subprocess.check_output(['sdl2-config', '--cflags', '--libs'], text=True).split()
        subprocess.run(
            ['clang++', '-shared', '-fPIC', str(source), *flags, '-o',
             str(library)], check=True, capture_output=True
        )
        for style in ('spring', 'push'):
            with self.subTest(style=style):
                self.enable(style=style)
                report = self.run_ui('100 key A\n', env_extra={'RGDS_SDL_LIBRARY': str(library)})
                self.assertEqual(report['page'], 2)
                self.assertTrue(report['view_canvas_failed'])
                self.assertEqual(report['view_animation_frames'], 0)
                self.assertFalse(report['view_animation_active'])

    def test_master_motion_off_suppresses_view_effect(self):
        self.enable(general=False)
        report = self.run_ui('100 key A\n')
        self.assertEqual(report['view_animation_frames'], 0)
        self.assert_settled(report)

    def test_upper_screen_only_crossfades_and_never_steps_back(self):
        for style in ('spring', 'push', 'zoom'):
            with self.subTest(style=style):
                self.enable(style=style)
                (self.root /
                 'ui.ini').write_text((self.root / 'ui.ini').read_text() + 'home_layout=carousel\nbackground=plain\n')
                report = self.run_ui('300 key A\n1200 key Escape\n', ('--home',), seconds=3)
                self.assertEqual(report['view_transitions'], 2, style)
                self.assertGreater(report['top_animation_frames'], 6, style)
                self.assertEqual(report['top_fade_reversals'], 0, style)
                self.assert_settled(report)
        self.enable(enabled=False)
        report = self.run_ui('300 key A\n1200 key Escape\n', ('--home',), seconds=3)
        self.assertEqual(report['top_animation_frames'], 0)

    def test_settings_flick_coasts_past_the_finger_and_settles(self):
        self.enable()
        report = self.run_ui(
            '100 tap 300 300\n116 drag 300 282\n132 drag 300 256\n148 drag 300 222\n164 drag 300 182\n180 drag 300 140\n196 release\n',
            seconds=2
        )
        self.assertGreater(report['kinetic_frames'], 5)
        self.assertGreater(report['list_scroll'], 160)  # further than the finger's 160 px
        self.assertFalse(report['kinetics_active'])
        self.assertEqual(report['page'], 1)  # a swipe, not a tap on a row

    def test_filter_sheet_rises_and_slides_away(self):
        self.enable()
        report = self.run_ui('300 key Y\n1200 key Escape\n', ('--library',), seconds=3)
        self.assertGreater(report['sheet_frames'], 6)
        self.assert_settled(report)

    def test_home_gesture_drags_the_page_away(self):
        self.enable()
        (self.root / 'ui.ini'
         ).write_text((self.root / 'ui.ini').read_text() + 'gestures=1\nhome_layout=carousel\nbackground=plain\n')
        swipe = ''.join('%d drag 320 %d\n' % (700 + i * 16, 474 - i * 30) for i in range(1, 7))
        report = self.run_ui('100 key A\n700 tap 320 474\n' + swipe + '820 release\n', ('--home',), seconds=3)
        self.assertTrue(report['home_menu'])
        self.assertGreater(report['gesture_frames'], 3)
        self.assertFalse(report['kinetics_active'])
        self.assert_settled(report)

    def test_the_home_card_is_the_whole_transition(self):
        # 2026-11-25 on the RG DS Plus: after the card flew off, a Back slide ran under it as well, so the page that
        # left showed twice. The upper panel still crossfades on the same motion.
        for style in ('push', 'spring', 'zoom'):
            self.enable(style=style)
            (self.root / 'ui.ini'
             ).write_text((self.root / 'ui.ini').read_text() + 'gestures=1\nhome_layout=carousel\nbackground=plain\n')
            swipe = ''.join('%d drag 320 %d\n' % (900 + i * 16, 474 - i * 30) for i in range(1, 7))
            report = self.run_ui('900 tap 320 474\n' + swipe + '1020 release\n', ('--library',), seconds=3)
            self.assertTrue(report['home_menu'], style)
            self.assertGreater(report['gesture_frames'], 3, style)
            self.assertEqual(report['view_animation_frames'], 0, style)  # no slide, spring or zoom of the lower page
            self.assertGreater(report['top_animation_frames'], 0, style)
            self.assert_settled(report)

    def home_swipe(self, moves, release_at):
        self.enable()
        (self.root / 'ui.ini'
         ).write_text((self.root / 'ui.ini').read_text() + 'gestures=1\nhome_layout=carousel\nbackground=plain\n')
        drags = ''.join('%d drag %d %d\n' % move for move in moves)
        return self.run_ui('100 key A\n700 tap 320 474\n' + drags + '%d release\n' % release_at, ('--home',), seconds=3)

    def test_a_short_quick_flick_goes_home(self):
        # 60 px in 64 ms: short of the reach, but thrown, as on a phone.
        report = self.home_swipe([(700 + i * 16, 320, 474 - i * 15) for i in range(1, 5)], 776)
        self.assertTrue(report['home_menu'])
        self.assert_settled(report)

    def test_a_slow_short_pull_springs_back(self):
        report = self.home_swipe([(700 + i * 60, 320, 474 - i * 15) for i in range(1, 5)], 1000)
        self.assertFalse(report['home_menu'])
        self.assertFalse(report['kinetics_active'])
        self.assert_settled(report)

    def test_pulling_back_down_before_lifting_cancels(self):
        up = [(700 + i * 16, 320, 474 - i * 30) for i in range(1, 7)]
        down = [(796 + i * 16, 320, 294 + i * 20) for i in range(1, 5)]
        report = self.home_swipe(up + down, 870)
        self.assertFalse(report['home_menu'])
        self.assert_settled(report)

    def test_back_returns_to_the_tile_the_library_was_entered_from(self):
        # Recents, then All games through the Filter sheet, then Back: Home lands on Recents again.
        (self.root / 'state').write_text('1 0 0 ""\nhome 3\n')
        (self.root / 'ui.ini').write_text('schema=1\nhome_layout=carousel\nbackground=plain\n')
        report = self.run_ui(
            '200 key A\n600 key Y\n900 key Left\n1000 key Left\n1100 key A\n1400 key Escape\n1800 key Escape\n',
            ('--home',),
            seconds=3
        )
        self.assertTrue(report['home_menu'])
        self.assertEqual(report['home_origin'], 3)
        self.assertIn('home 3', (self.root / 'state').read_text())


if __name__ == '__main__': unittest.main()
