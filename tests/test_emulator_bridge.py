"""Drive the actual bridge with a fake clock/audio/input and real state files."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


@unittest.skipUnless(shutil.which("clang++") and shutil.which("sdl2-config"), "C++/SDL headers required")
class EmulatorBridgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.folder = Path(cls.temp.name)
        cls.binary = cls.folder / "bridge-test"
        source = cls.folder / "test.cpp"
        source.write_text(
            r'''
#define RGDS_BRIDGE_TESTS
#define RGDS_BRIDGE_PROFILE
#include "platform/emulator_bridge.cpp"
#include <cassert>
int fake_peep(SDL_Event* output,int,SDL_eventaction,Uint32,Uint32){
 output[0]={};output[0].type=SDL_JOYBUTTONDOWN;output[0].jbutton.button=8;
 output[1]={};output[1].type=SDL_JOYBUTTONDOWN;output[1].jbutton.button=0;return 2;
}
int adapter_draws=0,thread_switches=0,graphics_switches=0;
int fake_graphics(int scale,int smooth,int skip){++graphics_switches;assert(smooth==1 && skip==0);return scale!=4;}
int fake_threading(int){++thread_switches;return 1;}
int filter_calls=0,last_filter=-1;
int fake_filter(int mode){++filter_calls;last_filter=mode;return mode!=2;}
int adaptive_calls=0,last_adaptive=-1;
int fake_adaptive(int on){++adaptive_calls;last_adaptive=on;return 1;}
int play_views=0,last_fit=-1,last_second=-1;std::string last_frame;
int play_colours=0,last_palette=-1,last_correction=-1;
int fake_play_color(int palette,int correction){++play_colours;last_palette=palette;last_correction=correction;return palette>=0 && palette<8 && correction>=0 && correction<3;}
int fake_play_graphics(int fit,int second,const char* frame){++play_views;last_fit=fit;last_second=second;last_frame=frame;return fit>=0 && fit<=3 && second>=0 && second<=2;}
// DSCore's cheat hooks: three codes, the first two in one exclusive group, the third a note.
int cheat_states[3]={0,1,-1};int cheat_sets=0;
int fake_cheat_count(){return 3;}
int fake_cheat_group_count(){return 1;}
int fake_cheat_entry(int i,const char** name,const char** description,int* group,int* state){
 static const char* names[]={"Infinite lives","Max coins","Notes"};if(i<0 || i>2)return 0;
 *name=names[i];*description=i==1?"All the\ncoins":"";*group=i==2?-1:0;*state=cheat_states[i];return 1;}
int fake_cheat_group(int g,const char** name,int* exclusive){if(g!=0)return 0;*name="Items";*exclusive=1;return 1;}
int fake_set_cheat(int i,int on){++cheat_sets;if(i<0 || i>1)return 0;cheat_states[i]=on;if(on)cheat_states[1-i]=0;return 1;}
int fake_copy(SDL_Renderer*,SDL_Texture*,const SDL_Rect*,const SDL_Rect*){++adapter_draws;return 0;}
Uint8 fake_button(SDL_Joystick*,int button){return button<13?1:0;}
Uint8 native_keys[512]{};
const Uint8* fake_keys(int* count){*count=512;return native_keys;}
// The capture's SDL surface and BMP writer, for the direct-present hook: raw RGBA bytes instead of a BMP.
SDL_Surface* fake_surface(Uint32,int w,int h,int,Uint32 format){auto* s=new SDL_Surface{};auto* f=new SDL_PixelFormat{};f->format=format;f->BytesPerPixel=4;s->format=f;s->w=w;s->h=h;s->pitch=w*4;s->pixels=calloc(size_t(w)*h,4);return s;}
void fake_free_surface(SDL_Surface* s){if(!s)return;free(s->pixels);delete s->format;delete s;}
SDL_RWops* fake_rw(const char* path,const char* mode){return reinterpret_cast<SDL_RWops*>(fopen(path,mode));}
int fake_save_bmp(SDL_Surface* s,SDL_RWops* rw,int){auto* f=reinterpret_cast<FILE*>(rw);fwrite(s->pixels,1,size_t(s->pitch)*s->h,f);fclose(f);return 0;}
// DSCore's own screen filters on its direct present (screen_filter.cpp): DS Classic and DS Lite, and Off.
int screen_filter_id=-1;
int fake_screen_filter(int id){if(id!=0&&id!=21&&id!=22)return 0;screen_filter_id=id;return 1;}
int locked=0;
int fake_speed_locked(){return locked;}
extern "C" void* dlsym(void*,const char* name){
 if(!std::strcmp(name,"rgds_speed_locked"))return reinterpret_cast<void*>(&fake_speed_locked);
 if(!std::strcmp(name,"rgds_set_screen_filter"))return reinterpret_cast<void*>(&fake_screen_filter);
 if(!std::strcmp(name,"rgds_set_graphics"))return reinterpret_cast<void*>(&fake_graphics);
 if(!std::strcmp(name,"SDL_CreateRGBSurfaceWithFormat"))return reinterpret_cast<void*>(&fake_surface);
 if(!std::strcmp(name,"SDL_FreeSurface"))return reinterpret_cast<void*>(&fake_free_surface);
 if(!std::strcmp(name,"SDL_RWFromFile"))return reinterpret_cast<void*>(&fake_rw);
 if(!std::strcmp(name,"SDL_SaveBMP_RW"))return reinterpret_cast<void*>(&fake_save_bmp);
 if(!std::strcmp(name,"rgds_set_filter2d"))return reinterpret_cast<void*>(&fake_filter);
 if(!std::strcmp(name,"rgds_set_adaptive"))return reinterpret_cast<void*>(&fake_adaptive);
 if(!std::strcmp(name,"rgds_set_threaded_3d"))return reinterpret_cast<void*>(&fake_threading);
 if(!std::strcmp(name,"rgds_play_set_graphics"))return reinterpret_cast<void*>(&fake_play_graphics);
 if(!std::strcmp(name,"rgds_play_set_color"))return reinterpret_cast<void*>(&fake_play_color);
 if(!std::strcmp(name,"rgds_cheat_count"))return reinterpret_cast<void*>(&fake_cheat_count);
 if(!std::strcmp(name,"rgds_cheat_group_count"))return reinterpret_cast<void*>(&fake_cheat_group_count);
 if(!std::strcmp(name,"rgds_cheat_entry"))return reinterpret_cast<void*>(&fake_cheat_entry);
 if(!std::strcmp(name,"rgds_cheat_group"))return reinterpret_cast<void*>(&fake_cheat_group);
 if(!std::strcmp(name,"rgds_set_cheat"))return reinterpret_cast<void*>(&fake_set_cheat);
 if(!std::strcmp(name,"SDL_RenderCopy"))return reinterpret_cast<void*>(&fake_copy);
 if(!std::strcmp(name,"SDL_PeepEvents"))return reinterpret_cast<void*>(&fake_peep);
 if(!std::strcmp(name,"SDL_JoystickGetButton"))return reinterpret_cast<void*>(&fake_button);
 if(!std::strcmp(name,"SDL_GetKeyboardState"))return reinterpret_cast<void*>(&fake_keys);
 return nullptr;
}
std::string state(){std::ifstream file(control+".result");return std::string(std::istreambuf_iterator<char>(file),{});}
void command(const char* id,const char* action){std::ofstream file(control);file<<id<<' '<<action<<'\n';}
int main(int argc,char** argv){
 assert(argc==3 || argc==4);fs::path root=argv[1];fs::create_directories(root/"states");
 setenv("RGDS_CORE",argv[2],1);setenv("RGDS_SHARED_MENU","1",1);
 std::ofstream(root/"controls.ini")<<"schema=1\nshortcut=anbernic\nshortcut_action=menu\n";setenv("RGDS_CONTROLS_GLOBAL",(root/"controls.ini").c_str(),1);
 setenv("RGDS_CONTROL_FILE",(root/"control").c_str(),1);setenv("RGDS_STATE_DIR",(root/"states").c_str(),1);
 setenv("RGDS_STATE_SLOT",(root/"states/slot.dss").c_str(),1);setenv("RGDS_AUTOSTATE_FILE",(root/"auto.dss").c_str(),1);
 if(argc==4)setenv("RGDS_STATE_ATOMIC_REPLACE","1",1);
 initialize();
 if(argc==4 && std::string(argv[3])=="graphics"){
   setenv("RGDS_OWN_FF_HUD","1",1);
   command("graphics-1","graphics:3:1:0");test_time=30;tick();
   assert(graphics_switches==0 && !pending_graphics_token.empty());
   test_time=60;tick();assert(graphics_switches==0);
   SDL_Event event{};SDL_PollEvent(&event);
   assert(graphics_switches==1 && pending_graphics_token.empty() && enhanced_game_texture);
   assert(state().find("token=graphics-1")!=std::string::npos && state().find("state=graphics-applied")!=std::string::npos);
   command("graphics-fail","graphics:4:1:0");test_time=90;SDL_PollEvent(&event);
   assert(graphics_switches==2 && enhanced_game_texture && state().find("state=graphics-failed")!=std::string::npos);
   command("graphics-invalid","graphics:2:1:0extra");test_time=120;SDL_PollEvent(&event);
   assert(graphics_switches==2 && state().find("state=graphics-failed")!=std::string::npos);
   command("graphics-panel","graphics:25:1:0");test_time=150;SDL_PollEvent(&event);
   assert(graphics_switches==3 && enhanced_game_texture && state().find("state=graphics-applied")!=std::string::npos);
   command("graphics-minus","graphics:-1:1:0");test_time=178;SDL_PollEvent(&event);
   assert(state().find("token=graphics-minus\n")!=std::string::npos && state().find("graphics-failed")!=std::string::npos);
   command("graphics-other","graphics:6:1:0");test_time=180;SDL_PollEvent(&event);
   assert(graphics_switches==3 && state().find("state=graphics-failed")!=std::string::npos);
   command("graphics-native","graphics:1:1:0");test_time=210;SDL_PollEvent(&event);
   assert(graphics_switches==4 && !enhanced_game_texture);
   // The 2D filter waits for the same safe point and never touches the renderer.
   command("filter-1","filter2d:1");test_time=180;tick();
   assert(filter_calls==0 && !pending_filter2d_token.empty());
   test_time=210;SDL_PollEvent(&event);
   assert(enhanced_game_texture); // CPU 2D scaling alone produces panel-sized textures.
   assert(filter_calls==1 && last_filter==1 && pending_filter2d_token.empty() && graphics_switches==4);
   assert(state().find("token=filter-1")!=std::string::npos && state().find("state=filter2d-applied")!=std::string::npos);
   command("filter-fail","filter2d:2");test_time=240;SDL_PollEvent(&event);
   assert(enhanced_game_texture); // Failed switch keeps the existing texture layout.
   assert(filter_calls==2 && state().find("state=filter2d-failed")!=std::string::npos);
   command("filter-bad","filter2d:6");test_time=270;SDL_PollEvent(&event);
   assert(enhanced_game_texture); // Failed switch keeps the existing texture layout.
   assert(filter_calls==2 && state().find("state=filter2d-failed")!=std::string::npos);
   command("filter-junk","filter2d:1x");test_time=300;SDL_PollEvent(&event);
   assert(filter_calls==2 && state().find("token=filter-junk")!=std::string::npos && state().find("state=filter2d-failed")!=std::string::npos);
   // Heavy 3D scenes applies at once (an atomic in the engine), and only 0/1.
   command("adaptive-off","adaptive:0");test_time=330;tick();
   assert(adaptive_calls==1 && last_adaptive==0 && state().find("state=adaptive-off")!=std::string::npos);
   command("adaptive-bad","adaptive:2");test_time=360;tick();
   assert(adaptive_calls==1 && state().find("token=adaptive-off")!=std::string::npos);   // unknown commands get no answer
   return 0;
 }
 if(argc==4 && std::string(argv[3])=="play-graphics"){
   // RG DS Play's view: applied at once through its export, answered either way; other engines refuse it.
   command("view-1","play-graphics:0:2:Perfect GBA (mugwomp93)");test_time=30;tick();
   bool play=core=="rgds-play";
   assert(play_views==(play?1:0) && state().find("token=view-1")!=std::string::npos);
   assert(state().find(play?"state=play-graphics-applied":"state=play-graphics-failed")!=std::string::npos);
   if(play)assert(last_fit==0 && last_second==2 && last_frame=="Perfect GBA (mugwomp93)");
   command("view-bad","play-graphics:4:0:off");test_time=60;tick();
   assert(state().find("token=view-bad")!=std::string::npos && state().find("state=play-graphics-failed")!=std::string::npos);
   command("view-junk","play-graphics:1:1:../x");test_time=90;tick();
   assert(state().find("token=view-junk")!=std::string::npos && state().find("state=play-graphics-failed")!=std::string::npos);
   // The colours (palette, correction) have their own export and answer.
   command("color-1","play-color:3:1");test_time=120;tick();
   assert(play_colours==(play?1:0) && state().find("token=color-1")!=std::string::npos);
   assert(state().find(play?"state=play-color-applied":"state=play-color-failed")!=std::string::npos);
   if(play)assert(last_palette==3 && last_correction==1);
   command("color-bad","play-color:9:0");test_time=150;tick();
   assert(state().find("token=color-bad")!=std::string::npos && state().find("state=play-color-failed")!=std::string::npos);
   command("color-junk","play-color:1:0:x");test_time=180;tick();
   assert(state().find("token=color-junk")!=std::string::npos && state().find("state=play-color-failed")!=std::string::npos);
   return 0;
 }
 if(argc==4 && std::string(argv[3])=="cheats"){
   std::string listing=control+".cheats";
   auto listed=[&]{std::ifstream file(listing);return std::string(std::istreambuf_iterator<char>(file),{});};
   // The first tick lists what the engine has loaded; the menu opening (the block flag) lists it again.
   test_time=30;tick();assert(fs::exists(listing));
   std::string text=listed();
   assert(text.find("count=3\n")!=std::string::npos && text.find("groups=1\n")!=std::string::npos);
   assert(text.find("group_0=Items\ngroup_0_exclusive=1\n")!=std::string::npos);
   assert(text.find("cheat_0=Infinite lives\ncheat_0_description=\ncheat_0_group=0\ncheat_0_state=0\n")!=std::string::npos);
   assert(text.find("cheat_1=Max coins\ncheat_1_description=All the coins\ncheat_1_group=0\ncheat_1_state=1\n")!=std::string::npos);   // newlines in text are flattened
   assert(text.find("cheat_2=Notes\ncheat_2_description=\ncheat_2_group=-1\ncheat_2_state=-1\n")!=std::string::npos);
   fs::remove(listing);test_time=60;tick();assert(!fs::exists(listing));   // unchanged count: no rewrite each second
   std::ofstream(control+".blocked")<<"menu";test_time=90;tick();assert(fs::exists(listing));
   unlink((control+".blocked").c_str());test_time=120;tick();
   // A toggle applies at once, rewrites the list before answering, and the exclusive group follows the engine.
   command("cheat-on","cheat:0:1");test_time=150;tick();
   assert(cheat_sets==1 && state().find("token=cheat-on")!=std::string::npos && state().find("state=cheat-on")!=std::string::npos);
   text=listed();assert(text.find("cheat_0_state=1\n")!=std::string::npos && text.find("cheat_1_state=0\n")!=std::string::npos);
   command("cheat-off","cheat:0:0");test_time=180;tick();
   assert(cheat_sets==2 && state().find("state=cheat-off")!=std::string::npos && listed().find("cheat_0_state=0\n")!=std::string::npos);
   command("cheat-note","cheat:2:1");test_time=210;tick();
   assert(cheat_sets==3 && state().find("token=cheat-note")!=std::string::npos && state().find("state=cheat-failed")!=std::string::npos);
   for(const char* bad:{"cheat:0:2","cheat:0:1x","cheat:-1:1","cheat:0","cheat:x:1"}){command("cheat-bad",bad);test_time+=30;tick();assert(cheat_sets==3 && state().find("state=cheat-failed")!=std::string::npos);}
   return 0;
 }
 if(argc==4 && std::string(argv[3])=="canvas"){
   // DSCore's direct present (no SDL renderer): the engine hands each panel's
   // finished frame to rgds_present_canvas, which times it, serves the
   // launcher's capture from it and blends the shared menu frame / HUD into it.
   for(const char* lib:{"/usr/lib/libSystem.B.dylib","libc.so.6"})if(void* h=dlopen(lib,RTLD_NOW)){dlclose(h);setenv("RGDS_SDL_LIBRARY",lib,1);break;}
   setenv("RGDS_MENU_LIVE","1",1);setenv("RGDS_FPS","1",1);
   const std::string frame_path=(root/"menu.frame").string();setenv("RGDS_OVERLAY_FILE",frame_path.c_str(),1);
   initialize();frame_stats.enabled=true;frame_stats.reset();
   std::vector<uint32_t> top(640*480,0xFF102030u),bottom(640*480,0xFF000000u);
   // No menu, no HUD: the frames are left alone; the top panel's presents are counted, the bottom panel's are not.
   rgds_present_canvas(0,top.data(),640,480,640);rgds_present_canvas(0,top.data(),640,480,640);rgds_present_canvas(1,bottom.data(),640,480,640);
   assert(top[0]==0xFF102030u && bottom[0]==0xFF000000u && frame_stats.frames()==1 && stats_source==reinterpret_cast<void*>(1));
   // The menu helper publishes a frame while the game is held: opaque red at (10,10) on the top panel,
   // half-transparent (premultiplied) grey at (20,20) on the bottom one.
   rgds::OverlayFrame writer;assert(writer.open(frame_path,true));
   {auto* px=writer.begin();std::memset(px,0,rgds::overlay_panel_bytes*2);
    unsigned char* t=px+(10*640+10)*4;t[0]=255;t[1]=0;t[2]=0;t[3]=255;
    unsigned char* b=px+rgds::overlay_panel_bytes+(20*640+20)*4;b[0]=128;b[1]=128;b[2]=128;b[3]=128;writer.publish();}
   std::ofstream(control+".blocked")<<"menu";test_time+=30;assert(input_blocked());
   // A capture request arrives: served from the frame before the menu goes over it, one file per panel, then acknowledged.
   std::this_thread::sleep_for(std::chrono::milliseconds(120));
   std::ofstream(control+".capture")<<"menu-1\n";
   rgds_present_canvas(0,top.data(),640,480,640);
   assert(fs::exists(control+".capture-top.bmp") && !fs::exists(control+".capture-bottom.bmp") && fs::exists(control+".capture"));
   {std::ifstream bmp(control+".capture-top.bmp",std::ios::binary);std::string bytes((std::istreambuf_iterator<char>(bmp)),{});
    assert(bytes.size()==640*480*4);const auto* p=reinterpret_cast<const unsigned char*>(bytes.data())+(10*640+10)*4;
    assert(p[0]==0x10 && p[1]==0x20 && p[2]==0x30 && p[3]==255);}   // the game pixel, before the overlay
   // The live menu darkens the held game (105/255) and the panel's pixels go over it.
   assert(top[0]==0xFF060D13u && top[10*640+10]==0xFFFF0000u);
   rgds_present_canvas(1,bottom.data(),640,480,640);
   assert(bottom[0]==0xFF000000u && bottom[20*640+20]==0xFF808080u);
   assert(fs::exists(control+".capture-bottom.bmp") && !fs::exists(control+".capture"));
   assert(writer.header()->reserved[0]==2);   // the frame was acknowledged
   assert(frame_stats.frames()==1);   // presents while the menu holds the game are not cadence
   // Menu closed, FPS counter on: the HUD lands on the top panel only.
   unlink((control+".blocked").c_str());test_time+=30;assert(!input_blocked());
   overlay_renderer.fps(59.9);
   std::fill(top.begin(),top.end(),0xFF102030u);std::fill(bottom.begin(),bottom.end(),0xFF102030u);
   rgds_present_canvas(0,top.data(),640,480,640);rgds_present_canvas(1,bottom.data(),640,480,640);
   assert(top[30*640+30]!=0xFF102030u && top[300*640+300]==0xFF102030u && bottom[30*640+30]==0xFF102030u);
   // A frame of another size is sampled nearest; a short pitch is refused.
   std::vector<uint32_t> small(320*240,0xFF102030u);rgds_present_canvas(0,small.data(),320,240,320);assert(small[15*320+15]!=0xFF102030u);
   rgds_present_canvas(0,small.data(),320,240,100);
   // No GL pass carries these frames: a filter picked now is saved for the next launch (the renderer), not applied or failed.
   assert(direct_present && live_shader==0);
   command("shader-direct","shader:3");test_time+=30;tick();
   assert(state().find("shader-restart-required")!=std::string::npos && live_shader==0 && !shader_waiting);
   // One DSCore draws itself is applied at once, by the engine, with no GL pass.
   command("shader-direct-cpu","shader:21");test_time+=30;tick();
   assert(state().find("shader-applied")!=std::string::npos && live_shader==0 && !shader_waiting && screen_filter_id==21);
   command("shader-direct-off","shader:0");test_time+=30;tick();
   assert(state().find("shader-applied")!=std::string::npos && live_shader==0 && !shader_waiting && screen_filter_id==0);
   return 0;
 }
 if(argc==4 && core=="dsperate"){
   assert(atomic_state_replace);
   auto slot=root/"states/slot.dss",temp=fs::path(slot.string()+".tmp");
   auto valid=[&](const fs::path& path){
     std::ofstream out(path,std::ios::binary);
     auto word=[&](unsigned value){for(int i=0;i<4;i++)out.put(static_cast<char>((value>>(8*i))&255));};
     out.write("DSST",4);word(4);out.write("HEAD",4);word(48);out<<std::string(48,'h');
     out.write("VIEW",4);word(19);out<<std::string(19,'v');
   };
   valid(slot);valid(root/"auto.dss");
   command("atomic-save","save");test_time=30;tick();
   test_time=100;tick();assert(saving); // An existing valid state is not a new save.
   std::ofstream(temp)<<"partial";test_time=1000;tick();assert(saving);
   fs::rename(temp,slot);test_time=1100;tick();assert(saving); // Even a renamed truncated file is refused.
   valid(temp);fs::rename(temp,slot);test_time=1150;tick();assert(!saving && state().find("state=saved")!=std::string::npos);
   assert(rgds::complete_dsperate_state((root/"auto.dss").string()));
   command("quick-save","save");test_time=1200;tick();valid(temp);fs::rename(temp,slot);
   test_time=1250;tick();assert(!saving && state().find("state=saved")!=std::string::npos); // 50 ms, no 600 ms floor.
   command("in-place","save");test_time=1300;tick();valid(slot);test_time=1400;tick();test_time=2100;tick();assert(saving);
   test_time=8500;tick();assert(!saving && failed && state().find("state=save-timeout")!=std::string::npos);
   fs::remove(slot);command("first-save","save");test_time=8600;tick();std::ofstream(temp)<<"partial";
   test_time=8650;tick();assert(saving);valid(temp);fs::rename(temp,slot);test_time=8700;tick();assert(!saving);
   autostate=(root/"target-directory").string();fs::create_directory(autostate);
   command("copy-fails","save-quit");test_time=8800;tick();valid(temp);fs::rename(temp,slot);test_time=8850;tick();
   assert(!saving && !quitting && failed && state().find("state=save-failed")!=std::string::npos);
   assert(rgds::complete_dsperate_state(slot.string()));
   return 0;
 }
 if(argc==4 && std::string(argv[3])=="quick"){
   // A checkpoint button's save: the menu's save, then a note once it is whole. Load: the same, or say there is none.
   command("quick-1","quick-load");test_time=30;tick();
   assert(!loading && quick_token.empty() && state().find("state=load-failed")!=std::string::npos);
   command("quick-2","quick-save");test_time=60;tick();assert(saving && !quitting && quick_token=="quick-2");
   test_time=300;tick();std::ofstream(root/"states/slot.dss")<<"quick checkpoint";
   test_time=400;tick();test_time=1200;tick();
   assert(!saving && quick_token.empty() && state().find("token=quick-2")!=std::string::npos && state().find("state=saved")!=std::string::npos);
   command("quick-3","quick-load");test_time=1300;tick();assert(loading && quick_token=="quick-3");
   test_time=2100;tick();assert(quick_token.empty() && state().find("state=load-dispatched")!=std::string::npos);
   command("quick-4","quick-none");test_time=2200;tick();
   assert(quick_token.empty() && state().find("state=quick-unavailable")!=std::string::npos);
   for(auto& e:events)assert(e.type!=SDL_QUIT);
   return 0;
 }
 if(argc==4 && std::string(argv[3])=="play-slow"){
   // RG DS Play saves on the thread that ticks the bridge: a 50 MB PSP state holds every tick for seconds, then the
   // slot is renamed over whole. The first tick after that keeps it, however late, and the game quits.
   assert(play_state_replace && !atomic_state_replace);
   auto slot=root/"states/slot.dss",writing=fs::path(slot.string()+".writing");
   std::ofstream(slot)<<"older checkpoint";
   auto contents=[](const fs::path& path){std::ifstream file(path);return std::string(std::istreambuf_iterator<char>(file),{});};
   // Another write still under way beside a renamed slot: no shortcut, the stability wait decides.
   command("busy","save");test_time=30;tick();std::ofstream(root/"states/next")<<"busy checkpoint";
   fs::rename(root/"states/next",slot);std::ofstream(writing)<<"half";
   test_time=100;tick();assert(saving);test_time=700;tick();assert(!saving && state().find("state=saved")!=std::string::npos);
   fs::remove(writing);
   command("slow-quit","quit");test_time=800;tick();assert(saving && quitting);
   std::ofstream(writing)<<"new checkpoint";fs::rename(writing,slot);
   test_time=9000;tick();   // the first tick after an 8 s save
   assert(!saving && !failed && state().find("token=slow-quit")!=std::string::npos && state().find("state=saved")!=std::string::npos);
   assert(contents(root/"auto.dss")=="new checkpoint");
   bool queued=false;for(auto& e:events)if(e.type==SDL_QUIT)queued=true;
   assert(queued);
   return 0;
 }
 if(argc==4)assert(!atomic_state_replace);
 if(core=="dsperate"){
   route_ds_touch({{0,320,240},{1,639,479}},false);
   assert(events.size()==2 && events.front().type==SDL_FINGERDOWN);
   assert(events.front().tfinger.windowID==0 && events.front().tfinger.x==.5f && events.front().tfinger.y==.5f);
   assert(events.back().type==SDL_FINGERMOTION && events.back().tfinger.x<1);events.clear();
   route_ds_touch({},true);assert(events.size()==1 && events.front().type==SDL_FINGERUP);events.clear();
   route_ds_touch({{1,100,100}},false);assert(events.empty());
   route_ds_touch({{2,100,100},{0,200,200},{2,200,200}},false);
   assert(events.size()==2 && events.front().type==SDL_FINGERDOWN && events.back().type==SDL_FINGERUP);events.clear();
   route_ds_touch({{0,300,300},{2,300,300}},true);assert(events.empty());
 }
 SDL_Event out[2]{};assert(SDL_PeepEvents(out,2,SDL_GETEVENT,0,0xffffffff)==1);
 assert(out[0].jbutton.button==0 && fs::exists(control+".menu"));
 fs::remove(control+".menu");
 SDL_Event home{};home.type=SDL_KEYDOWN;home.key.keysym.sym=SDLK_HOME;
 assert(menu_event(home) && fs::exists(control+".game-menu") && !fs::exists(control+".menu"));
 assert(SDL_JoystickGetButton(nullptr,8)==0);
 command("save-1","save");test_time=30;test_clock_step=1;tick();test_clock_step=0;assert(state().find("state=saving")!=std::string::npos);assert(saving && !failed);
 SDL_Event event{};assert(SDL_PollEvent(&event)==1);
 assert(event.type==SDL_KEYDOWN && event.key.keysym.sym==SDLK_F5);
 test_time=80;assert(SDL_PollEvent(&event)==0); // Release must not drain in the press frame.
 {int count=0;auto keys=SDL_GetKeyboardState(&count);assert(keys[SDL_SCANCODE_F5]==1);}
 std::ofstream(root/"states/unrelated.dss")<<"unrelated state";
 test_time=200;tick();assert(SDL_PollEvent(&event)==1);
 assert(event.type==SDL_KEYUP);
 test_time=900;tick();assert(state().find("state=saving")!=std::string::npos);
 std::ofstream(root/"states/slot.dss")<<"complete checkpoint";
 test_time=1000;tick();test_time=1700;tick();assert(state().find("state=saved")!=std::string::npos);
 std::ifstream saved(root/"auto.dss");assert(std::string(std::istreambuf_iterator<char>(saved),{})=="complete checkpoint");
 {auto slot=root/"states/slot.dss";auto skip=slot;skip+=".skip"; // a tape still loading: nothing to keep, nor a wait for it
  auto time=test_time;command("skip-1","save");test_time=time+200;tick();std::ofstream(skip)<<"\n";test_time=time+300;tick();
  assert(state().find("state=save-failed")!=std::string::npos);assert(!fs::exists(skip));
  std::ifstream kept(root/"auto.dss");assert(std::string(std::istreambuf_iterator<char>(kept),{})=="complete checkpoint");}
 command("load-1","load");test_time=1800;test_clock_step=1;tick();test_clock_step=0;assert(state().find("state=load-requested")!=std::string::npos);assert(loading);
 test_time=2500;tick();assert(state().find("state=load-dispatched")!=std::string::npos);
 auto queued=events.size(),deferred=releases.size();
 command("speed-1","fast-forward");test_time=2530;tick();
 assert(state().find("state=fast-forward-on")!=std::string::npos);assert(fast_forward);
 assert(events.size()==queued+2 && releases.size()==deferred);
 assert(events[queued].key.keysym.sym==SDLK_TAB && events[queued].type==SDL_KEYDOWN);assert(events.back().type==SDL_KEYUP);
 command("speed-2","fast-forward");test_time=2560;tick();
 assert(state().find("state=fast-forward-off")!=std::string::npos);
 assert(!fast_forward);
 command("quit-1","quit");test_time=2600;tick();assert(state().find("state=saving")!=std::string::npos);
 test_time=2800;tick();assert(saving && !save_inject_at); // the save starts after the busy card
 test_time=10000;tick();assert(state().find("state=save-timeout")!=std::string::npos);assert(!quitting);
 autosave=false; // Shader/restart saves are mandatory even when home autosaves are disabled.
 command("retry","save-quit");test_time=10100;tick();assert(state().find("token=retry")!=std::string::npos);assert(saving);
 std::ofstream(root/"states/slot.dss")<<"checkpoint before exit";
 test_time=10300;tick();test_time=10900;tick();assert(state().find("state=saved")!=std::string::npos);
 std::ifstream latest(root/"auto.dss");assert(std::string(std::istreambuf_iterator<char>(latest),{})=="checkpoint before exit");
 bool saw_quit=false;for(int i=0;i<32 && SDL_PollEvent(&event);i++)if(event.type==SDL_QUIT)saw_quit=true;
 assert(saw_quit); // A real quit event follows the completed checkpoint for every core.
 assert(state().find("token=retry")!=std::string::npos && state().find("state=saved")!=std::string::npos); // Exit must retain the verified save receipt for the switcher.
 // A same-size rewrite with restored mtime still counts as a new save.
 struct stat old_slot{};assert(stat((root/"states/slot.dss").c_str(),&old_slot)==0);
 quitting=false;quit_at=0;command("same-size","save");test_time=11000;tick();
 std::ofstream(root/"states/slot.dss")<<"CHECKPOINT BEFORE EXIT";
#ifdef __APPLE__
 timespec times[]={old_slot.st_atimespec,old_slot.st_mtimespec};
#else
 timespec times[]={old_slot.st_atim,old_slot.st_mtim};
#endif
 assert(utimensat(AT_FDCWD,(root/"states/slot.dss").c_str(),times,0)==0);
 test_time=11100;tick();test_time=11800;tick();assert(state().find("state=saved")!=std::string::npos);
 std::ifstream rewritten(root/"auto.dss");assert(std::string(std::istreambuf_iterator<char>(rewritten),{})=="CHECKPOINT BEFORE EXIT");
 // A failed copy cannot destroy the completed checkpoint.
 assert(copy_state((root/"missing.dss").string(),(root/"auto.dss").string()));
 std::ifstream preserved(root/"auto.dss");assert(std::string(std::istreambuf_iterator<char>(preserved),{})=="CHECKPOINT BEFORE EXIT");
 SmallFile cache;cache.path=(root/"small-status").string();std::ofstream(cache.path)<<"old";assert(cache.refresh() && cache.value=="old");
 rgds::bridge_metrics()={};for(int i=0;i<100;i++)assert(!cache.refresh());assert(rgds::bridge_metrics().file_reads==0);
 std::ofstream(cache.path+".pending")<<"new";rename((cache.path+".pending").c_str(),cache.path.c_str());assert(cache.refresh() && cache.value=="new"); // Same-size atomic replacement must not be missed.
 unlink(cache.path.c_str());assert(cache.refresh() && cache.value.empty());assert(!cache.refresh());std::ofstream(cache.path)<<"new";assert(cache.refresh());
 test_time=12000;int key_count=0;assert(SDL_GetKeyboardState(&key_count)==native_keys);
 native_keys[SDL_SCANCODE_HOME]=1;auto filtered=SDL_GetKeyboardState(&key_count);assert(filtered!=native_keys && filtered[SDL_SCANCODE_HOME]==0 && native_keys[SDL_SCANCODE_HOME]==1);native_keys[SDL_SCANCODE_HOME]=0;
 std::ofstream(control+".blocked")<<"menu";test_time+=30;filtered=SDL_GetKeyboardState(&key_count);assert(filtered!=native_keys);
 unlink((control+".blocked").c_str());std::ofstream(control+".resume")<<"monotonic=100\nrealtime=1000000100\n";test_time+=30;SDL_GetKeyboardState(&key_count);assert(resume_monotonic==100 && resume_realtime==1000000100);
 frame_stats.enabled=true;frame_stats.reset();frame_stats.present(1,false);frame_stats.present(16668,false);
 const auto before_resume=frame_stats.frames();assert(stats_resumed);
 measure_present(reinterpret_cast<void*>(1));assert(!stats_resumed && frame_stats.frames()==before_resume);
 frame_stats.enabled=false;
 rgds::bridge_metrics()={};for(int i=0;i<100;i++)SDL_GetKeyboardState(&key_count);assert(rgds::bridge_metrics().file_reads==0 && rgds::bridge_metrics().keyboard_copies==0);
 for(int value=0;value<2;value++){
   command(value?"thread-on":"thread-off",value?"threaded:1":"threaded:0");test_time+=30;tick();
   assert(state().find("state=threaded-failed")!=std::string::npos); // no engine has live 3D threading
 }
 assert(thread_switches==0);
 // Physical-button speed requests use a separate channel and never replace
 // the current checkpoint/menu command. Hold release works while blocked.
 saving=loading=false;events.clear();releases.clear();fast_forward=false;
 auto speed=[&](const char* id,const char* action){std::ofstream(control+".speed-request")<<"token="<<id<<"\naction="<<action<<'\n';test_time+=30;tick();};
 speed("hold-on","fast-forward-on");assert(fast_forward && events.size()==2);
 std::ofstream(control+".blocked")<<"menu";
 speed("hold-off","fast-forward-off");assert(!fast_forward && events.size()==4);
 speed("blocked-press","fast-forward-on");assert(!fast_forward && events.size()==4);
 unlink((control+".blocked").c_str());
 speed("toggle","fast-forward-toggle");assert(fast_forward && events.size()==6);
 // An existing toggle is cleared by DSCore on association. The bridge must
 // drop the badge without injecting another Tab, and reject both paths.
 locked=1;test_time+=30;tick();assert(!fast_forward && events.size()==6);
 speed("online-hold","fast-forward-on");assert(!fast_forward && events.size()==6);
 command("online-toggle","fast-forward");test_time+=30;tick();
 assert(state().find("state=fast-forward-unavailable")!=std::string::npos);
 assert(!fast_forward && events.size()==6);
 locked=0;speed("offline","fast-forward-on");assert(fast_forward && events.size()==8);
 return 0;
}
'''
        )
        flags = subprocess.check_output(["sdl2-config", "--cflags"], text=True).split()
        result = subprocess.run(
            ["clang++", "-std=c++17", "-O0", *flags, "-I" + str(ROOT / "src"),
             str(source), "-o",
             str(cls.binary)],
            capture_output=True,
            text=True
        )
        if result.returncode: raise AssertionError(result.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_verified_atomic_writer_skips_delay_without_accepting_old_or_partial_states(self):
        for core in ("dsperate",):
            with self.subTest(core=core), tempfile.TemporaryDirectory() as folder:
                result = subprocess.run(
                    [str(self.binary), folder, core, "atomic"], capture_output=True, text=True, timeout=5
                )
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_rgds_play_keeps_a_renamed_state_after_a_save_that_held_the_bridge(self):
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run(
                [str(self.binary), folder, "rgds-play", "play-slow"], capture_output=True, text=True, timeout=5
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_checkpoint_buttons_save_and_load_during_play(self):
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run(
                [str(self.binary), folder, "rgds-play", "quick"], capture_output=True, text=True, timeout=5
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_direct_present_hook_times_captures_and_overlays_the_engine_canvas(self):
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run(
                [str(self.binary), folder, "dsperate", "canvas"], capture_output=True, text=True, timeout=20
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_each_engine_has_the_same_bounded_checkpoint_and_menu_protocol(self):
        for core in ("dsperate", "rgds-play"):
            with self.subTest(core=core), tempfile.TemporaryDirectory() as folder:
                result = subprocess.run([str(self.binary), folder, core], capture_output=True, text=True, timeout=5)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_rgds_play_view_changes_go_through_its_export(self):
        for core in ("rgds-play", "dsperate"):
            with self.subTest(core=core), tempfile.TemporaryDirectory() as folder:
                result = subprocess.run(
                    [str(self.binary), folder, core, "play-graphics"], capture_output=True, text=True, timeout=5
                )
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_cheats_are_listed_for_the_menu_and_toggled_through_the_engine(self):
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run(
                [str(self.binary), folder, 'dsperate', 'cheats'], capture_output=True, text=True, timeout=5
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_graphics_wait_for_event_boundary_and_preserve_renderer_on_failure(self):
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run(
                [str(self.binary), folder, 'dsperate', 'graphics'], capture_output=True, text=True, timeout=5
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__": unittest.main()
