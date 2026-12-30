"""Carousel input uses elapsed animation time even when no frames were drawn."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which("clang++"), "Requires the host C++ compiler")
class CarouselTimingTests(unittest.TestCase):
    def test_delayed_input_settles_animation_before_hit_testing_and_drag_origin(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            source = root / "timing.cpp"
            source.write_text(
                r'''#include "launcher/carousel.hpp"
#include <cassert>
#include <cmath>
int main(){
 std::istringstream tracks(R"tracks("Moon Lake.nds" 0 0 0 0 0 100
"Moon Lake.nds" 500 20 -12 10 45 80
"Moon Lake.nds" 1000 0 0 0 0 100
"Bad.nds" 0 0 0 0 0 100
"Bad.nds" 0 0 0 0 0 100
"Range.nds" 0 0 0 0 0 100
"Range.nds" 200 0 0 0 89 100
)tracks");
 auto motion=rgds::BreezeTrack::read(tracks);
 assert(motion.size()==1);
 auto& custom=motion.at("Moon Lake.nds");
 assert(std::abs(custom.at(.53).x-10)<1e-6);
 assert(std::abs(custom.at(.78).yaw-.785398)<1e-5);
 assert(std::abs(custom.at(1.28).x)<1e-6);
 // 3DS HOME toolbar: five cubes, one crossing the centre every two seconds.
 for(int i=0;i<5;++i){
  auto front=rgds::BreezeOrbit::at(i,i*2.);
  auto rear=rgds::BreezeOrbit::at(i,i*2.+5.);
  assert(std::abs(front.x)<.01 && front.size>90 && rear.size<60 && front.y>rear.y);
 }
 assert(rgds::breeze_cartridge_angle(3.3)==0);
 assert(std::abs(rgds::breeze_cartridge_angle(4)-3.14159265)<.001);
 assert(std::abs(rgds::breeze_cartridge_angle(9)-3.14159265)<.001);
 for(int i=3334;i<4665;i++){
  auto a=rgds::breeze_cartridge_angle(i*.001),b=rgds::breeze_cartridge_angle((i+1)*.001);
  assert(b>=a && b-a<.02);
 }
 // All four pinned-game paths start face-on and stay inside the banner.
 for(auto name: {"Starlight.nds", "Pulse.nds", "Aurora.nds", "Wave Rider.nds"}){
  auto first=rgds::BreezeGame::at(name,.27);
  assert(first.x==0 && first.y==0 && first.roll==0 && first.yaw==0 && first.scale==1);
  for(int ms=0;ms<10000;ms+=16){
   auto a=rgds::BreezeGame::at(name,ms*.001),b=rgds::BreezeGame::at(name,(ms+16)*.001);
   assert(std::abs(a.roll)<=11 && std::abs(a.yaw)<=1.08 && a.scale>=.81 && a.scale<=1.08);
   assert(std::abs(b.x-a.x)<2 && std::abs(b.y-a.y)<2.1 && std::abs(b.yaw-a.yaw)<.05);
  }
 }
 // Three cursor stops before scrolling. The fourth selection advances
 // a pitch at nearly constant speed, then releases the previous caption.
 // The near face narrows to an edge at 2.5s, then the far face catches the light.
 auto face=rgds::BreezeDisc::at(0),edge=rgds::BreezeDisc::at(2.5),back=rgds::BreezeDisc::at(3.5);
 assert(face.ratio > .8 && face.ratio < .9 && face.roll < -20);
 assert(std::abs(edge.ratio)<.001 && edge.strength<.01 && edge.roll < -100);
 assert(back.ratio < -.4 && back.strength > .75 && back.glint > face.glint);
 for(int ms=0;ms<10000;ms+=16){
  auto a=rgds::BreezeDisc::at(ms*.001),b=rgds::BreezeDisc::at((ms+16)*.001);
  assert(std::abs(a.ratio-b.ratio)<.02 && std::abs(a.roll-b.roll)<1.5);
  assert(a.strength>=0 && a.strength<=1);
 }
 rgds::BreezeMotion strip;
 constexpr int pitch=rgds::BreezeMotion::pitch;
 assert(strip.center(0,1)==320);
 assert(strip.center(1,3)==320 && strip.center(2,3)==320+pitch);
 strip.select(1,2,9,2,-1,500);
 assert(strip.first==0 && strip.offset(500)==0);
 strip.select(2,3,9,1,-1,1000);
 assert(strip.first==1 && strip.previous==1);
 for(int tick=0;tick<=10;++tick){
  unsigned ms=unsigned(std::lround(tick*1000./60));
  assert(std::abs(strip.offset(1000+ms)-pitch*(10-tick)/10.)<=1.);
 }
 assert(strip.age(1100)==0 && strip.age(1167)==0 && strip.age(1267)==100);
 int remaining=strip.offset(1080);
 strip.select(3,4,9,9,-1,1080);
 assert(strip.offset(1080)==remaining+pitch);
 strip.select(4,3,9,0,-1,1120);
 assert(strip.first==2 && strip.offset(1120)>0 && strip.offset(1287)==0);
 strip.select(0,8,9,3,-1,1400);
 assert(strip.first==6 && strip.offset(1400)==0);
 strip.select(8,0,9,4,-1,1600);
 assert(strip.first==0 && strip.offset(1600)==0);
 rgds::Carousel c;c.reset(1);c.select(0,20);
 // Thumb-edge grabs retain the exact position, even in large libraries.
 for(size_t count: {size_t(2),size_t(5),size_t(80),size_t(5000)}){
  for(double fraction: {0.0,.37,1.0}){
   double position=(count-1)*fraction;
   auto rail=rgds::RailGeometry::at(count,position);
   for(int x: {rail.thumb_left,rail.thumb_left+rail.thumb_width-1}){
    rgds::Carousel seek;seek.position=position;seek.seek_down(x,440,count,1000);
    seek.drag(x,count);assert(std::abs(seek.position-position)<1e-8);
    assert(seek.drag(-1000,count)==0);assert(seek.drag(2000,count)==count-1);
   }
  }
 }
 // A track press seeks, while empty/single-item libraries stay bounded.
 rgds::Carousel seek;seek.seek_down(550,440,5,1000);assert(seek.drag(550,5)==4);
 seek.seek_down(100,440,1,1000);assert(seek.drag(550,1)==0);
 assert(seek.drag(550,0)==0);
 // Presses respond immediately, release continuously, then return to idle.
 rgds::RailPress press;assert(!press.animating(1000,true));
 assert(press.set(true,1000,true));assert(press.value(1000)>0);
 assert(press.value(1050)>press.value(1000));assert(press.value(1100)==1);
 assert(!press.animating(1100,true));
 press.set(false,1200,true);assert(press.value(1200)==1);
 double released=press.value(1250);assert(released>0 && released<1);
 press.set(true,1250,true);assert(std::abs(press.value(1250)-released)<1e-8);
 press.set(false,1350,true);assert(press.value(1530)==0 && !press.animating(1530,true));
 press.set(true,1600,false);assert(press.value(1600,false)==1 && !press.animating(1600,false));
 press.set(false,1601,false);assert(press.value(1601,false)==0);
 // No update/draw happens for 280 ms. The next pointer-down must use the
 // completed target rather than the last rendered position at Games (1).
 assert(c.position==1 && c.moving);c.down(320,205,false,300);
 assert(c.position==0 && c.start_position==0 && !c.moving);
 assert(c.tapped(320,4)==0 && std::abs(c.position)<.08);
 // The drag origin is also the current target after an interrupted frame.
 c.dragging=false;c.reset(0);c.select(2,400);c.down(320,205,false,700);
 assert(c.start_position==2);assert(c.drag(184,5)==3);
 // A time sync must preserve an active drag rather than advance a tween.
 auto before=c.position;c.select(4,710);c.sync_input(1000);assert(c.position==before);
 // Arrow navigation starts its next tween from the elapsed previous target.
 c.dragging=false;c.reset(1);c.select(0,1200);c.sync_input(1500);c.select(1,1500);
 assert(c.from==0 && c.target==1 && c.moving);
 // A press before the animation has finished uses its actual intermediate
 // position; input synchronization does not force every tween to finish.
 c.reset(1);c.select(0,1600);c.down(320,205,false,1650);
 assert(c.position>0 && c.position<1 && c.start_position==c.position);
}
'''
            )
            binary = root / "timing"
            subprocess.run(
                [
                    "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "src"),
                    str(source), "-o",
                    str(binary)
                ],
                check=True,
                capture_output=True,
                text=True
            )
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=2)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
