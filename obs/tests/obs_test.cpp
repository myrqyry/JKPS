#include <obs.h>
#include <obs-nix-platform.h>
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace std::chrono_literals;
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
std::array<uint8_t,4> pixel(obs_source_t* source,int x,int y){
  obs_enter_graphics();
  auto w=obs_source_get_width(source),h=obs_source_get_height(source);
  auto* rt=gs_texrender_create(GS_BGRA,GS_ZS_NONE);
  auto* stage=gs_stagesurface_create(w,h,GS_BGRA);
  check(rt && stage && gs_texrender_begin(rt,w,h),"render target");
  vec4 clear;vec4_zero(&clear);
  gs_clear(GS_CLEAR_COLOR,&clear,0,0);
  gs_ortho(0,float(w),0,float(h),-100,100);
  obs_source_video_render(source);
  gs_texrender_end(rt);
  gs_stage_texture(stage,gs_texrender_get_texture(rt));
  uint8_t* data=nullptr;uint32_t stride=0;
  check(gs_stagesurface_map(stage,&data,&stride),"GPU readback");
  auto* p=data+stride*y+x*4;
  std::array<uint8_t,4> result{p[0],p[1],p[2],p[3]};
  gs_stagesurface_unmap(stage);
  gs_stagesurface_destroy(stage);gs_texrender_destroy(rt);obs_leave_graphics();
  return result;
}
int main(int argc,char** argv){
  try{
    check(argc==3,"module and data paths");
    XInitThreads();obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
    check(obs_startup("en-US",nullptr,nullptr),"obs startup");
    obs_video_info v{};
    v.graphics_module="libobs-opengl";v.fps_num=60;v.fps_den=1;
    v.base_width=640;v.base_height=480;v.output_width=640;v.output_height=480;
    v.output_format=VIDEO_FORMAT_BGRA;v.colorspace=VIDEO_CS_SRGB;v.range=VIDEO_RANGE_FULL;v.scale_type=OBS_SCALE_BILINEAR;
    check(obs_reset_video(&v)==OBS_VIDEO_SUCCESS,"OBS OpenGL initialization");
    obs_module_t* module=nullptr;
    check(obs_open_module(&module,argv[1],argv[2])==MODULE_SUCCESS && obs_init_module(module),"module registration");
    auto* d=obs_data_create();obs_data_set_string(d,"keys","z:Z");obs_data_set_bool(d,"stats",false);
    obs_data_set_int(d,"trail_height",100);obs_data_set_int(d,"idle",0xff302010);obs_data_set_int(d,"active",0xff00ff00);
    auto* source=obs_source_create("jkps.key-overlay","Overlay smoke test",d,nullptr);obs_data_release(d);
    check(source!=nullptr,"source creation");
    obs_source_inc_showing(source);std::this_thread::sleep_for(200ms);
    check(obs_source_get_width(source)==100 && obs_source_get_height(source)==190,"native dimensions");
    auto outside=pixel(source,1,1),idle=pixel(source,20,125);
    check(outside[3]==0,"transparent background");
    check(idle[3]>245 && idle[1]<80,"idle key rendered");
    auto* display=XOpenDisplay(nullptr);check(display!=nullptr,"input test display");
    auto z=XKeysymToKeycode(display,XStringToKeysym("z"));
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(100ms);
    auto active=pixel(source,20,125);
    check(active[1]>220 && active[3]>245,"keypress updates real OBS texture");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);std::this_thread::sleep_for(100ms);
    auto released=pixel(source,20,125);
    check(released==idle,"release returns to idle");
    bool trail=false;for(int y=70;y<105;y+=5){auto p=pixel(source,30,y);if(p[1]>80 && p[3]>0)trail=true;}
    check(trail,"released input leaves animated trail");
    XCloseDisplay(display);
    obs_source_dec_showing(source);obs_source_release(source);obs_shutdown();
    std::cout<<"OBS load, transparent render, X11 press/release and trail readback PASS\n";
    return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
