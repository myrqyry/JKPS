#include <cstdlib>
#include <obs.h>
#include "http_fixture.hpp"
#include "../game_presets.hpp"
#include "../character.hpp"
#include "../layout.hpp"
#include <set>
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
#include <vector>
#include <cstring>
#include <fstream>
using namespace std::chrono_literals;
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct Frame {
  uint32_t w,h;
  std::vector<uint8_t> pixels;
  std::array<uint8_t,4> pixel(int x,int y)const {
    check(x>=0 && y>=0 && static_cast<uint32_t>(x)<w && static_cast<uint32_t>(y)<h,"pixel coordinates");
    auto* p=pixels.data()+(static_cast<size_t>(y)*w+x)*4;
    return {p[0],p[1],p[2],p[3]};
  }
};
Frame frame(obs_source_t* source){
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
  Frame result{w,h,std::vector<uint8_t>(static_cast<size_t>(w)*h*4)};
  for(uint32_t y=0;y<h;++y)std::memcpy(result.pixels.data()+static_cast<size_t>(w)*4*y,data+static_cast<size_t>(stride)*y,static_cast<size_t>(w)*4);
  gs_stagesurface_unmap(stage);
  gs_stagesurface_destroy(stage);gs_texrender_destroy(rt);obs_leave_graphics();
  return result;
}
std::array<uint8_t,4> pixel(obs_source_t* source,int x,int y){return frame(source).pixel(x,y);}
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
    // Exercise native Properties callbacks rather than only programmatically setting fields.
    auto* properties=obs_source_properties(source);
    auto* settings=obs_data_create();
    obs_data_set_string(settings,"preset","wasd");
    check(obs_property_modified(obs_properties_get(properties,"preset"),settings),"WASD preset callback");
    check(std::string(obs_data_get_string(settings,"positions"))=="1:0,0:1,1:1,2:1,0:2:3,3:1,4:0,5:0","WASD explicit placement");
    obs_data_set_string(settings,"appearance","rose");
    check(obs_property_modified(obs_properties_get(properties,"appearance"),settings),"appearance preset callback");
    check(std::string(obs_data_get_string(settings,"style"))=="soft" && obs_data_get_int(settings,"release_ms")==120,"appearance changes real settings");
    obs_data_release(settings);obs_properties_destroy(properties);

    // Modify an existing source: custom geometry, distinct accents, downward trails and graph.
    settings=obs_data_create();
    obs_data_set_string(settings,"keys","z:Z,x:X");
    obs_data_set_string(settings,"positions","1:0,0:1:2");
    obs_data_set_string(settings,"key_colors","#ff0000,#00ffff");
    obs_data_set_string(settings,"trail_direction","down");
    obs_data_set_int(settings,"release_ms",350);
    obs_data_set_bool(settings,"graph",true);obs_data_set_int(settings,"graph_color",0xffff00ff);
    obs_data_set_int(settings,"graph_seconds",2);
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(150ms);
    check(obs_source_get_width(source)==240 && obs_source_get_height(source)==474,"custom geometry plus graph");
    auto custom=frame(source);
    check(custom.pixel(20,20)[3]==0,"unoccupied grid cell transparent");
    check(custom.pixel(165,210)[3]>245,"second key spans two cells");
    auto x=XKeysymToKeycode(display,XStringToKeysym("x"));
    XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,x,True,0);
    XSync(display,False);std::this_thread::sleep_for(150ms);
    custom=frame(source);
    auto red=custom.pixel(112,24),cyan=custom.pixel(165,210);
    check(red[2]>230 && red[0]<20 && red[1]<20,"per-key red");
    check(cyan[0]>230 && cyan[1]>230 && cyan[2]<20,"per-key cyan");
    XTestFakeKeyEvent(display,z,False,0);XTestFakeKeyEvent(display,x,False,0);
    XSync(display,False);std::this_thread::sleep_for(100ms);
    auto fading=frame(source);
    auto fading_red=fading.pixel(112,24);
    check(fading_red[2]>80 && fading_red[2]<250,"release fade blends pressed and idle");
    bool down_trail=false,graph_line=false;
    for(int yy=86;yy<182;++yy){auto p=fading.pixel(130,yy);if(p[2]>130 && p[3]>80)down_trail=true;}
    for(int yy=392;yy<456;++yy)for(int xx=8;xx<232;++xx){
      auto p=fading.pixel(xx,yy);if(p[0]>150 && p[2]>150 && p[1]<40 && p[3]>150)graph_line=true;
    }
    check(down_trail,"downward trail rendered below key");
    check(graph_line,"KPS graph responds to actual input above the baseline");
    std::this_thread::sleep_for(350ms);
    check(pixel(source,112,24)[2]<80,"release fade settles to idle");
    // Hide key section but retain captured graph history.
    settings=obs_data_create();obs_data_set_bool(settings,"show_keys",false);
    obs_source_update(source,settings);obs_data_release(settings);std::this_thread::sleep_for(100ms);
    check(obs_source_get_width(source)==240 && obs_source_get_height(source)==102,"standalone KPS graph");
    auto chart=frame(source);bool retained=false;
    for(int yy=20;yy<84;++yy)for(int xx=8;xx<232;++xx){
      auto p=chart.pixel(xx,yy);if(p[0]>150 && p[2]>150 && p[1]<40 && p[3]>150)retained=true;
    }
    check(retained,"style/layout update keeps rate history");
    // Reset button clears graph, including recorded peaks; no fabricated input.
    properties=obs_source_properties(source);
    obs_property_button_clicked(obs_properties_get(properties,"reset"),source);
    obs_properties_destroy(properties);std::this_thread::sleep_for(100ms);
    chart=frame(source);
    bool stale=false;
    for(int yy=20;yy<84;++yy)for(int xx=8;xx<232;++xx){
      auto p=chart.pixel(xx,yy);if(p[0]>150 && p[2]>150 && p[1]<40 && p[3]>150)stale=true;
    }
    check(!stale,"reset clears the graph");
    // An unavailable controller must not stop keyboard input in the same overlay.
    settings=obs_data_create();
    obs_data_set_string(settings,"keys","z:Z,Pad0:B0");
    obs_data_set_string(settings,"positions","");
    obs_data_set_string(settings,"key_colors","#ff0000,#00ffff");
    obs_data_set_bool(settings,"show_keys",true);obs_data_set_bool(settings,"graph",false);
    obs_data_set_int(settings,"pad_index",15);
    obs_data_set_int(settings,"release_ms",0);
    obs_source_update(source,settings);obs_data_release(settings);std::this_thread::sleep_for(150ms);
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(100ms);
    auto mixed_key=pixel(source,20,24);
    check(mixed_key[2]>230 && mixed_key[1]<20,"mixed input overlay keyboard path survives unavailable controller");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
    // Rhythm-only view uses independent history and separate lane accents.
    settings=obs_data_create();
    obs_data_set_string(settings,"keys","z:Z,x:X");
    obs_data_set_bool(settings,"show_keys",false);obs_data_set_bool(settings,"graph",false);
    obs_data_set_bool(settings,"stats",false);obs_data_set_bool(settings,"rhythm",true);
    obs_data_set_int(settings,"rhythm_seconds",2);obs_data_set_int(settings,"rhythm_row",14);
    obs_data_set_int(settings,"reference_bpm",120);obs_data_set_int(settings,"subdivision",2);
    obs_source_update(source,settings);obs_data_release(settings);std::this_thread::sleep_for(120ms);
    check(obs_source_get_width(source)==340 && obs_source_get_height(source)==88,"rhythm-only dimensions");
    XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
    std::this_thread::sleep_for(150ms);
    XTestFakeKeyEvent(display,x,True,0);XTestFakeKeyEvent(display,x,False,0);XSync(display,False);
    std::this_thread::sleep_for(120ms);
    auto rhythm=frame(source);
    int red_x=-1,cyan_x=-1;
    for(int xx=50;xx<332;++xx){
      auto a=rhythm.pixel(xx,44),b=rhythm.pixel(xx,58);
      if(a[2]>200 && a[0]<40 && a[1]<40)red_x=xx;
      if(b[0]>200 && b[1]>200 && b[2]<40)cyan_x=xx;
    }
    check(red_x>=0 && cyan_x>red_x+8,"actual rhythm marks maintain order, spacing and lane colors");
    properties=obs_source_properties(source);
    obs_property_button_clicked(obs_properties_get(properties,"reset"),source);
    obs_properties_destroy(properties);std::this_thread::sleep_for(100ms);
    rhythm=frame(source);
    for(int xx=50;xx<332;++xx){
      auto a=rhythm.pixel(xx,44),b=rhythm.pixel(xx,58);
      check(!(a[2]>200 && a[0]<40 && a[1]<40) && !(b[0]>200 && b[1]>200 && b[2]<40),"reset removes timeline marks");
    }
    // Motion changes key geometry and still renders feedback for a subframe tap.
    settings=obs_data_create();
    obs_data_set_string(settings,"keys","z:Z");obs_data_set_string(settings,"positions","");
    obs_data_set_bool(settings,"show_keys",true);obs_data_set_bool(settings,"rhythm",false);
    obs_data_set_bool(settings,"counts",false);
    obs_data_set_int(settings,"trail_height",0);
    obs_data_set_string(settings,"animation","compress");obs_data_set_int(settings,"animation_ms",200);
    obs_source_update(source,settings);obs_data_release(settings);std::this_thread::sleep_for(120ms);
    auto neutral=frame(source);
    check(neutral.w==100 && neutral.h==90 && neutral.pixel(10,40)[3]>245,"neutral key occupies its full cell");
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(180ms);
    auto compressed=frame(source);
    check(compressed.pixel(10,40)[3]==0 && compressed.pixel(24,40)[2]>230,"compression visibly shrinks pressed key");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);std::this_thread::sleep_for(300ms);
    check(frame(source).pixels==neutral.pixels,"motion restores exact idle image");
    for(const char* animation:{"ripple","glow"}){
      settings=obs_data_create();obs_data_set_string(settings,"animation",animation);obs_data_set_int(settings,"animation_ms",500);
      obs_source_update(source,settings);obs_data_release(settings);
      properties=obs_source_properties(source);obs_property_button_clicked(obs_properties_get(properties,"reset"),source);
      obs_properties_destroy(properties);std::this_thread::sleep_for(100ms);
      neutral=frame(source);
      XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
      std::this_thread::sleep_for(100ms);
      auto pulse=frame(source);
      bool visible_pulse=false;
      for(int yy=12;yy<78;++yy)for(int xx=12;xx<88;++xx){
        auto a=pulse.pixel(xx,yy),b=neutral.pixel(xx,yy);
        if(a[2]>b[2]+30 && a[2]>a[1]+30)visible_pulse=true;
      }
      check(visible_pulse,"subframe tap renders animated accent");
      std::this_thread::sleep_for(500ms);
      check(frame(source).pixels==neutral.pixels,"pulse expires and restores exact idle image");
    }
    // Real SVG state switching and transparent custom silhouettes.
    auto set_art=[&](bool tint,bool replace,const std::string& idle_path,const std::string& pressed_path){
      auto* d=obs_data_create();auto* array=obs_data_array_create();auto* entry=obs_data_create();
      obs_data_set_string(entry,"input","Z");obs_data_set_string(entry,"idle",idle_path.c_str());
      obs_data_set_string(entry,"pressed",pressed_path.c_str());obs_data_set_bool(entry,"tint",tint);
      obs_data_set_bool(entry,"replace",replace);
      obs_data_array_push_back(array,entry);obs_data_release(entry);
      obs_data_set_array(d,"svg_art",array);obs_data_array_release(array);
      obs_data_set_string(d,"animation","none");obs_data_set_int(d,"ink",0xff00ffff);
      obs_source_update(source,d);obs_data_release(d);
      std::this_thread::sleep_for(180ms);
    };
    const std::string assets=JKPS_TEST_ASSETS;
    set_art(false,true,assets+"/idle.svg",assets+"/pressed.svg");
    auto art_idle=frame(source);
    auto ai=art_idle.pixel(50,45);
    check(ai[2]>200 && ai[1]<60 && art_idle.pixel(11,20)[3]==0,"SVG replaces keycap with transparent native artwork");
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(120ms);
    auto ap=frame(source).pixel(50,45);
    check(ap[1]>200 && ap[2]<60,"actual key event switches pressed SVG");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);std::this_thread::sleep_for(120ms);
    check(frame(source).pixels==art_idle.pixels,"release restores idle SVG");
    set_art(true,true,assets+"/idle.svg",assets+"/not-present.svg");
    ai=frame(source).pixel(50,45);
    check(ai[2]>240 && ai[1]>240 && ai[0]<10,"idle SVG receives text tint");
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(120ms);
    ap=frame(source).pixel(50,45);
    check(ap[2]>240 && ap[1]<10 && ap[0]<10,"missing pressed art reuses idle with accent tint");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);std::this_thread::sleep_for(120ms);
    set_art(false,false,assets+"/idle.svg","");
    check(frame(source).pixel(12,40)[3]>245,"icon mode retains normal keycap");
    set_art(false,true,assets+"/not-present.svg","");
    check(frame(source).pixel(12,40)[3]>245,"missing SVG falls back to normal keycap");
    // Full loopback HTTP to the native source, with a documented tosu fixture.
    jkps_test::HttpFixture server(jkps_test::example,jkps_test::artwork_png());
    settings=obs_data_create();obs_data_set_bool(settings,"show_keys",false);
    obs_data_set_bool(settings,"tosu",true);obs_data_set_int(settings,"tosu_port",server.port);
    obs_data_set_bool(settings,"tablet",true);obs_data_set_string(settings,"tablet_path","/dev/input/nonexistent-jkps");
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(800ms);
    check(obs_source_get_width(source)==340 && obs_source_get_height(source)==274,"standalone telemetry and tablet panels");
    auto telemetry_frame=frame(source);
    // Error -75 and +75 appear at opposite sides of center in the actual texture.
    auto early=telemetry_frame.pixel(92,65),late=telemetry_frame.pixel(248,65);
    check(early[0]>early[2] && early[3]>40 && late[2]>late[0] && late[3]>100,"actual game-reported signed errors in OBS texture");
    settings=obs_data_create();
    obs_data_set_bool(settings,"tosu",false);obs_data_set_bool(settings,"tablet",false);
    obs_data_set_bool(settings,"map_view",true);
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(600ms);
    auto map_only=frame(source);
    check(map_only.w==340 && map_only.h==126,"tosu map panel works without telemetry or input panels");
    check(map_only.pixel(91,33)[3]>180,"tosu native map playback cursor");
    settings=obs_data_create();obs_data_set_bool(settings,"tosu",true);
    obs_data_set_bool(settings,"tablet",true);obs_data_set_bool(settings,"map_view",false);
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(300ms);
    // Image-only presentation uses the local provider and retains no stale image.
    settings=obs_data_create();
    obs_data_set_bool(settings,"tosu",false);obs_data_set_bool(settings,"tablet",false);
    obs_data_set_string(settings,"beatmap_artwork_mode","image");
    obs_source_update(source,settings);obs_data_release(settings);
    bool image_ready=false;
    for(int i=0;i<35;++i){
      std::this_thread::sleep_for(50ms);
      auto im=frame(source);auto p=im.pixel(170,50);
      if(im.w==340&&im.h==120&&p[2]>200&&p[1]<60&&p[3]>240){image_ready=true;break;}
    }
    check(image_ready && server.art_requests==1,"native artwork renders through local HTTP, one fetch");
    settings=obs_data_create();obs_data_set_string(settings,"beatmap_artwork_mode","card");
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(250ms);
    auto card=frame(source);
    check(card.pixel(56,50)[2]>200 && card.pixel(56,50)[1]<60,"now-playing card thumbnail");
    check(server.art_requests==1,"presentation change retains same cached artwork");
    // Dynamic accent remains opt-in and never supersedes a custom per-key color.
    settings=obs_data_create();
    obs_data_set_string(settings,"beatmap_artwork_mode","off");
    obs_data_set_bool(settings,"beatmap_artwork_palette",true);
    obs_data_set_bool(settings,"beatmap_artwork_backdrop",true);
    obs_data_set_int(settings,"beatmap_artwork_strength",100);
    obs_data_set_bool(settings,"show_keys",true);obs_data_set_bool(settings,"tosu",true);
    obs_data_set_string(settings,"keys","z:Z,x:X");obs_data_set_string(settings,"positions","");
    obs_data_set_string(settings,"key_colors",",#00ffff");
    obs_data_set_int(settings,"columns",2);obs_data_set_int(settings,"key_width",84);
    obs_data_set_int(settings,"key_height",74);obs_data_set_int(settings,"trail_height",0);
    obs_data_set_int(settings,"active",0xff00ff00);
    obs_data_set_string(settings,"style","solid");obs_data_set_string(settings,"animation","none");
    auto* empty_art=obs_data_array_create();
    obs_data_set_array(settings,"svg_art",empty_art);obs_data_array_release(empty_art);
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(150ms);
    XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,x,True,0);
    XSync(display,False);std::this_thread::sleep_for(120ms);
    auto themed=frame(source);
    auto inferred=themed.pixel(20,24),explicit_accent=themed.pixel(112,24);
    check(inferred[2]>200 && inferred[1]<60 && inferred[0]>70,"artwork changes inherited pressed-key accent");
    check(explicit_accent[0]>230 && explicit_accent[1]>230 && explicit_accent[2]<20,"custom key color overrides artwork palette");
    auto backdrop=themed.pixel(2,140);
    check(backdrop[3]>30 && backdrop[2]>backdrop[1],"native telemetry background uses blurred artwork");
    XTestFakeKeyEvent(display,z,False,0);XTestFakeKeyEvent(display,x,False,0);XSync(display,False);
    check(server.art_requests==1,"artwork color and backdrop reuse the same image");
    // Full theme has distinct roles and contrast-aware labels without rewriting settings.
    settings=obs_data_create();
    obs_data_set_bool(settings,"beatmap_artwork_full_theme",true);
    obs_data_set_bool(settings,"beatmap_artwork_palette",false);
    obs_data_set_bool(settings,"beatmap_artwork_backdrop",false);
    obs_data_set_int(settings,"ink",0xffffffff);
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(150ms);
    XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,x,True,0);
    XSync(display,False);std::this_thread::sleep_for(120ms);
    auto full_theme=frame(source);
    auto explicit_theme=full_theme.pixel(112,24);
    check(explicit_theme[0]>230 && explicit_theme[1]>230 && explicit_theme[2]<20,"full theme preserves explicit cyan key");
    bool dark_label=false;
    for(int yy=24;yy<72;++yy)for(int xx=125;xx<168;++xx){
      auto p=full_theme.pixel(xx,yy);if(p[3]>240 && p[0]<35 && p[1]<35 && p[2]<35)dark_label=true;
    }
    check(dark_label,"bright key switches to dark contrast label");
    auto surface=full_theme.pixel(8,140);
    check(surface[3]>245 && surface[0]<90 && surface[1]<90 && surface[2]<90,"full theme paints opaque dark panel surface");
    auto* persisted=obs_source_get_settings(source);
    check(obs_data_get_int(persisted,"active")==0xff00ff00 && obs_data_get_int(persisted,"ink")==0xffffffff,"runtime palette does not rewrite saved colors");
    obs_data_release(persisted);
    XTestFakeKeyEvent(display,z,False,0);XTestFakeKeyEvent(display,x,False,0);XSync(display,False);
    check(server.art_requests==1,"full theme reuses existing image");
    settings=obs_data_create();obs_data_set_int(settings,"beatmap_artwork_strength",0);
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(150ms);
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(100ms);
    auto original=frame(source).pixel(20,24);
    check(original[1]>230 && original[2]<20 && original[0]<20,"zero theme strength restores original active color");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
    settings=obs_data_create();obs_data_set_bool(settings,"beatmap_artwork_full_theme",false);
    obs_data_set_bool(settings,"beatmap_artwork_palette",true);
    obs_data_set_int(settings,"beatmap_artwork_strength",100);
    obs_source_update(source,settings);obs_data_release(settings);

    settings=obs_data_create();obs_data_set_bool(settings,"show_keys",false);
    obs_data_set_bool(settings,"beatmap_artwork_palette",false);obs_data_set_bool(settings,"beatmap_artwork_backdrop",false);
    obs_data_set_string(settings,"beatmap_artwork_mode","image");
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(150ms);
    check(frame(source).pixel(20,150)[2]>200,"artwork visible before disconnect");
    server.stop();
    std::this_thread::sleep_for(700ms);
    check(frame(source).pixel(20,150)[3]==0,"disconnected source drops cached artwork");

    settings=obs_data_create();obs_data_set_string(settings,"beatmap_artwork_mode","off");
    obs_data_set_bool(settings,"tosu",true);obs_data_set_bool(settings,"tablet",true);
    obs_source_update(source,settings);obs_data_release(settings);
    std::this_thread::sleep_for(250ms);
    auto disconnected=frame(source);
    check(disconnected.pixel(92,65)[3]==0 && disconnected.pixel(248,65)[3]==0,"disconnected telemetry clears hit-error marks");
    if(auto* port=std::getenv("JKPS_SC_TEST_PORT")){
      settings=obs_data_create();
      obs_data_set_string(settings,"telemetry_provider","sc");obs_data_set_int(settings,"sc_port",std::stoi(port));
      obs_data_set_bool(settings,"map_view",true);
      obs_source_update(source,settings);obs_data_release(settings);
      bool rendered=false;
      for(int i=0;i<30;++i){
        std::this_thread::sleep_for(50ms);
        auto f=frame(source);auto a=f.pixel(92,65),b=f.pixel(248,65);
        if(a[0]>a[2] && a[3]>40 && b[2]>b[0] && b[3]>100){
          check(f.h==400,"map panel adds source height");
          // A 25% playback cursor at x=91 and visible beat marks in the timing strip.
          check(f.pixel(91,153)[3]>180,"native map playback cursor");
          bool marks=false;for(int x=20;x<320;++x)if(f.pixel(x,202)[3]>110){marks=true;break;}
          check(marks,"native beatmap timing marks");
          rendered=true;break;
        }
      }
      check(rendered,"StreamCompanion WebSocket hit errors render in native OBS texture");
      std::this_thread::sleep_for(2200ms);
      auto f=frame(source);
      check(f.pixel(92,65)[3]==0 && f.pixel(248,65)[3]==0 && f.pixel(91,153)[3]<100,"StreamCompanion disconnect clears native texture and map cursor");
    }
    // Dedicated mode presets load editable settings via real OBS property callbacks.
    auto mode_source=obs_source_create("jkps.key-overlay","Mode preset smoke test",nullptr,nullptr);
    check(mode_source!=nullptr,"mode source creation");
    obs_source_inc_showing(mode_source);
    auto load_mode=[&](const char* name){
      auto* p=obs_source_properties(mode_source);auto* d=obs_source_get_settings(mode_source);
      obs_data_set_string(d,"preset",name);
      check(obs_property_modified(obs_properties_get(p,"preset"),d),"mode layout callback");
      check(std::string(obs_data_get_string(d,"preset"))=="custom","preset remains editable");
      obs_source_update(mode_source,d);obs_data_release(d);obs_properties_destroy(p);
      std::this_thread::sleep_for(200ms);
    };
    load_mode("taiko");
    auto* mode_settings=obs_source_get_settings(mode_source);
    check(std::string(obs_data_get_string(mode_settings,"keys"))=="z:KAT L,x:DON L,c:DON R,v:KAT R" &&
      !obs_data_get_bool(mode_settings,"rhythm_holds"),"Taiko official bindings and tap timeline");
    obs_data_release(mode_settings);
    XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,x,True,0);XSync(display,False);
    std::this_thread::sleep_for(200ms);
    auto drum=frame(mode_source);
    auto rim=drum.pixel(24,127),center=drum.pixel(110,127);
    check(rim[0]>rim[2]+70 && center[2]>center[0]+70,"Taiko native rim blue and center red");
    check(drum.pixel(9,89)[3]==0,"Taiko circular drum pads");
    XTestFakeKeyEvent(display,z,False,0);XTestFakeKeyEvent(display,x,False,0);XSync(display,False);
    load_mode("taiko_fj");
    mode_settings=obs_source_get_settings(mode_source);
    check(std::string(obs_data_get_string(mode_settings,"keys"))=="d:KAT L,f:DON L,j:DON R,k:KAT R","alternate Taiko keyboard bindings");
    obs_data_release(mode_settings);
    load_mode("catch_zx");
    mode_settings=obs_source_get_settings(mode_source);
    check(std::string(obs_data_get_string(mode_settings,"keys"))=="z:←,x:→,Shift:DASH" && obs_data_get_bool(mode_settings,"rhythm_holds"),"Catch Z/X hold layout");
    obs_data_release(mode_settings);
    load_mode("catch");
    mode_settings=obs_source_get_settings(mode_source);
    check(std::string(obs_data_get_string(mode_settings,"keys"))=="Left:←,Right:→,Shift:DASH" &&
      std::string(obs_data_get_string(mode_settings,"positions"))=="0:0,3:0,1:0:2" &&
      obs_data_get_bool(mode_settings,"rhythm_holds") && !obs_data_get_bool(mode_settings,"graph"),
      "Catch arrow layout, wide dash key and hold timeline");
    obs_data_release(mode_settings);
    auto left_key=XKeysymToKeycode(display,XStringToKeysym("Left"));
    auto shift_key=XKeysymToKeycode(display,XStringToKeysym("Shift_L"));
    XTestFakeKeyEvent(display,left_key,True,0);XTestFakeKeyEvent(display,shift_key,True,0);XSync(display,False);
    std::this_thread::sleep_for(550ms);
    auto movement=frame(mode_source);
    check(movement.w==340 && movement.h==228,"Catch compact native dimensions with ribbon area");
    auto left_hold=movement.pixel(318,166),dash_hold=movement.pixel(318,198);
    check(left_hold[0]>left_hold[2]+70 && dash_hold[2]>dash_hold[0]+70,"Catch simultaneous movement and dash durations");
    XTestFakeKeyEvent(display,left_key,False,0);XTestFakeKeyEvent(display,shift_key,False,0);XSync(display,False);
    std::this_thread::sleep_for(350ms);
    auto* no_trail=obs_data_create();obs_data_set_int(no_trail,"trail_height",0);
    obs_source_update(mode_source,no_trail);obs_data_release(no_trail);
    std::this_thread::sleep_for(80ms);
    auto past=frame(mode_source);
    auto past_hold=past.pixel(301,118);
    check(past_hold[0]>past_hold[2]+70,"released hold remains in timeline despite zero decorative trail");
    load_mode("osu");
    mode_settings=obs_source_get_settings(mode_source);
    check(!obs_data_get_bool(mode_settings,"rhythm_holds"),"switching layout restores tap timeline");
    obs_data_release(mode_settings);
    // Every catalog entry must load in OBS and map to distinct physical X11
    // keys. Exercise real input on the first and last binding of each layout.
    for(const auto& game:jkps::game_presets){
      load_mode(game.id);
      auto* d=obs_source_get_settings(mode_source);
      check(std::string(obs_data_get_string(d,"keys"))==game.keys &&
            std::string(obs_data_get_string(d,"positions"))==game.positions &&
            std::string(obs_data_get_string(d,"key_colors"))==game.colors &&
            obs_data_get_bool(d,"rhythm_holds")==game.holds &&
            std::string(obs_data_get_string(d,"trail_fx"))==game.trail_fx && std::string(obs_data_get_string(d,"animation"))==game.animation,
            "game preset applies editable layout, colors and timeline");
      obs_data_release(d);
      auto bindings=jkps::parse_bindings(game.keys);
      auto layout=jkps::make_layout(bindings.size(),game.columns,game.positions);
      auto colors=jkps::parse_colors(game.colors);
      std::vector<KeyCode> keycodes;
      std::set<KeyCode> unique;
      for(const auto& b:bindings){
        auto code=XKeysymToKeycode(display,XStringToKeysym(b.name.c_str()));
        check(code!=0 && unique.insert(code).second,"preset resolves distinct X11 controls");
        keycodes.push_back(code);
      }
      XTestFakeKeyEvent(display,keycodes.front(),True,0);
      if(keycodes.size()>1)XTestFakeKeyEvent(display,keycodes.back(),True,0);
      XSync(display,False);
      std::this_thread::sleep_for(200ms);
      auto f=frame(mode_source);
      check(f.w>=uint32_t(layout.cols*(game.width+8)+8),"catalog layout width");
      for(size_t i:{size_t(0),keycodes.size()-1}){
        auto slot=layout.slots[i];
        int x=8+slot.x*(game.width+8),y=8+slot.y*(game.height+game.trail+8)+game.trail;
        int w=slot.span*(game.width+8)-8;
        auto expected=colors[i].value();
        int matches=0;
        for(int yy=y+game.height/4;yy<y+game.height*3/4;yy+=3)
          for(int xx=x+w/4;xx<x+w*3/4;xx+=3){
            auto pixel=f.pixel(xx,yy);
            int error=std::abs(int(pixel[2])-int(expected&255))+
              std::abs(int(pixel[1])-int((expected>>8)&255))+
              std::abs(int(pixel[0])-int((expected>>16)&255));
            if(pixel[3]>240 && error<100)++matches;
          }
        if(matches<3)throw std::runtime_error(std::string("native pressed color missing for ")+game.id+" / "+bindings[i].name);
      }
      XTestFakeKeyEvent(display,keycodes.front(),False,0);
      if(keycodes.size()>1)XTestFakeKeyEvent(display,keycodes.back(),False,0);
      XSync(display,False);
      std::this_thread::sleep_for(40ms);
    }
    obs_source_dec_showing(mode_source);obs_source_release(mode_source);
    auto* fx_settings=obs_data_create();
    obs_data_set_string(fx_settings,"keys","z:Z");obs_data_set_bool(fx_settings,"stats",false);
    obs_data_set_bool(fx_settings,"counts",false);obs_data_set_int(fx_settings,"trail_height",100);
    obs_data_set_int(fx_settings,"active",0xff0088ee);obs_data_set_int(fx_settings,"idle",0xff302010);
    obs_data_set_int(fx_settings,"trail_ms",350);obs_data_set_int(fx_settings,"release_ms",0);
    auto* fx_source=obs_source_create("jkps.key-overlay","FX pack smoke test",fx_settings,nullptr);
    obs_data_release(fx_settings);check(fx_source!=nullptr,"FX source");
    obs_source_inc_showing(fx_source);
    auto fx_reset=[&]{
      auto* p=obs_source_properties(fx_source);obs_property_button_clicked(obs_properties_get(p,"reset"),fx_source);
      obs_properties_destroy(p);std::this_thread::sleep_for(70ms);
    };
    int index=0;
    for(const char* effect:{"ghost","smear","ribbon","segmented","sparks","particles","wave","glow","inertia","echo","fuzz","tremolo"}){
      bool down=index++%2;
      auto* d=obs_data_create();obs_data_set_string(d,"trail_fx",effect);
      obs_data_set_string(d,"trail_direction",down?"down":"up");obs_data_set_string(d,"animation","none");
      obs_source_update(fx_source,d);obs_data_release(d);fx_reset();
      auto idle_fx=frame(fx_source);
      XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(105ms);
      XTestFakeKeyEvent(display,z,False,0);XSync(display,False);std::this_thread::sleep_for(55ms);
      auto visible_fx=frame(fx_source);
      int pixels=0;const int top=down?82:8;
      for(int yy=top;yy<top+100;++yy)for(int xx=8;xx<92;++xx){
        auto v=visible_fx.pixel(xx,yy);
        if(v[3]>12&&v[2]>v[0]+6)++pixels;
      }
      if(pixels<5)throw std::runtime_error(std::string("trail not visible: ")+effect);
      std::this_thread::sleep_for(400ms);
      check(frame(fx_source).pixels==idle_fx.pixels,"trail expiry restores exact transparent lane");
    }
    for(const char* effect:{"pop","punch","bounce","wobble","flash","edge_pulse","lane_strobe"}){
      auto* d=obs_data_create();obs_data_set_string(d,"trail_fx","off");
      obs_data_set_string(d,"animation",effect);obs_data_set_int(d,"animation_ms",350);
      obs_source_update(fx_source,d);obs_data_release(d);fx_reset();
      auto idle_fx=frame(fx_source);
      XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
      std::this_thread::sleep_for(90ms);
      if(frame(fx_source).pixels==idle_fx.pixels)throw std::runtime_error(std::string("press FX invisible: ")+effect);
      std::this_thread::sleep_for(350ms);
      check(frame(fx_source).pixels==idle_fx.pixels,"press FX expires exactly");
    }
    auto* disabled=obs_data_create();obs_data_set_string(disabled,"trail_fx","particles");
    obs_data_set_int(disabled,"trail_strength",0);obs_data_set_int(disabled,"animation_strength",0);
    obs_source_update(fx_source,disabled);obs_data_release(disabled);fx_reset();
    auto idle_fx=frame(fx_source);
    XTestFakeKeyEvent(display,z,True,0);XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
    std::this_thread::sleep_for(100ms);
    check(frame(fx_source).pixels==idle_fx.pixels,"zero intensity disables both effect layers");
    obs_source_dec_showing(fx_source);obs_source_release(fx_source);

    // Real companion registration, independent input, linked input and lifetime.
    auto* cd=obs_data_create();
    obs_data_set_string(cd,"keys","z:Z,x:X");obs_data_set_string(cd,"key_colors","#ff0000,#00ff00");
    obs_data_set_bool(cd,"companion_labels",false);
    auto* cat=obs_source_create("jkps.companion","Companion smoke test",cd,nullptr);
    obs_data_release(cd);check(cat!=nullptr,"companion registered");
    obs_source_inc_showing(cat);std::this_thread::sleep_for(230ms);
    auto cat_frame=frame(cat);
    check(cat_frame.w==360&&cat_frame.h==320&&cat_frame.pixel(1,1)[3]==0&&cat_frame.pixel(180,100)[3]>245,"transparent native character dimensions");
    auto red_pixels=[](const Frame& f){
      int n=0;
      for(int y=int(f.h*206/320);y<int(f.h*298/320);++y)
        for(int x=int(f.w*14/360);x<int(f.w*180/360);++x){
          auto p=f.pixel(x,y);if(p[2]>150&&p[2]>p[0]+80&&p[2]>p[1]+80)++n;
        }
      return n;
    };
    check(red_pixels(cat_frame)==0,"idle controller not pressed");
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(160ms);
    auto cat_pressed=frame(cat);
    if(auto* path=std::getenv("JKPS_COMPANION_PREVIEW")){
      std::ofstream file(path,std::ios::binary);
      file<<"P6\n"<<cat_pressed.w<<" "<<cat_pressed.h<<"\n255\n";
      for(size_t i=0;i<cat_pressed.pixels.size();i+=4)
        for(int j:{2,1,0}){
          auto v=cat_pressed.pixels[i+j]+(255-cat_pressed.pixels[i+3])*32/255;
          file.put(static_cast<char>(std::min(255,int(v))));
        }
    }
    check(red_pixels(cat_pressed)>1000,"independent input lights companion key");
    check(cat_pressed.pixels!=cat_frame.pixels,"character reacts");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);std::this_thread::sleep_for(380ms);
    check(red_pixels(frame(cat))==0,"companion key releases");
    // Exercise each built-in and seeded appearance through real source updates.
    auto render_character=[&](const char* preset,const char* seed){
      auto* d=obs_data_create();obs_data_set_string(d,"character_preset",preset);
      obs_data_set_string(d,"character_seed",seed);
      obs_source_update(cat,d);obs_data_release(d);
      std::this_thread::sleep_for(120ms);
      XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(115ms);
      auto result=frame(cat);
      check(result.w==360&&result.h==320&&result.pixel(1,1)[3]==0,"character preserves transparent source size");
      check(result.pixel(180,100)[3]>245,"character renders opaque head");
      check(red_pixels(result)>1000,"character variants preserve input feedback");
      XTestFakeKeyEvent(display,z,False,0);XSync(display,False);std::this_thread::sleep_for(45ms);
      return result;
    };
    auto export_character=[&](const Frame& result,const std::string& name){
      if(auto* folder=std::getenv("JKPS_CHARACTER_PREVIEWS")){
        std::ofstream file(std::string(folder)+"/"+name+".ppm",std::ios::binary);
        file<<"P6\n"<<result.w<<" "<<result.h<<"\n255\n";
        for(size_t i=0;i<result.pixels.size();i+=4)
          for(int j:{2,1,0}){
            auto v=result.pixels[i+j]+(255-result.pixels[i+3])*38/255;
            file.put(static_cast<char>(std::min(255,int(v))));
          }
      }
    };
    for(const auto& preset:jkps::character_presets){
      auto result=render_character(preset.id,"1");
      if(preset.species==jkps::Species::rabbit){
        int tall=0;for(int y=12;y<34;++y)for(int x=106;x<247;++x)if(result.pixel(x,y)[3]>230)++tall;
        check(tall>100,"rabbit tall ears");
      }
      if(preset.species==jkps::Species::axolotl){
        int gills=0;for(int y=55;y<130;++y)for(int x=55;x<89;++x)if(result.pixel(x,y)[3]>230)++gills;
        check(gills>80,"axolotl side gills");
      }
      if(preset.species==jkps::Species::robot){
        auto screen=result.pixel(180,92);
        check(screen[0]<100&&screen[1]<100&&screen[2]<100,"robot dark visor");
      }
      export_character(result,preset.id);
    }
    for(const char* seed:{"Sage","Neon","42"}){
      auto result=render_character("seeded",seed);
      export_character(result,std::string("seed-")+seed);
    }
    // Override colors and decorations survive reload of the source settings.
    auto* custom_character=obs_data_create();
    obs_data_set_string(custom_character,"character_preset","fox");obs_data_set_bool(custom_character,"character_override",true);
    obs_data_set_int(custom_character,"companion_coat",0xff00bbee);
    obs_data_set_string(custom_character,"character_accessory","headphones");
    obs_data_set_string(custom_character,"character_marking","stripes");
    obs_source_update(cat,custom_character);obs_data_release(custom_character);
    std::this_thread::sleep_for(140ms);
    auto persisted_character=obs_source_get_settings(cat);
    check(obs_data_get_bool(persisted_character,"character_override")&&obs_data_get_int(persisted_character,"companion_coat")==0xff00bbee &&
      std::string(obs_data_get_string(persisted_character,"character_accessory"))=="headphones","creator settings persisted");
    obs_data_release(persisted_character);
    export_character(frame(cat),"custom-fox");
    auto* reset_character=obs_data_create();obs_data_set_string(reset_character,"character_preset","classic");
    obs_data_set_bool(reset_character,"character_override",false);obs_data_set_int(reset_character,"companion_coat",0xff39323a);
    obs_data_set_string(reset_character,"character_marking","auto");obs_data_set_string(reset_character,"character_accessory","auto");
    obs_source_update(cat,reset_character);obs_data_release(reset_character);
    std::this_thread::sleep_for(280ms);
    auto* cat_props=obs_source_properties(cat);
    auto* cat_preset=obs_data_create();obs_data_set_string(cat_preset,"preset","taiko");
    check(obs_property_modified(obs_properties_get(cat_props,"preset"),cat_preset)&&
      std::string(obs_data_get_string(cat_preset,"companion_deck"))=="drums","Taiko preset selects drum controller");
    obs_data_set_string(cat_preset,"preset","clone_hero");
    check(obs_property_modified(obs_properties_get(cat_props,"preset"),cat_preset)&&
      std::string(obs_data_get_string(cat_preset,"companion_deck"))=="guitar","Clone Hero preset selects guitar controller");
    obs_data_release(cat_preset);obs_properties_destroy(cat_props);
    auto* fd=obs_data_create();
    obs_data_set_string(fd,"keys","z:Z,x:X");obs_data_set_string(fd,"key_colors","#ff0000,#00ff00");
    obs_data_set_bool(fd,"stats",false);obs_data_set_int(fd,"trail_height",0);
    auto* feed_source=obs_source_create("jkps.key-overlay","Companion linked overlay",fd,nullptr);
    obs_data_release(fd);check(feed_source!=nullptr,"linked source");
    const std::string uuid=obs_source_get_uuid(feed_source);
    check(!uuid.empty(),"stable source UUID");
    obs_source_inc_showing(feed_source);
    auto* cp=obs_source_properties(cat);
    auto* link_prop=obs_properties_get(cp,"companion_link");
    bool listed=false;
    for(size_t i=0;i<obs_property_list_item_count(link_prop);++i)
      if(uuid==obs_property_list_item_string(link_prop,i))listed=true;
    check(listed,"link picker discovers regular overlay");
    obs_properties_destroy(cp);
    cd=obs_data_create();obs_data_set_string(cd,"companion_link",uuid.c_str());
    obs_data_set_string(cd,"keys","c:C");obs_data_set_int(cd,"companion_scale",75);
    obs_source_update(cat,cd);obs_data_release(cd);
    std::this_thread::sleep_for(230ms);
    check(frame(cat).w==270&&frame(cat).h==240,"companion scales raster");
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(170ms);
    check(red_pixels(frame(cat))>500,"linked input mirrors actual overlay color despite different independent binding");
    obs_source_set_name(feed_source,"Renamed linked overlay");
    std::this_thread::sleep_for(140ms);
    check(red_pixels(frame(cat))>500,"UUID link survives rename");
    obs_source_dec_showing(feed_source);std::this_thread::sleep_for(220ms);
    check(red_pixels(frame(cat))==0,"hidden overlay invalidates companion feed");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
    auto c_key=XKeysymToKeycode(display,XStringToKeysym("c"));
    XTestFakeKeyEvent(display,c_key,True,0);XSync(display,False);std::this_thread::sleep_for(160ms);
    auto no_fallback=frame(cat);
    // The deck has no keycaps while the linked source is hidden; it must not fall back to independent capture.
    auto empty_deck=no_fallback.pixel(40,205);
    check(empty_deck[0]<90&&empty_deck[1]<90&&empty_deck[2]<90,"missing feed does not show independent key");
    XTestFakeKeyEvent(display,c_key,False,0);XSync(display,False);
    obs_source_inc_showing(feed_source);std::this_thread::sleep_for(180ms);
    XTestFakeKeyEvent(display,z,True,0);XSync(display,False);std::this_thread::sleep_for(160ms);
    check(red_pixels(frame(cat))>500,"feed recovers after showing");
    XTestFakeKeyEvent(display,z,False,0);XSync(display,False);
    obs_source_dec_showing(feed_source);obs_source_release(feed_source);
    std::this_thread::sleep_for(200ms);
    check(red_pixels(frame(cat))==0,"deleted linked source invalidates feed");
    obs_source_dec_showing(cat);obs_source_release(cat);
    XCloseDisplay(display);
    obs_source_dec_showing(source);obs_source_release(source);obs_shutdown();
    std::cout<<"OBS native properties, transparency, X11 edges, layout, accents, fades, trails, graphs, rhythm, motion, SVG and reset PASS\n";
    return 0;
  }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
