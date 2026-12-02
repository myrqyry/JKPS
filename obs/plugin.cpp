#include <obs-module.h>
#include <graphics/graphics.h>
#include <cairo/cairo.h>
#include <pango/pangocairo.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <utility>
#include "x11_input.hpp"
#include "layout.hpp"

OBS_DECLARE_MODULE()
MODULE_EXPORT const char* obs_module_name(void){return "JKPS Overlay";}
MODULE_EXPORT const char* obs_module_description(void){return "Native rhythm-game input overlay for X11";}

namespace {
using namespace jkps;
jkps::Time clock_ms(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
struct Settings {
  int width=84,height=74,trail=135,gap=8,cols=4,radius=10,duration=750;
  bool stats=true,counts=true,graph=false,show_keys=true,trail_down=false,trail_fade=false;
  int graph_height=74,graph_seconds=10,release_ms=0,key_font_size=0;
  std::string style="solid",font="Sans",positions;
  Layout layout;
  std::vector<std::optional<uint32_t>> colors;
  uint32_t graph_color=0xffc98b8b;
  uint32_t idle=0xdb272329,active=0xffc98b8b,ink=0xfff6f4f4,bg=0x00000000;
  std::vector<Binding> bindings;
};
struct Overlay {
  obs_source_t* source;
  std::mutex mutex;
  Settings cfg;
  Model model;
  X11Input input;
  bool visible=false,dirty=true;
  jkps::Time last_draw=-1,next_retry=0;
  int w=1,h=1;
  int64_t drawn_average=-1;
  int tw=0,th=0;
  cairo_surface_t* surface=nullptr;
  gs_texture_t* texture=nullptr;
  obs_hotkey_id reset_hotkey=OBS_INVALID_HOTKEY_ID;
  explicit Overlay(obs_source_t* s):source(s){}
  ~Overlay(){
    if(reset_hotkey!=OBS_INVALID_HOTKEY_ID)obs_hotkey_unregister(reset_hotkey);
    obs_enter_graphics();if(texture)gs_texture_destroy(texture);obs_leave_graphics();
    if(surface)cairo_surface_destroy(surface);
  }
  void reset(){std::lock_guard lock(mutex);model.reset(clock_ms());dirty=true;}
  int key_area()const{
    return cfg.show_keys?cfg.layout.rows*(cfg.height+cfg.trail+cfg.gap)+cfg.gap:0;
  }
  int graph_area()const{return cfg.graph?cfg.graph_height+cfg.gap+20:0;}
  void dimensions(){
    w=cfg.show_keys?cfg.layout.cols*(cfg.width+cfg.gap)+cfg.gap:1;
    if(cfg.stats)w=std::max(w,300);
    if(cfg.graph)w=std::max(w,240);
    h=std::max(1,key_area()+graph_area()+(cfg.stats?64:0));
  }
  void connect(jkps::Time now){
    if(!input.open(cfg.bindings,model)){
      blog(LOG_WARNING,"[jkps-overlay] XInput2.1 unavailable; retrying while visible");
      next_retry=now+5000;
    } else if(input.valid_count()!=cfg.bindings.size())
      blog(LOG_WARNING,"[jkps-overlay] %zu of %zu bindings resolved",input.valid_count(),cfg.bindings.size());
    dirty=true;
  }
};
void rgba(cairo_t* c,uint32_t v,double alpha=1){
  cairo_set_source_rgba(c,(v&255)/255.,((v>>8)&255)/255.,((v>>16)&255)/255.,((v>>24)&255)/255.*alpha);
}
void rounded(cairo_t* c,double x,double y,double w,double h,double r){
  constexpr double pi=3.141592653589793;
  r=std::min({r,w/2,h/2});
  if(r<=0){cairo_rectangle(c,x,y,w,h);return;}
  cairo_new_sub_path(c);
  cairo_arc(c,x+w-r,y+r,r,-pi/2,0);cairo_arc(c,x+w-r,y+h-r,r,0,pi/2);
  cairo_arc(c,x+r,y+h-r,r,pi/2,pi);cairo_arc(c,x+r,y+r,r,pi,3*pi/2);cairo_close_path(c);
}
void text(cairo_t* c,const std::string& s,double x,double y,int width,int px,uint32_t color,bool bold=false,const std::string& family="Sans"){
  if(width<1)return;
  auto* l=pango_cairo_create_layout(c);
  auto* font=pango_font_description_new();
  pango_font_description_set_family(font,family.c_str());
  pango_font_description_set_absolute_size(font,px*PANGO_SCALE);
  pango_font_description_set_weight(font,bold?PANGO_WEIGHT_BOLD:PANGO_WEIGHT_NORMAL);
  pango_layout_set_font_description(l,font);
  pango_layout_set_text(l,s.c_str(),-1);
  pango_layout_set_width(l,width*PANGO_SCALE);
  pango_layout_set_ellipsize(l,PANGO_ELLIPSIZE_END);
  pango_layout_set_alignment(l,PANGO_ALIGN_CENTER);
  pango_layout_set_single_paragraph_mode(l,TRUE);
  rgba(c,color);cairo_move_to(c,x,y);pango_cairo_show_layout(c,l);
  pango_font_description_free(font);g_object_unref(l);
}
uint32_t mix_color(uint32_t a,uint32_t b,double t){
  t=std::clamp(t,0.,1.);uint32_t result=0;
  for(unsigned shift=0;shift<32;shift+=8){
    const double from=(a>>shift)&255,to=(b>>shift)&255;
    result|=static_cast<uint32_t>(from+(to-from)*t+.5)<<shift;
  }
  return result;
}
double press_strength(const Key& key,jkps::Time now,int duration){
  if(key.down)return 1.;
  if(duration<=0 || key.released_at<0)return 0.;
  return std::clamp(1.-static_cast<double>(now-key.released_at)/duration,0.,1.);
}
void paint_graph(cairo_t* c,Overlay& o){
  auto& s=o.cfg;
  const auto values=o.model.rate_history(s.graph_seconds);
  const auto peak=*std::max_element(values.begin(),values.end());
  const double scale=std::max(5.,std::ceil(static_cast<double>(peak)/5.)*5.);
  const double left=std::max(8,s.gap),right=o.w-left;
  const double top=o.key_area()+18,bottom=top+s.graph_height;
  const auto px=[&](size_t i){return left+(right-left)*i/(values.size()-1);};
  const auto py=[&](uint64_t v){return bottom-(bottom-top)*v/scale;};
  cairo_set_line_width(c,1);
  for(int i=0;i<=2;++i){
    rgba(c,s.ink,.15);
    const double y=top+(bottom-top)*i/2;
    cairo_move_to(c,left,y);cairo_line_to(c,right,y);cairo_stroke(c);
  }
  cairo_move_to(c,left,bottom);
  for(size_t i=0;i<values.size();++i)cairo_line_to(c,px(i),py(values[i]));
  cairo_line_to(c,right,bottom);cairo_close_path(c);
  rgba(c,s.graph_color,.20);cairo_fill(c);
  cairo_move_to(c,px(0),py(values[0]));
  for(size_t i=1;i<values.size();++i)cairo_line_to(c,px(i),py(values[i]));
  cairo_set_line_width(c,2);cairo_set_line_join(c,CAIRO_LINE_JOIN_ROUND);
  rgba(c,s.graph_color);cairo_stroke(c);
  rgba(c,s.graph_color);cairo_arc(c,right,py(values.back()),3,0,6.2831853);cairo_fill(c);
  text(c,"KPS  ·  "+std::to_string(s.graph_seconds)+"s  ·  0–"+std::to_string(static_cast<uint64_t>(scale)),
    left,o.key_area(),static_cast<int>(right-left),12,s.ink,false,s.font);
}
void paint(Overlay& o){
  if(!o.surface || cairo_image_surface_get_width(o.surface)!=o.w || cairo_image_surface_get_height(o.surface)!=o.h){
    if(o.surface)cairo_surface_destroy(o.surface);
    o.surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,o.w,o.h);
  }
  if(cairo_surface_status(o.surface)!=CAIRO_STATUS_SUCCESS)return;
  auto* c=cairo_create(o.surface);auto& s=o.cfg;
  cairo_set_operator(c,CAIRO_OPERATOR_SOURCE);rgba(c,s.bg);cairo_paint(c);
  cairo_set_operator(c,CAIRO_OPERATOR_OVER);
  if(s.show_keys)for(size_t i=0;i<s.bindings.size();++i){
    const auto slot=s.layout.slots[i];
    const double x=s.gap+slot.x*(s.width+s.gap);
    const double y=s.gap+slot.y*(s.height+s.trail+s.gap);
    const double w=slot.span*(s.width+s.gap)-s.gap;
    const double base=y+(s.trail_down?0:s.trail);
    const double trail_y=y+(s.trail_down?s.height:0);
    const auto accent=i<s.colors.size() && s.colors[i]?*s.colors[i]:s.active;
    auto& k=o.model.keys[i];
    if(s.trail>0){
      cairo_save(c);cairo_rectangle(c,x,trail_y,w,s.trail);cairo_clip(c);
      for(auto& t:k.trails){
        const auto end=t.end<0?o.model.now:t.end;
        const double age_start=(o.model.now-t.start)*static_cast<double>(s.trail)/s.duration;
        const double age_end=(o.model.now-end)*static_cast<double>(s.trail)/s.duration;
        double top,bottom;
        if(s.trail_down){top=trail_y+age_end;bottom=trail_y+std::max(age_start,age_end+2);}
        else{top=base-std::max(age_start,age_end+2);bottom=base-age_end;}
        const double clipped_top=std::max(trail_y,top);
        const double clipped_bottom=std::min(trail_y+s.trail,bottom);
        if(clipped_bottom<=clipped_top)continue;
        const double opacity=s.trail_fade?std::clamp(1.-static_cast<double>(o.model.now-end)/s.duration,.12,1.):.9;
        rgba(c,accent,opacity);
        rounded(c,x+5,clipped_top,w-10,clipped_bottom-clipped_top,std::min(5,s.radius));cairo_fill(c);
      }
      cairo_restore(c);
    }
    const double strength=press_strength(k,o.model.now,s.release_ms);
    const auto color=mix_color(s.idle,accent,strength);
    const double radius=s.style=="capsule"?std::min(w,static_cast<double>(s.height))/2:s.radius;
    if(s.style=="outline"){
      rgba(c,color,.25+.45*strength);rounded(c,x,base,w,s.height,radius);cairo_fill(c);
      rgba(c,mix_color(s.ink,accent,strength),.6+.4*strength);
      cairo_set_line_width(c,2);rounded(c,x+1,base+1,w-2,s.height-2,std::max(0.,radius-1));cairo_stroke(c);
    }else if(s.style=="soft"){
      auto* gradient=cairo_pattern_create_linear(x,base,x,base+s.height);
      auto stop=[&](double at,uint32_t v){cairo_pattern_add_color_stop_rgba(gradient,at,(v&255)/255.,((v>>8)&255)/255.,((v>>16)&255)/255.,((v>>24)&255)/255.);};
      const uint32_t white=(color&0xff000000)|0xffffff,black=color&0xff000000;
      stop(0,mix_color(color,white,.16));stop(1,mix_color(color,black,.18));
      cairo_set_source(c,gradient);rounded(c,x,base,w,s.height,radius);cairo_fill(c);cairo_pattern_destroy(gradient);
    }else{
      rgba(c,color);rounded(c,x,base,w,s.height,radius);cairo_fill(c);
    }
    const int label_size=s.key_font_size?s.key_font_size:std::clamp(s.height/3,12,30);
    text(c,s.bindings[i].label,x+4,base+(s.counts?s.height*.12:s.height*.30),static_cast<int>(w)-8,label_size,s.ink,true,s.font);
    if(s.counts)text(c,std::to_string(k.count),x+4,base+s.height*.62,static_cast<int>(w)-8,std::clamp(s.height/5,10,18),s.ink,false,s.font);
  }
  if(s.graph)paint_graph(c,o);
  if(s.stats){
    const double y=o.h-61;
    char avg[32];std::snprintf(avg,sizeof avg,"%.1f",o.model.average());
    const std::string values[]={std::to_string(o.model.kps()),std::to_string(o.model.peak),avg,std::to_string(o.model.total)};
    const char* labels[]={"KPS","PEAK","AVERAGE","TOTAL"};
    const int cell=o.w/4;
    for(int i=0;i<4;++i){
      text(c,values[i],i*cell+2,y,cell-4,19,s.ink,true,s.font);
      text(c,labels[i],i*cell+2,y+24,cell-4,11,s.ink,false,s.font);
    }
    if(!o.input.ready())text(c,"X11 input unavailable",4,y+43,o.w-8,12,s.ink,false,s.font);
    else if(s.layout.invalid)text(c,"Invalid positions; using automatic grid",4,y+43,o.w-8,12,s.ink,false,s.font);
    else if(o.input.valid_count()!=s.bindings.size())text(c,"Check key names in Properties",4,y+43,o.w-8,12,s.ink,false,s.font);
  }
  cairo_destroy(c);cairo_surface_flush(o.surface);
}
void defaults(obs_data_t* d){
  obs_data_set_default_string(d,"keys","z:Z,x:X,Mouse1:M1,Mouse2:M2");
  obs_data_set_default_string(d,"preset","custom");
  obs_data_set_default_int(d,"columns",4);obs_data_set_default_int(d,"key_width",84);
  obs_data_set_default_int(d,"key_height",74);obs_data_set_default_int(d,"trail_height",135);
  obs_data_set_default_int(d,"trail_ms",750);obs_data_set_default_int(d,"gap",8);
  obs_data_set_default_int(d,"radius",10);
  obs_data_set_default_int(d,"idle",0xdb272329);obs_data_set_default_int(d,"active",0xffc98b8b);
  obs_data_set_default_int(d,"ink",0xfff6f4f4);obs_data_set_default_int(d,"background",0);
  obs_data_set_default_bool(d,"stats",true);obs_data_set_default_bool(d,"counts",true);
  obs_data_set_default_bool(d,"show_keys",true);
  obs_data_set_default_bool(d,"graph",false);obs_data_set_default_int(d,"graph_height",74);
  obs_data_set_default_int(d,"graph_seconds",10);obs_data_set_default_int(d,"graph_color",0xffc98b8b);
  obs_data_set_default_string(d,"positions","");obs_data_set_default_string(d,"key_colors","");
  obs_data_set_default_string(d,"style","solid");obs_data_set_default_string(d,"appearance","custom");
  obs_data_set_default_string(d,"font","Sans");obs_data_set_default_int(d,"key_font_size",0);
  obs_data_set_default_string(d,"trail_direction","up");obs_data_set_default_bool(d,"trail_fade",false);
  obs_data_set_default_int(d,"release_ms",0);
}
void update(void* data,obs_data_t* d){
  auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);
  auto integer=[&](const char* k,int lo,int hi){return static_cast<int>(std::clamp(obs_data_get_int(d,k),static_cast<long long>(lo),static_cast<long long>(hi)));};
  Settings n;
  n.bindings=parse_bindings(obs_data_get_string(d,"keys"));
  n.cols=integer("columns",1,16);
  n.cols=std::max(n.cols,(static_cast<int>(n.bindings.size())+3)/4);
  n.width=integer("key_width",40,160);n.height=integer("key_height",40,140);
  n.trail=integer("trail_height",0,220);n.duration=integer("trail_ms",100,3000);
  n.gap=integer("gap",0,24);n.radius=integer("radius",0,32);
  n.idle=static_cast<uint32_t>(obs_data_get_int(d,"idle"));n.active=static_cast<uint32_t>(obs_data_get_int(d,"active"));
  n.ink=static_cast<uint32_t>(obs_data_get_int(d,"ink"));n.bg=static_cast<uint32_t>(obs_data_get_int(d,"background"));
  n.stats=obs_data_get_bool(d,"stats");n.counts=obs_data_get_bool(d,"counts");
  n.show_keys=obs_data_get_bool(d,"show_keys");
  n.positions=obs_data_get_string(d,"positions");n.layout=make_layout(n.bindings.size(),n.cols,n.positions);
  n.colors=parse_colors(obs_data_get_string(d,"key_colors"));
  n.style=obs_data_get_string(d,"style");n.font=trim(obs_data_get_string(d,"font"));
  if(n.font.empty())n.font="Sans";
  if(n.font.size()>128)n.font="Sans";
  n.key_font_size=integer("key_font_size",0,64);
  n.trail_down=std::string(obs_data_get_string(d,"trail_direction"))=="down";
  n.trail_fade=obs_data_get_bool(d,"trail_fade");n.release_ms=integer("release_ms",0,500);
  n.graph=obs_data_get_bool(d,"graph");n.graph_height=integer("graph_height",24,180);
  n.graph_seconds=integer("graph_seconds",2,30);n.graph_color=static_cast<uint32_t>(obs_data_get_int(d,"graph_color"));
  bool bindings_changed=n.bindings.size()!=o.cfg.bindings.size();
  if(!bindings_changed)for(size_t i=0;i<n.bindings.size();++i)
    if(lower(n.bindings[i].name)!=lower(o.cfg.bindings[i].name)){bindings_changed=true;break;}
  o.cfg=std::move(n);
  if(bindings_changed){o.input.close();o.model=Model(o.cfg.bindings.size());o.next_retry=0;}
  o.dimensions();o.dirty=true;
}
void reset_hotkey(void* data,obs_hotkey_id,obs_hotkey_t*,bool pressed){if(pressed)static_cast<Overlay*>(data)->reset();}
void* create(obs_data_t* d,obs_source_t* source){
  auto* o=new Overlay(source);update(o,d);
  o->reset_hotkey=obs_hotkey_register_source(source,"jkps.reset","Reset JKPS statistics",reset_hotkey,o);
  return o;
}
void destroy(void* data){delete static_cast<Overlay*>(data);}
bool reset_button(obs_properties_t*,obs_property_t*,void* data){if(data)static_cast<Overlay*>(data)->reset();return false;}
bool preset_changed(obs_properties_t*,obs_property_t*,obs_data_t* d){
  const std::string preset=obs_data_get_string(d,"preset");
  const char* keys=nullptr;const char* positions="";int columns=4;
  if(preset=="osu"){keys="z:Z,x:X,Mouse1:M1,Mouse2:M2";}
  else if(preset=="mania4"){keys="d:D,f:F,j:J,k:K";}
  else if(preset=="mania7"){keys="s:S,d:D,f:F,space:SP,j:J,k:K,l:L";columns=7;}
  else if(preset=="dance"){keys="Left:←,Down:↓,Up:↑,Right:→";}
  else if(preset=="wasd"){keys="w:W,a:A,s:S,d:D,space:SP,Shift:SHIFT,Mouse1:M1,Mouse2:M2";
    positions="1:0,0:1,1:1,2:1,0:2:3,3:1,4:0,5:0";columns=6;}
  else if(preset=="mania6"){keys="s:S,d:D,f:F,j:J,k:K,l:L";columns=6;}
  else if(preset=="mania9"){keys="a:A,s:S,d:D,f:F,space:SP,j:J,k:K,l:L,semicolon:;";columns=9;}
  else if(preset=="numpad"){keys="KP_7:7,KP_8:8,KP_9:9,KP_4:4,KP_5:5,KP_6:6,KP_1:1,KP_2:2,KP_3:3,KP_0:0,KP_Decimal:.";positions="0:0,1:0,2:0,0:1,1:1,2:1,0:2,1:2,2:2,0:3:2,2:3";columns=3;}
  if(!keys)return false;
  obs_data_set_string(d,"keys",keys);obs_data_set_int(d,"columns",columns);
  obs_data_set_string(d,"positions",positions);
  obs_data_set_string(d,"key_colors","");
  // A preset fills editable settings, rather than permanently locking them.
  obs_data_set_string(d,"preset","custom");
  return true;
}
bool appearance_changed(obs_properties_t*,obs_property_t*,obs_data_t* d){
  const std::string style=obs_data_get_string(d,"appearance");
  uint32_t idle,active,ink,background=0;const char* shape="solid";int radius=10,fade=120;
  if(style=="rose"){idle=0xe02b2636;active=0xffb8a0f5;ink=0xfff8f4ff;shape="soft";radius=14;}
  else if(style=="arcade"){idle=0xe02b1720;active=0xfff2cf55;ink=0xfff4f8ff;shape="outline";radius=4;}
  else if(style=="mono"){idle=0xc0202020;active=0xffeeeeee;ink=0xffbcbcbc;shape="outline";radius=8;}
  else if(style=="mint"){idle=0xde302725;active=0xff9bdcb0;ink=0xfff0fff5;shape="capsule";radius=24;}
  else if(style=="classic"){idle=0xdb272329;active=0xffc98b8b;ink=0xfff6f4f4;fade=0;}
  else return false;
  obs_data_set_int(d,"idle",idle);obs_data_set_int(d,"active",active);
  obs_data_set_int(d,"ink",ink);obs_data_set_int(d,"background",background);
  obs_data_set_int(d,"graph_color",active);obs_data_set_int(d,"radius",radius);
  obs_data_set_string(d,"style",shape);obs_data_set_int(d,"release_ms",fade);
  obs_data_set_bool(d,"trail_fade",style!="classic");obs_data_set_string(d,"key_colors","");
  obs_data_set_string(d,"appearance","custom");
  return true;
}
obs_properties_t* props(void* data){
  auto* p=obs_properties_create();
  auto* preset=obs_properties_add_list(p,"preset","Load key layout",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(preset,"Custom / current","custom");
  obs_property_list_add_string(preset,"osu! standard","osu");
  obs_property_list_add_string(preset,"osu!mania 4K","mania4");
  obs_property_list_add_string(preset,"osu!mania 6K","mania6");
  obs_property_list_add_string(preset,"osu!mania 7K","mania7");
  obs_property_list_add_string(preset,"osu!mania 9K","mania9");
  obs_property_list_add_string(preset,"Numpad","numpad");
  obs_property_list_add_string(preset,"StepMania / DDR","dance");
  obs_property_list_add_string(preset,"WASD + mouse","wasd");
  obs_property_set_modified_callback(preset,preset_changed);
  obs_properties_add_text(p,"keys","Keys (comma-separated, key:label)",OBS_TEXT_DEFAULT);
  obs_properties_add_int(p,"columns","Automatic columns",1,16,1);
  auto* positions=obs_properties_add_text(p,"positions","Custom positions (x:y[:width], ...)",OBS_TEXT_DEFAULT);
  obs_property_set_long_description(positions,"Zero-based grid coordinates. One entry per key, in order. Leave empty for automatic layout. Example: 1:0,0:1,1:1,2:1,0:2:3");
  obs_properties_add_bool(p,"show_keys","Show keys and trails");
  obs_properties_add_int(p,"key_width","Key width",40,160,1);
  obs_properties_add_int(p,"key_height","Key height",40,140,1);
  obs_properties_add_int(p,"trail_height","Trail height (0 disables)",0,220,1);
  obs_properties_add_int_slider(p,"trail_ms","Trail duration (ms)",100,3000,50);
  auto* direction=obs_properties_add_list(p,"trail_direction","Trail direction",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(direction,"Up","up");obs_property_list_add_string(direction,"Down","down");
  obs_properties_add_bool(p,"trail_fade","Fade trails");
  obs_properties_add_int_slider(p,"release_ms","Release fade (ms)",0,500,10);
  obs_properties_add_int(p,"gap","Spacing",0,24,1);
  auto* appearance=obs_properties_add_list(p,"appearance","Load appearance",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(appearance,"Custom / current","custom");
  obs_property_list_add_string(appearance,"Classic","classic");
  obs_property_list_add_string(appearance,"Rose Quartz","rose");
  obs_property_list_add_string(appearance,"Arcade","arcade");
  obs_property_list_add_string(appearance,"Monochrome","mono");
  obs_property_list_add_string(appearance,"Mint Capsule","mint");
  obs_property_set_modified_callback(appearance,appearance_changed);
  auto* style=obs_properties_add_list(p,"style","Key style",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(style,"Solid","solid");
  obs_property_list_add_string(style,"Outline","outline");
  obs_property_list_add_string(style,"Soft gradient","soft");
  obs_property_list_add_string(style,"Capsule","capsule");
  obs_properties_add_text(p,"font","Font family",OBS_TEXT_DEFAULT);
  obs_properties_add_int(p,"key_font_size","Label size (0 = auto)",0,64,1);
  obs_properties_add_int_slider(p,"radius","Corner radius",0,32,1);
  obs_properties_add_color_alpha(p,"idle","Idle key color");
  obs_properties_add_color_alpha(p,"active","Pressed key / trail color");
  auto* key_colors=obs_properties_add_text(p,"key_colors","Per-key colors (#RRGGBB, ...)",OBS_TEXT_DEFAULT);
  obs_property_set_long_description(key_colors,"Optional comma-separated colors in key order. Empty or invalid entries use the main pressed color. #RRGGBBAA is also supported.");
  obs_properties_add_color_alpha(p,"ink","Text color");
  obs_properties_add_color_alpha(p,"background","Background");
  obs_properties_add_bool(p,"stats","Show statistics");
  obs_properties_add_bool(p,"counts","Show individual counts");
  obs_properties_add_bool(p,"graph","Show live KPS graph");
  obs_properties_add_int_slider(p,"graph_seconds","Graph history (seconds)",2,30,1);
  obs_properties_add_int_slider(p,"graph_height","Graph height",24,180,2);
  obs_properties_add_color_alpha(p,"graph_color","Graph color");
  obs_properties_add_button2(p,"reset","Reset statistics",reset_button,data);
  return p;
}
void tick(void* data,float){
  auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);
  jkps::Time now=clock_ms();bool showing=obs_source_showing(o.source);
  if(!showing){
    if(o.visible){o.input.close();o.model.release_all(now);o.visible=false;o.dirty=true;}
    return;
  }
  if(!o.visible){o.visible=true;o.next_retry=0;}
  if(!o.input.ready() && now>=o.next_retry)o.connect(now);
  const auto before=o.model.total;const auto before_kps=o.model.kps();
  bool was_animated=o.cfg.trail>0 && std::any_of(o.model.keys.begin(),o.model.keys.end(),[](auto& k){return !k.trails.empty();});
  bool changed=o.input.drain(o.model,now);o.model.advance(now,o.cfg.duration);
  // Release transitions also need a repaint even when the total is unchanged.
  bool animation=false;
  for(auto& k:o.model.keys)if(!k.trails.empty()){animation=true;break;}
  bool fading=o.cfg.show_keys && o.cfg.release_ms>0 && std::any_of(o.model.keys.begin(),o.model.keys.end(),[&](auto& k){
    return !k.down && k.released_at>=0 && o.last_draw<k.released_at+o.cfg.release_ms;
  });
  bool graph_moving=o.cfg.graph && o.model.last_press>=0 && o.last_draw/100!=now/100 &&
    o.last_draw<=o.model.last_press+o.cfg.graph_seconds*1000+1100;
  if(changed || before!=o.model.total || before_kps!=o.model.kps() || fading || graph_moving ||
     (o.cfg.show_keys && o.cfg.trail>0 && (was_animated || animation)) ||
     (o.cfg.stats && o.model.total && now-o.last_draw>=100 &&
       static_cast<int64_t>(o.model.average()*10+.5)!=o.drawn_average))o.dirty=true;
}
uint32_t width(void* data){auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);return o.w;}
uint32_t height(void* data){auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);return o.h;}
void render(void* data,gs_effect_t*){
  auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);
  if(!o.texture || o.tw!=o.w || o.th!=o.h){
    if(o.texture)gs_texture_destroy(o.texture);
    o.texture=gs_texture_create(o.w,o.h,GS_BGRA,1,nullptr,GS_DYNAMIC);
    o.tw=o.w;o.th=o.h;o.dirty=true;
  }
  if(!o.texture)return;
  if(o.dirty){
    paint(o);
    if(cairo_surface_status(o.surface)!=CAIRO_STATUS_SUCCESS)return;
    gs_texture_set_image(o.texture,cairo_image_surface_get_data(o.surface),cairo_image_surface_get_stride(o.surface),false);
    o.dirty=false;o.last_draw=clock_ms();o.drawn_average=static_cast<int64_t>(o.model.average()*10+.5);
  }
  auto* effect=obs_get_base_effect(OBS_EFFECT_DEFAULT);
  gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),o.texture);
  gs_blend_state_push();gs_blend_function(GS_BLEND_ONE,GS_BLEND_INVSRCALPHA);
  while(gs_effect_loop(effect,"Draw"))gs_draw_sprite(o.texture,0,o.w,o.h);
  gs_blend_state_pop();
}
const char* name(void*){return "JKPS Overlay";}
}
bool obs_module_load(void){
  static obs_source_info info{};
  info.id="jkps.key-overlay";info.type=OBS_SOURCE_TYPE_INPUT;
  info.output_flags=OBS_SOURCE_VIDEO|OBS_SOURCE_CUSTOM_DRAW;
  info.get_name=name;info.create=create;info.destroy=destroy;info.update=update;
  info.get_defaults=defaults;info.get_properties=props;info.get_width=width;info.get_height=height;
  info.video_tick=tick;info.video_render=render;
  obs_register_source(&info);return true;
}
