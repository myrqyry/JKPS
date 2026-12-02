#include <obs-module.h>
#include <graphics/graphics.h>
#include <cairo/cairo.h>
#include <pango/pangocairo.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <utility>
#include <unordered_map>
#include <cstring>
#include "companion.hpp"
#include "character.hpp"
#include "director.hpp"
#include "x11_input.hpp"
#include "layout.hpp"
#include "game_presets.hpp"
#include "gamepad_input.hpp"
#include "animation.hpp"
#include "trail_fx.hpp"
#include "svg_settings.hpp"
#include "tosu.hpp"
#include "beatmap_artwork.hpp"
#include "tablet_input.hpp"
namespace jkps { bool edit_source_layout(obs_source_t* source); bool skin_dialog(obs_source_t* source,bool importing,const char* asset_directory); }

OBS_DECLARE_MODULE()
MODULE_EXPORT const char* obs_module_name(void){return "JKPS Overlay";}
MODULE_EXPORT const char* obs_module_description(void){return "Native rhythm-game input overlay for X11";}

namespace {
using namespace jkps;
jkps::Time clock_ms(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
struct CompanionFeed{
  std::mutex mutex;
  CompanionInput state;
  bool live=false;
};
std::mutex feed_registry_mutex;
std::unordered_map<std::string,std::weak_ptr<CompanionFeed>> feed_registry;
std::shared_ptr<CompanionFeed> lookup_feed(const std::string& id){
  if(id.empty())return {};
  std::lock_guard lock(feed_registry_mutex);
  auto it=feed_registry.find(id);
  return it==feed_registry.end()?nullptr:it->second.lock();
}
struct Settings {
  int width=84,height=74,trail=135,gap=8,cols=4,radius=10,duration=750;
  bool stats=true,counts=true,graph=false,show_keys=true,trail_down=false,trail_fade=false;
  int graph_height=74,graph_seconds=10,release_ms=0,key_font_size=0;
  int pad_index=0,pad_threshold=60;
  bool rhythm=false,rhythm_holds=false,tosu=false,tablet=false,map_view=false;
  std::string tablet_path;
  std::string artwork_mode="off";
  bool artwork_palette=false,artwork_backdrop=false,artwork_full_theme=false;
  int artwork_height=112,artwork_strength=70;
  bool needs_art()const{return artwork_mode!="off"||artwork_palette||artwork_backdrop||artwork_full_theme;}
  bool needs_telemetry()const{return tosu||map_view||needs_art();}
  int tablet_height=110;
  int tosu_port=24050,sc_port=20727;
  TelemetryProvider telemetry_provider=TelemetryProvider::Tosu;
  int telemetry_port()const{return telemetry_provider==TelemetryProvider::StreamCompanion?sc_port:tosu_port;}
  std::string telemetry_name()const{return telemetry_provider==TelemetryProvider::StreamCompanion?"StreamCompanion":"tosu";}
  int rhythm_seconds=4,rhythm_row=14,reference_bpm=0,subdivision=2;
  std::string style="solid",font="Sans",positions,animation="none";
  int animation_ms=240,animation_strength=100,trail_strength=100,trail_density=5;
  std::string trail_fx="solid";
  std::string companion_link,companion_deck="keys";
  uint32_t companion_coat=0xff39323a,companion_eyes=0xffa9e7b5;
  Character character;
  std::string character_preset="classic",character_seed="1",character_marking="auto",character_accessory="auto";
  bool character_override=false;
  int companion_scale=100;
  bool companion_labels=true,companion_sleep=true;
  Layout layout;
  std::vector<std::optional<uint32_t>> colors;
  uint32_t graph_color=0xffc98b8b;
  uint32_t idle=0xdb272329,active=0xffc98b8b,ink=0xfff6f4f4,bg=0x00000000;
  std::vector<Binding> bindings;
  std::vector<SvgSpec> art_specs;
};
struct FrameTheme{
  uint32_t idle=0,active=0,graph=0,ink=0,surface=0,secondary=0,highlight=0;
  double amount=0;
  bool full=false;
};
struct Overlay {
  obs_source_t* source;
  const bool companion;
  std::shared_ptr<CompanionFeed> feed;
  std::shared_ptr<CompanionFeed> linked_feed;
  std::string feed_id;
  CompanionInput linked_state;
  bool linked_live=false,feed_published=false;
  jkps::Time companion_since=-1;
  void unregister_feed(){
    if(!feed)return;
    {std::lock_guard lock(feed->mutex);feed->live=false;feed->state={};feed_published=false;}
    if(!feed_id.empty()){
      std::lock_guard lock(feed_registry_mutex);
      auto it=feed_registry.find(feed_id);
      if(it!=feed_registry.end()&&it->second.lock()==feed)feed_registry.erase(it);
      feed_id.clear();
    }
  }
  void register_feed(){
    if(companion||!feed_id.empty())return;
    const char* uuid=obs_source_get_uuid(source);
    if(!uuid||!*uuid)return;
    feed_id=uuid;
    std::lock_guard lock(feed_registry_mutex);
    feed_registry[feed_id]=feed;
  }
  std::mutex mutex;
  Settings cfg;
  FrameTheme theme;
  Model model;
  X11Input input;
  GamepadInput pad;
  TabletInput tablet;
  jkps::Time next_tablet_retry=0;
  TosuPoller tosu_poller;
  std::optional<TosuSnapshot> telemetry;
  ArtworkWorker art_worker;
  std::shared_ptr<const BeatmapArt> beatmap_art;
  ArtRequest art_request;
  jkps::Time art_started=-1;
  void clear_beatmap_art(){
    art_request={};art_worker.configure(art_request);beatmap_art.reset();art_started=-1;dirty=true;
  }
  double artwork_fade(jkps::Time now)const{
    return beatmap_art?smoothstep((now-art_started)/400.):0.;
  }
  std::vector<SvgPair> artwork;
  bool visible=false,dirty=true;
  jkps::Time last_draw=-1,drawn_model_time=-1,next_retry=0,next_pad_retry=0;
  int w=1,h=1;
  int64_t drawn_average=-1;
  int tw=0,th=0;
  cairo_surface_t* surface=nullptr;
  gs_texture_t* texture=nullptr;
  obs_hotkey_id reset_hotkey=OBS_INVALID_HOTKEY_ID;
  explicit Overlay(obs_source_t* s,bool is_companion=false):source(s),companion(is_companion){
    if(!companion)feed=std::make_shared<CompanionFeed>();
  }
  ~Overlay(){
    unregister_feed();
    if(reset_hotkey!=OBS_INVALID_HOTKEY_ID)obs_hotkey_unregister(reset_hotkey);
    obs_enter_graphics();if(texture)gs_texture_destroy(texture);obs_leave_graphics();
    if(surface)cairo_surface_destroy(surface);
  }
  void reset(){std::lock_guard lock(mutex);model.reset(clock_ms());dirty=true;}
  int key_area()const{
    return cfg.show_keys?cfg.layout.rows*(cfg.height+cfg.trail+cfg.gap)+cfg.gap:0;
  }
  int graph_area()const{return cfg.graph?cfg.graph_height+cfg.gap+20:0;}
  int rhythm_area()const{return cfg.rhythm?38+std::max(1,int(cfg.bindings.size()))*cfg.rhythm_row+cfg.gap+14:0;}
  int tosu_area()const{return cfg.tosu?112+cfg.gap:0;}
  int map_area()const{return cfg.map_view?118+cfg.gap:0;}
  int tablet_area()const{return cfg.tablet?cfg.tablet_height+36+cfg.gap:0;}
  int artwork_area()const{return cfg.artwork_mode!="off"?cfg.artwork_height+cfg.gap:0;}
  void dimensions(){
    if(companion){w=360*cfg.companion_scale/100;h=320*cfg.companion_scale/100;return;}
    w=cfg.show_keys?cfg.layout.cols*(cfg.width+cfg.gap)+cfg.gap:1;
    if(cfg.stats)w=std::max(w,300);
    if(cfg.graph)w=std::max(w,240);
    if(cfg.rhythm || cfg.tosu || cfg.tablet || cfg.map_view || cfg.artwork_mode!="off")w=std::max(w,340);
    h=std::max(1,key_area()+graph_area()+rhythm_area()+tosu_area()+map_area()+tablet_area()+artwork_area()+(cfg.stats?64:0));
  }
  void prepare_art(bool force=false){
    artwork.resize(cfg.bindings.size());
    for(size_t i=0;i<artwork.size();++i){
      auto& spec=cfg.art_specs[i];auto& pair=artwork[i];
      int w=cfg.layout.slots[i].span*(cfg.width+cfg.gap)-cfg.gap;
      int h=cfg.height;
      if(!spec.replace){
        w=std::max(1,w-12);
        h=std::max(1,int(h*(spec.label?(cfg.counts?.40:.55):(cfg.counts?.57:.84))));
      }
      if(force || pair.spec!=spec || pair.width!=w || pair.height!=h)
        pair=prepare_svg(spec,w,h);
    }
    dirty=true;
  }
  size_t pad_count()const{return std::count_if(cfg.bindings.begin(),cfg.bindings.end(),[](auto& b){return is_pad_name(b.name);});}
  size_t keyboard_count()const{return cfg.bindings.size()-pad_count();}
  void release_pad(jkps::Time now){
    for(size_t i=0;i<cfg.bindings.size();++i)if(is_pad_name(cfg.bindings[i].name))model.edge(i,false,now);
  }
  void connect(jkps::Time now){
    if(!input.open(cfg.bindings,model,now)){
      blog(LOG_WARNING,"[jkps-overlay] XInput2.1 unavailable; retrying while visible");
      next_retry=now+5000;
    } else if(input.valid_count()!=keyboard_count())
      blog(LOG_WARNING,"[jkps-overlay] %zu of %zu keyboard/mouse bindings resolved",input.valid_count(),keyboard_count());
    dirty=true;
  }
  void connect_pad(jkps::Time now){
    if(!pad.open(cfg.pad_index,cfg.bindings,cfg.pad_threshold)){
      blog(LOG_WARNING,"[jkps-overlay] joystick js%d unavailable; retrying while visible",cfg.pad_index);
      next_pad_retry=now+5000;
    }else if(pad.valid_count()!=pad_count())
      blog(LOG_WARNING,"[jkps-overlay] %zu of %zu controller bindings resolved",pad.valid_count(),pad_count());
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
void text(cairo_t* c,const std::string& s,double x,double y,int width,int px,uint32_t color,bool bold=false,const std::string& family="Sans",std::optional<uint32_t> backing={}){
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
  if(backing){
    PangoRectangle ext{};pango_layout_get_pixel_extents(l,&ext,nullptr);
    if(ext.width>0&&ext.height>0){
      const double left=std::max(x,x+ext.x-3.),right=std::min(x+width,x+ext.x+ext.width+3.);
      rgba(c,*backing);rounded(c,left,y+ext.y-2,right-left,ext.height+4,3);cairo_fill(c);
    }
  }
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
FrameTheme resolve_theme(const Overlay& o,jkps::Time now){
  const auto& s=o.cfg;
  FrameTheme t{s.idle,s.active,s.graph_color,s.ink,0xff202020,0xff353535,s.active};
  if(!o.beatmap_art||(!s.artwork_palette&&!s.artwork_full_theme))return t;
  t.amount=o.artwork_fade(now)*s.artwork_strength/100.;
  if(t.amount<=0)return t;
  const auto blend=[&](uint32_t a,uint32_t b){
    return mix_oklab(a,(b&0xffffffu)|(a&0xff000000u),t.amount);
  };
  if(!s.artwork_full_theme){
    t.active=blend(s.active,o.beatmap_art->accent);t.graph=blend(s.graph_color,o.beatmap_art->accent);
    return t;
  }
  t.full=true;
  auto p=o.beatmap_art->theme;
  t.idle=blend(s.idle,p.secondary);t.active=blend(s.active,p.accent);
  t.graph=blend(s.graph_color,p.highlight);t.ink=blend(s.ink,p.text);
  t.surface=mix_oklab(0xff202020,p.surface,t.amount);
  t.secondary=mix_oklab(0xff353535,p.secondary,t.amount);t.highlight=blend(s.active,p.highlight);
  return t;
}
void panel_theme(cairo_t* c,const Overlay& o,double x,double y,double w,double h){
  if(!o.theme.full||w<=0||h<=0)return;
  rgba(c,o.theme.surface,o.theme.amount);
  rounded(c,x,y,w,h,6);cairo_fill(c);
}
struct KeyLabelTheme{uint32_t ink;std::optional<uint32_t> backing;};
KeyLabelTheme key_label_theme(const Overlay& o,uint32_t color,bool uncertain){
  if(!o.theme.full)return {o.cfg.ink,{}};
  // A translucent, outlined, or custom silhouette is not an opaque reference surface.
  // Use a small opaque label backing instead of claiming contrast against an unknown scene.
  if(uncertain || (color>>24)!=255){
    auto back=color|0xff000000u;
    return {contrast_ink(back),back};
  }
  const auto preferred=o.theme.ink|0xff000000u;
  return {contrast_ratio(color,preferred)>=4.5?preferred:contrast_ink(color),{}};
}
void draw_cover(cairo_t* c,const BeatmapArt& art,bool blurred,double x,double y,double w,double h,double alpha){
  if(w<=0||h<=0||alpha<=0)return;
  auto& bytes=blurred?art.blurred:art.pixels;
  int iw=blurred?art.blur_width:art.width,ih=blurred?art.blur_height:art.height;
  if(iw<=0||ih<=0||bytes.size()!=size_t(iw)*ih)return;
  auto* image=cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(const_cast<uint32_t*>(bytes.data())),CAIRO_FORMAT_ARGB32,iw,ih,iw*4);
  if(cairo_surface_status(image)==CAIRO_STATUS_SUCCESS){
    double scale=std::max(w/iw,h/ih);
    cairo_save(c);cairo_rectangle(c,x,y,w,h);cairo_clip(c);
    cairo_translate(c,x+(w-iw*scale)/2,y+(h-ih*scale)/2);cairo_scale(c,scale,scale);
    cairo_set_source_surface(c,image,0,0);cairo_pattern_set_filter(cairo_get_source(c),CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(cairo_get_source(c),CAIRO_EXTEND_PAD);
    cairo_paint_with_alpha(c,alpha);cairo_restore(c);
  }
  cairo_surface_destroy(image);
}
void artwork_backdrop(cairo_t* c,Overlay& o,double x,double y,double w,double h){
  if(!o.cfg.artwork_backdrop||!o.beatmap_art||w<=0||h<=0)return;
  cairo_save(c);rounded(c,x,y,w,h,6);cairo_clip(c);
  draw_cover(c,*o.beatmap_art,true,x,y,w,h,(o.theme.full?.12:.30)*o.artwork_fade(clock_ms()));
  cairo_restore(c);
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
    rgba(c,o.theme.ink,.15);
    const double y=top+(bottom-top)*i/2;
    cairo_move_to(c,left,y);cairo_line_to(c,right,y);cairo_stroke(c);
  }
  cairo_move_to(c,left,bottom);
  for(size_t i=0;i<values.size();++i)cairo_line_to(c,px(i),py(values[i]));
  cairo_line_to(c,right,bottom);cairo_close_path(c);
  rgba(c,o.theme.graph,.20);cairo_fill(c);
  cairo_move_to(c,px(0),py(values[0]));
  for(size_t i=1;i<values.size();++i)cairo_line_to(c,px(i),py(values[i]));
  cairo_set_line_width(c,2);cairo_set_line_join(c,CAIRO_LINE_JOIN_ROUND);
  rgba(c,o.theme.graph);cairo_stroke(c);
  rgba(c,o.theme.graph);cairo_arc(c,right,py(values.back()),3,0,6.2831853);cairo_fill(c);
  text(c,"KPS  ·  "+std::to_string(s.graph_seconds)+"s  ·  0–"+std::to_string(static_cast<uint64_t>(scale)),
    left,o.key_area(),static_cast<int>(right-left),12,o.theme.ink,false,s.font);
}
void paint_rhythm(cairo_t* c,Overlay& o){
  auto& s=o.cfg;auto& history=o.model.rhythm;
  double top=o.key_area()+o.graph_area(),plot_top=top+38;
  double left=std::max(48,s.gap+44),right=o.w-std::max(8,s.gap);
  double span=s.rhythm_seconds*1000.;
  auto now=o.model.now;double bottom=plot_top+std::max(1,int(s.bindings.size()))*s.rhythm_row;
  const auto xpos=[&](double t){return right-(now-t)*(right-left)/span;};
  auto metrics=history.metrics(now);
  char line[160];
  if(s.rhythm_holds){
    size_t held=std::count_if(o.model.keys.begin(),o.model.keys.end(),[](auto& k){return k.down;});
    std::snprintf(line,sizeof line,"HELD INPUTS  %zu / %zu",held,o.model.keys.size());
  }else if(metrics.intervals)std::snprintf(line,sizeof line,"TAP INTERVAL  %.0f ms   ·   MAD %.0f ms",metrics.median,metrics.jitter);
  else std::snprintf(line,sizeof line,"TAP INTERVAL  —   ·   MAD —");
  text(c,line,4,top,o.w-8,13,o.theme.ink,true,s.font);
  if(s.rhythm_holds)std::snprintf(line,sizeof line,"HOLD DURATION   ·   %d s",s.rhythm_seconds);
  else if(s.reference_bpm>0 && history.anchor>=0){
    if(history.last>=0 && now-history.last<=2000)
      std::snprintf(line,sizeof line,"Reference %d BPM × %d   ·   %+.0f ms",s.reference_bpm,s.subdivision,history.grid_offset(history.group,s.reference_bpm,s.subdivision));
    else std::snprintf(line,sizeof line,"Reference %d BPM × %d",s.reference_bpm,s.subdivision);
  }else if(s.reference_bpm>0)std::snprintf(line,sizeof line,"Reference %d BPM × %d   ·   waiting for tap",s.reference_bpm,s.subdivision);
  else std::snprintf(line,sizeof line,"INPUT TIMELINE   ·   %d s",s.rhythm_seconds);
  text(c,line,4,top+17,o.w-8,11,o.theme.ink,false,s.font);
  cairo_save(c);
  cairo_rectangle(c,left,plot_top,right-left,bottom-plot_top);cairo_clip(c);
  cairo_set_line_width(c,1);
  for(size_t i=0;i<s.bindings.size();++i){
    double y=plot_top+i*s.rhythm_row;
    rgba(c,o.theme.ink,i%2?.065:.025);cairo_rectangle(c,left,y,right-left,s.rhythm_row);cairo_fill(c);
    rgba(c,o.theme.ink,.10);cairo_move_to(c,left,y+s.rhythm_row);cairo_line_to(c,right,y+s.rhythm_row);cairo_stroke(c);
  }
  if(!s.rhythm_holds && s.reference_bpm>0 && history.anchor>=0){
    const double step=60000./s.reference_bpm/s.subdivision;
    const auto first=static_cast<int64_t>(std::ceil((now-span-history.anchor)/step));
    const auto last=static_cast<int64_t>(std::floor((now-history.anchor)/step));
    for(auto i=first;i<=last;++i){
      double x=xpos(history.anchor+i*step);
      rgba(c,o.theme.ink,i%s.subdivision==0?.32:.12);
      cairo_move_to(c,x,plot_top);cairo_line_to(c,x,bottom);cairo_stroke(c);
    }
  }else{
    for(int sec=0;sec<=s.rhythm_seconds;++sec){
      double x=right-sec*(right-left)/s.rhythm_seconds;
      rgba(c,o.theme.ink,.17);cairo_move_to(c,x,plot_top);cairo_line_to(c,x,bottom);cairo_stroke(c);
    }
  }
  if(s.rhythm_holds){
    for(size_t i=0;i<o.model.keys.size();++i){
      auto accent=i<s.colors.size()&&s.colors[i]?*s.colors[i]:o.theme.active;
      rgba(c,accent);
      for(auto h:o.model.keys[i].holds){
        const auto end=h.end<0?now:h.end;
        if(end<now-span)continue;
        const double start=std::max(left,xpos(h.start)),stop=std::min(right,xpos(end));
        if(stop<start)continue;
        rounded(c,std::min(start,right-2),plot_top+i*s.rhythm_row+2,std::max(2.,stop-start),std::max(2,s.rhythm_row-4),2);
        cairo_fill(c);
      }
    }
  }else for(const auto& hit:history.hits){
    if(hit.time<now-span || hit.lane>=s.bindings.size())continue;
    auto accent=hit.lane<s.colors.size()&&s.colors[hit.lane]?*s.colors[hit.lane]:o.theme.active;
    rgba(c,accent);
    double x=xpos(hit.time),y=plot_top+hit.lane*s.rhythm_row;
    rounded(c,x-1.5,y+2,3.,std::max(2,s.rhythm_row-4),1.5);cairo_fill(c);
  }
  cairo_restore(c);
  for(size_t i=0;i<s.bindings.size();++i)
    text(c,s.bindings[i].label,2,plot_top+i*s.rhythm_row,left-4,std::clamp(s.rhythm_row-2,8,12),o.theme.ink,false,s.font);
  text(c,"−"+std::to_string(s.rhythm_seconds)+"s",int(left)-8,bottom,42,10,o.theme.ink,false,s.font);
  text(c,"NOW",int(right)-32,bottom,40,10,o.theme.ink,false,s.font);
}
void paint_tosu(cairo_t* c,Overlay& o){
  auto& s=o.cfg;
  const double top=o.key_area()+o.graph_area()+o.rhythm_area();
  auto& data=o.telemetry;
  if(!data){
    text(c,"osu! · waiting for local "+s.telemetry_name(),4,top+12,o.w-8,15,o.theme.ink,true,s.font);
    text(c,"127.0.0.1:"+std::to_string(s.telemetry_port()),4,top+40,o.w-8,12,o.theme.ink,false,s.font);
    return;
  }
  auto& t=*data;
  auto heading=t.title.empty()?std::string("osu!"):t.title;
  if(!t.artist.empty())heading=t.artist+" — "+heading;
  if(!t.mods.empty() && t.mods!="NM")heading+=" ["+t.mods+"]";
  if(t.bpm)heading+=" · "+std::to_string(int(std::lround(*t.bpm)))+" BPM";
  text(c,heading,4,top+1,o.w-8,15,o.theme.ink,true,s.font);
  if(!t.playing){text(c,s.telemetry_name()+" connected · not playing",4,top+25,o.w-8,12,o.theme.ink,false,s.font);return;}
  auto fmt=[](std::optional<double> value,const char* format){
    if(!value)return std::string("—");
    char buffer[40];std::snprintf(buffer,sizeof buffer,format,*value);return std::string(buffer);
  };
  std::string metrics=fmt(t.combo,"%.0fx")+"   "+fmt(t.accuracy,"%.2f%%")+"   "+fmt(t.pp,"%.0f pp")+"   "+fmt(t.ur,"%.0f UR");
  text(c,metrics,4,top+22,o.w-8,13,o.theme.ink,true,s.font);
  double left=12,right=o.w-12,center=(left+right)/2,mid=top+65;
  rgba(c,o.theme.ink,.15);rounded(c,left,top+43,right-left,41,5);cairo_fill(c);
  cairo_set_line_width(c,1);rgba(c,o.theme.ink,.6);cairo_move_to(c,center,top+43);cairo_line_to(c,center,top+84);cairo_stroke(c);
  for(size_t i=0;i<t.errors.size();++i){
    const auto error=t.errors[i];const double x=center+std::clamp(error/150.,-1.,1.)*(right-left-4)/2;
    rgba(c,error<0?0xffe2bd80:0xffb5a5ec,.22+.78*(i+1)/t.errors.size());
    cairo_rectangle(c,x-1,mid-14,2,28);cairo_fill(c);
  }
  text(c,"EARLY    ·    HIT ERRORS (±150 ms)    ·    LATE",4,top+86,o.w-8,10,o.theme.ink,false,s.font);
  if(t.progress){
    rgba(c,o.theme.ink,.12);rounded(c,left,top+103,right-left,4,2);cairo_fill(c);
    if(*t.progress>0){rgba(c,o.theme.active);rounded(c,left,top+103,(right-left)* *t.progress,4,2);cairo_fill(c);}
  }
}
void paint_map(cairo_t* c,Overlay& o){
  auto& s=o.cfg;const auto top=o.key_area()+o.graph_area()+o.rhythm_area()+o.tosu_area();
  const double left=12,right=o.w-12,yt=top+21,yb=top+69;
  auto& data=o.telemetry;
  text(c,"BEATMAP · DIFFICULTY / TIMING",4,top,o.w-8,12,o.theme.ink,true,s.font);
  rgba(c,o.theme.ink,.08);rounded(c,left,yt,right-left,yb-yt,5);cairo_fill(c);
  if(!data){text(c,"Waiting for "+s.telemetry_name(),4,top+37,o.w-8,12,o.theme.ink,false,s.font);return;}
  auto& t=*data;
  const auto length=t.map_length_ms.value_or(t.strain.empty()?0.:t.strain.back().time);
  if(t.strain.size()>1 && length>0){
    double peak=0;
    for(auto p:t.strain)if(p.time<=length)peak=std::max(peak,p.value);
    peak=std::max(peak,1e-9);
    const auto x=[&](double ms){return left+std::clamp(ms/length,0.,1.)*(right-left);};
    const auto y=[&](double v){return yb-3-std::clamp(v/peak,0.,1.)*(yb-yt-6);};
    cairo_save(c);rounded(c,left,yt,right-left,yb-yt,5);cairo_clip(c);
    cairo_move_to(c,x(t.strain.front().time),yb);
    double last=left;
    for(auto p:t.strain){if(p.time>length)break;last=x(p.time);cairo_line_to(c,last,y(p.value));}
    cairo_line_to(c,last,yb);cairo_close_path(c);rgba(c,o.theme.graph,.32);cairo_fill(c);
    bool first=true;
    for(auto p:t.strain){if(p.time>length)break;
      if(first){cairo_move_to(c,x(p.time),y(p.value));first=false;}else cairo_line_to(c,x(p.time),y(p.value));}
    rgba(c,o.theme.graph,.9);cairo_set_line_width(c,1.5);cairo_stroke(c);
    if(t.playing && t.map_time_ms){
      double at=x(*t.map_time_ms);
      rgba(c,o.theme.ink,.95);cairo_set_line_width(c,2);cairo_move_to(c,at,yt);cairo_line_to(c,at,yb);cairo_stroke(c);
    }
    cairo_restore(c);
  }else text(c,"Difficulty data unavailable",4,top+36,o.w-8,11,o.theme.ink,false,s.font);
  const double st=top+76,sb=top+98;
  rgba(c,o.theme.ink,.09);rounded(c,left,st,right-left,sb-st,4);cairo_fill(c);
  if(!t.playing||!t.map_time_ms){
    text(c,"Waiting for playback position",4,top+81,o.w-8,10,o.theme.ink,false,s.font);
  }else if(t.timing.empty()){
    text(c,"Timing points unavailable from provider",4,top+81,o.w-8,10,o.theme.ink,false,s.font);
  }else{
    const double now=*t.map_time_ms,start=now-4000;
    auto ticks=map_ticks(t.timing,start,now,s.subdivision);
    cairo_save(c);rounded(c,left,st,right-left,sb-st,4);cairo_clip(c);
    for(auto tick:ticks){
      double x=left+(tick.time-start)/4000*(right-left);
      rgba(c,tick.major?o.theme.active:o.theme.ink,tick.major?.95:.30);cairo_set_line_width(c,tick.major?2:1);
      cairo_move_to(c,x,tick.major?st+2:st+9);cairo_line_to(c,x,sb-2);cairo_stroke(c);
    }
    rgba(c,o.theme.ink);cairo_set_line_width(c,2);cairo_move_to(c,right-1,st);cairo_line_to(c,right-1,sb);cairo_stroke(c);
    cairo_restore(c);
  }
  text(c,"LAST 4s OF MAP TIME   ·   NOW",4,top+101,o.w-8,10,o.theme.ink,false,s.font);
}
void paint_tablet(cairo_t* c,Overlay& o){
  auto& cfg=o.cfg;auto state=o.tablet.state();
  double top=o.key_area()+o.graph_area()+o.rhythm_area()+o.tosu_area()+o.map_area();
  text(c,o.tablet.ready()?"TABLET · POSITION / PRESSURE":"TABLET · select a readable pen device",4,top,o.w-8,12,o.theme.ink,true,cfg.font);
  double x=12,y=top+22,w=o.w-52,h=cfg.tablet_height;
  rgba(c,o.theme.ink,.08);rounded(c,x,y,w,h,8);cairo_fill(c);
  rgba(c,o.theme.ink,.22);cairo_set_line_width(c,1);
  rounded(c,x,y,w,h,8);cairo_stroke(c);
  for(int i=1;i<4;++i){
    cairo_move_to(c,x+w*i/4,y);cairo_line_to(c,x+w*i/4,y+h);
    cairo_move_to(c,x,y+h*i/4);cairo_line_to(c,x+w,y+h*i/4);
  }cairo_stroke(c);
  if(state.present){
    cairo_save(c);rounded(c,x,y,w,h,8);cairo_clip(c);
    rgba(c,o.theme.active,state.touch?1:.5);
    cairo_arc(c,x+state.x*w,y+state.y*h,4+state.pressure*7,0,6.2831853);cairo_fill(c);cairo_restore(c);
  }
  rgba(c,o.theme.ink,.12);rounded(c,x+w+10,y,20,h,6);cairo_fill(c);
  if(state.pressure>0){
    double bar=h*state.pressure;rgba(c,o.theme.active);rounded(c,x+w+10,y+h-bar,20,bar,6);cairo_fill(c);
  }
  text(c,state.present?std::to_string(int(state.pressure*100+.5))+"% pressure":(o.tablet.ready()?"Pen out of proximity":"Device unavailable"),4,y+h+3,o.w-8,10,o.theme.ink,false,cfg.font);
}
void paint_now_playing(cairo_t* c,Overlay& o){
  auto& s=o.cfg;
  double top=o.key_area()+o.graph_area()+o.rhythm_area()+o.tosu_area()+o.map_area()+o.tablet_area();
  const double h=s.artwork_height,w=o.w;
  cairo_save(c);rounded(c,0,top,w,h,std::min(s.radius,12));cairo_clip(c);
  if(s.artwork_mode=="image"){
    if(o.beatmap_art)draw_cover(c,*o.beatmap_art,false,0,top,w,h,o.artwork_fade(clock_ms()));
    else text(c,"Artwork unavailable",4,top+h/2-7,o.w-8,13,o.theme.ink,false,s.font);
    cairo_restore(c);return;
  }
  auto card_surface=o.theme.full?((o.theme.surface&0xffffffu)|(uint32_t(std::lround(232+23*o.theme.amount))<<24)):0xe8202020u;
  auto card_ink=o.theme.full?mix_oklab(0xfff6f6f6,o.beatmap_art->theme.text,o.theme.amount):0xfff6f6f6u;
  rgba(c,card_surface);cairo_paint(c);
  if(o.beatmap_art)draw_cover(c,*o.beatmap_art,true,0,top,w,h,(.42-.26*(o.theme.full?o.theme.amount:0.))*o.artwork_fade(clock_ms()));
  const double thumb=std::min(h-16.,w*.36);
  cairo_save(c);rounded(c,8,top+8,thumb,thumb,7);cairo_clip(c);
  rgba(c,o.theme.full?o.theme.secondary:0xff353535);cairo_paint(c);
  if(o.beatmap_art)draw_cover(c,*o.beatmap_art,false,8,top+8,thumb,thumb,o.artwork_fade(clock_ms()));
  cairo_restore(c);
  const double x=thumb+17;const int tw=std::max(1,int(w-x-8));
  auto* t=o.telemetry?&*o.telemetry:nullptr;
  text(c,t&&!t->title.empty()?t->title:"Waiting for beatmap",x,top+h*.14,tw,std::clamp(int(h*.18),13,22),card_ink,true,s.font);
  text(c,t?t->artist:"",x,top+h*.39,tw,std::clamp(int(h*.13),10,15),card_ink,false,s.font);
  std::string detail=t?t->difficulty:"";
  if(t&&t->bpm){if(!detail.empty())detail+=" · ";detail+=std::to_string(int(std::lround(*t->bpm)))+" BPM";}
  text(c,detail,x,top+h*.62,tw,std::clamp(int(h*.11),10,14),card_ink,false,s.font);
  rgba(c,o.theme.full?o.theme.highlight:o.theme.active,.90);rounded(c,x,top+h-10,tw*(t&&t->progress?*t->progress:1.),3,1.5);cairo_fill(c);
  cairo_restore(c);
}
void paint_trail_fx(cairo_t* c,const Settings& s,const Key& key,size_t lane,
                    jkps::Time now,double x,double edge,double w,uint32_t accent){
  if(s.trail<=0||s.trail_fx=="off"||s.trail_strength==0||key.trails.empty())return;
  const double strength=s.trail_strength/100.,h=s.trail;
  const double inset=std::min(5.,w*.12),inner=w-2*inset;
  cairo_save(c);cairo_translate(c,x,edge);cairo_scale(c,1,s.trail_down?1:-1);
  cairo_rectangle(c,0,0,w,h);cairo_clip(c);
  const auto fill=[&](double left,double top,double width,double height,double radius,double alpha){
    if(height<=0||width<=0||alpha<=0)return;
    rgba(c,accent,std::clamp(alpha*strength,0.,1.));
    rounded(c,left,top,width,height,radius);cairo_fill(c);
  };
  const bool particles=s.trail_fx=="particles"||s.trail_fx=="sparks";
  const size_t limit=particles?16:32;
  // Most recent edges first; bounded draw cost at high input rates.
  size_t drawn=0;
  for(auto it=key.trails.rbegin();it!=key.trails.rend()&&drawn<limit;++it){
    auto t=*it;
    if(particles){
      double p=double(now-t.start)/s.duration;
      if(p<0||p>=1)continue;
      ++drawn;
      for(int i=0;i<s.trail_density;++i){
        auto part=trail_particle(t.start,lane,i,p);
        double px=part.x*w,py=part.distance*h;
        if(s.trail_fx=="sparks"){
          double sw=std::min(3.,w*.08)*part.size;
          double sh=std::min(16.,h*.18)*part.size*(.5+p);
          fill(px-sw/2,py,sw,sh,sw/2,part.alpha);
        }else{
          double r=std::min({5.,w*.085,h*.10})*part.size;
          rgba(c,accent,part.alpha*strength);
          cairo_arc(c,px,py,r,0,6.283185307);cairo_fill(c);
        }
      }
      continue;
    }
    if(s.trail_fx=="inertia"||s.trail_fx=="echo"){
      const double size=std::min(h*.14,12.);
      if(s.trail_fx=="inertia"){
        auto pulse=inertia_pulse(t.start,now,s.duration);
        if(!pulse)continue;
        ++drawn;
        const double y=pulse->distance*(h-size);
        const double tail=std::min(y,h*.18);
        // A fast launch, slowing head and a short fading wake.
        for(int i=0;i<3;++i){
          const double width=inner*(.38+.16*i);
          fill((w-width)/2,y-tail*(i+1)/3,width,size+tail*(i+1)/3,6,pulse->alpha*(i==0?.8:.18));
        }
      }else{
        const auto pulses=echo_pulses(t.start,now,s.duration,s.trail_density);
        if(!pulses.count)continue;
        ++drawn;
        for(int i=pulses.count-1;i>=0;--i){
          const auto& pulse=pulses.items[i];
          const double width=inner*(.82-.06*i);
          fill((w-width)/2,pulse.distance*(h-size),width,size,4,pulse.alpha);
        }
      }
      continue;
    }
    auto span=trail_span(t,now,s.duration,s.trail);
    if(!span)continue;
    ++drawn;
    double a=span->near,b=span->far,len=b-a;
    double opacity=s.trail_fade?std::clamp(1.-a/h,.12,1.):.9;
    const auto centered=[&](double top,double width,double height,double radius,double alpha){
      fill((w-width)/2,top,width,height,radius,alpha);
    };
    if(s.trail_fx=="ghost"){
      // Separate echoes follow both short taps and sustained holds.
      double extent=std::min(h-a,std::max(len,std::min(h*.30,8.*s.trail_density)));
      int count=std::clamp(s.trail_density,1,8);
      double step=extent/count;
      for(int i=0;i<count;++i){
        double p=double(i)/count;
        centered(a+i*step,inner*(.92-.35*p),std::max(1.,step*.60),s.radius,
          opacity*(.75-.50*p));
      }
    }else if(s.trail_fx=="segmented"){
      int count=std::clamp(int(std::ceil(len/std::max(4.,h/(s.trail_density*3.)))),1,24);
      double step=len/count;
      for(int i=0;i<count;++i)
        centered(a+i*step,inner*.83,std::max(1.,step-2),2,opacity);
    }else if(s.trail_fx=="smear"){
      double extent=std::min(h-a,std::max(len,h*.16));
      rgba(c,accent,opacity*.9*strength);
      cairo_move_to(c,w/2-inner*.46,a);
      cairo_line_to(c,w/2+inner*.46,a);
      cairo_curve_to(c,w/2+inner*.30,a+extent*.35,w/2+inner*.12,a+extent*.8,w/2,a+extent);
      cairo_curve_to(c,w/2-inner*.12,a+extent*.8,w/2-inner*.30,a+extent*.35,w/2-inner*.46,a);
      cairo_close_path(c);cairo_fill(c);
    }else if(s.trail_fx=="ribbon"){
      double extent=std::min(h-a,std::max(len,3.));
      // Soft edge/core layering; no off-screen blur allocation.
      centered(a,inner*.76,extent,8,opacity*.20);
      centered(a,inner*.54,extent,6,opacity*.50);
      centered(a,inner*.25,extent,4,opacity*.82);
    }else if(s.trail_fx=="wave"){
      double extent=std::min(h-a,std::max(len,h*.18));
      int samples=std::clamp(3*s.trail_density,3,24);
      auto half=[&](double p){
        return inner*(.19+.14*std::sin(6.283185307*(p*1.5+a/h)))*(1-.55*p);
      };
      rgba(c,accent,opacity*.84*strength);
      cairo_move_to(c,w/2-half(0),a);
      for(int i=1;i<=samples;++i){double p=double(i)/samples;cairo_line_to(c,w/2-half(p),a+p*extent);}
      for(int i=samples;i>=0;--i){double p=double(i)/samples;cairo_line_to(c,w/2+half(p),a+p*extent);}
      cairo_close_path(c);cairo_fill(c);
    }else if(s.trail_fx=="fuzz"){
      // The same age/lane/press always gives the same continuous shape.
      // Limit path complexity; do not randomly regenerate on each frame.
      const int samples=std::clamp(4*s.trail_density,4,32);
      const auto center=[&](double p){return w/2+inner*.28*fuzz_offset(t.start,lane,p,s.trail_density);};
      const double half=inner*.15;
      rgba(c,accent,opacity*.9*strength);
      cairo_move_to(c,center(a/h)-half,a);
      for(int i=1;i<=samples;++i){double y=a+len*i/samples;cairo_line_to(c,center(y/h)-half,y);}
      for(int i=samples;i>=0;--i){double y=a+len*i/samples;cairo_line_to(c,center(y/h)+half,y);}
      cairo_close_path(c);cairo_fill(c);
    }else if(s.trail_fx=="tremolo"){
      // Oscillating intensity across the trail's timestamp axis.
      const int count=std::clamp(int(std::ceil(len/h*s.trail_density*12)),1,96);
      const double step=len/count;
      for(int i=0;i<count;++i)
        centered(a+i*step,inner*.76,step,0,opacity*tremolo_alpha((a+(i+.5)*step)/h,s.trail_density));
    }else if(s.trail_fx=="glow"){
      double extent=std::min(h-a,std::max(len,h*.10));
      // Several cheap nested translucent bands approximate a glow.
      centered(a,inner,extent,10,opacity*.12);
      centered(a,inner*.75,extent,8,opacity*.18);
      centered(a,inner*.46,extent,6,opacity*.35);
      centered(a,inner*.18,extent,3,opacity*.88);
    }
  }
  cairo_restore(c);
}
CompanionInput companion_input(const Overlay& o,jkps::Time now){
  CompanionInput result;
  const auto theme=resolve_theme(o,now);
  result.layout=o.cfg.layout;result.deck=o.cfg.companion_deck;result.accent=theme.active;
  result.last_activity=o.model.last_hold_edge;
  result.lanes.reserve(o.cfg.bindings.size());
  for(size_t i=0;i<o.cfg.bindings.size();++i){
    const auto& key=o.model.keys[i];
    result.lanes.push_back({o.cfg.bindings[i].label,i<o.cfg.colors.size()&&o.cfg.colors[i]?*o.cfg.colors[i]:theme.active,key.down,key.pressed_at});
  }
  return result;
}
void publish_feed(Overlay& o,jkps::Time now){
  if(!o.feed)return;
  if(o.feed.use_count()==1){
    if(o.feed_published){
      std::lock_guard lock(o.feed->mutex);o.feed->live=false;o.feed->state={};o.feed_published=false;
    }
    return;
  }
  auto state=companion_input(o,now);
  std::lock_guard lock(o.feed->mutex);o.feed->state=std::move(state);o.feed->live=true;o.feed_published=true;
}
void ellipse(cairo_t* c,double x,double y,double rx,double ry,uint32_t color,double alpha=1){
  cairo_save(c);cairo_translate(c,x,y);cairo_scale(c,rx,ry);
  cairo_new_sub_path(c);cairo_arc(c,0,0,1,0,6.283185307);rgba(c,color,alpha);cairo_fill(c);cairo_restore(c);
}
void companion_paint(cairo_t* c,Overlay& o){
  const auto& s=o.cfg;const auto now=o.model.now;
  const bool linked=!s.companion_link.empty();
  const auto in=linked?o.linked_state:companion_input(o,now);
  auto pose=companion_pose(in,now,o.companion_since<0?now:o.companion_since,s.companion_sleep);
  const auto rects=companion_deck(in.layout);
  const auto& character=s.character;
  const auto species=character.species;
  const uint32_t coat=character.coat,eye=character.eyes;
  const uint32_t shadow=mix_color(coat,0xff15131a,.42),light=mix_color(coat,0xffe4dbed,.15);
  const uint32_t edge=mix_color(coat,0xff101017,.55),pink=character.accent;
  const auto cream=mix_color(coat,0xfff7f3ed,.78);
  const auto marking_color=mix_color(coat,contrast_ink(coat),.32);
  const double lean=pose.lean*9.,body_y=pose.sleep?17.:pose.energy*-3.;
  const double tail_phase=std::sin(double(std::max<jkps::Time>(0,now-o.companion_since))*(pose.sleep?.0009:.003));
  cairo_save(c);cairo_scale(c,o.w/360.,o.h/320.);
  // All character art is original procedural Cairo geometry. No upstream assets.
  // Species silhouettes use the same paw rig; never read external assets.
  if(species==Species::cat||species==Species::fox||species==Species::axolotl){
    const bool bushy=species==Species::fox,fin=species==Species::axolotl;
    auto tail=[&](double width,uint32_t col){
      rgba(c,col);cairo_set_line_width(c,width);cairo_set_line_cap(c,CAIRO_LINE_CAP_ROUND);
      cairo_move_to(c,226,187);
      cairo_curve_to(c,287,203,310,139,282+tail_phase*9,118+body_y);cairo_stroke(c);
    };
    tail(bushy?38:fin?28:20,edge);tail(bushy?31:fin?22:14,coat);
    if(bushy)ellipse(c,282+tail_phase*9,118+body_y,15.5,16,cream);
    if(fin)ellipse(c,282+tail_phase*9,118+body_y,12,18,pink,.75);
  }else if(species==Species::rabbit){
    ellipse(c,245,182+body_y,19,19,edge);ellipse(c,245,182+body_y,16,16,cream);
  }else if(species==Species::bear){
    ellipse(c,245,185+body_y,12,13,edge);ellipse(c,245,184+body_y,9,10,coat);
  }
  ellipse(c,180,171+body_y,66,51,edge);ellipse(c,180,169+body_y,63,48,coat);
  ellipse(c,180,180+body_y,42,32,species==Species::fox||species==Species::rabbit?cream:light,.70);
  cairo_save(c);cairo_translate(c,lean,body_y);
  cairo_translate(c,180,0);cairo_scale(c,character.head_width,1);cairo_translate(c,-180,0);
  auto ear=[&](double x,int sign){
    cairo_save(c);cairo_translate(c,x,0);cairo_scale(c,sign,1);
    rgba(c,edge);cairo_move_to(c,-27,101);cairo_line_to(c,-25,40);
    cairo_curve_to(c,-24,31,-16,30,-10,35);
    cairo_line_to(c,34,82);cairo_close_path(c);cairo_fill(c);
    rgba(c,coat);cairo_move_to(c,-23,96);cairo_line_to(c,-22,43);
    cairo_curve_to(c,-20,35,-15,35,-11,40);
    cairo_line_to(c,28,82);cairo_close_path(c);cairo_fill(c);
    rgba(c,pink,.65);cairo_move_to(c,-16,48);cairo_line_to(c,15,80);
    cairo_line_to(c,-18,82);cairo_close_path(c);cairo_fill(c);
    cairo_restore(c);
  };
  if(species==Species::cat||species==Species::fox){
    cairo_save(c);cairo_translate(c,180,95);cairo_scale(c,1,character.ear_size*(species==Species::fox?1.18:1));cairo_translate(c,-180,-95);
    ear(126,1);ear(234,-1);cairo_restore(c);
  }else if(species==Species::rabbit){
    for(int side:{-1,1}){
      cairo_save(c);cairo_translate(c,180+side*32,65);cairo_rotate(c,side*.20);
      ellipse(c,0,0,19,46*character.ear_size,edge);
      ellipse(c,0,0,16,43*character.ear_size,coat);
      ellipse(c,0,-3,8,32*character.ear_size,pink,.85);cairo_restore(c);
    }
  }else if(species==Species::bear){
    for(int side:{-1,1}){
      ellipse(c,180+side*57,66,25*character.ear_size,25*character.ear_size,edge);
      ellipse(c,180+side*57,66,21*character.ear_size,21*character.ear_size,coat);
      ellipse(c,180+side*57,66,12*character.ear_size,12*character.ear_size,cream,.70);
    }
  }else if(species==Species::frog){
    for(int side:{-1,1}){
      ellipse(c,180+side*40,68,29,31,edge);
      ellipse(c,180+side*40,68,26,28,coat);
    }
  }else if(species==Species::axolotl){
    for(int side:{-1,1})for(int i=0;i<3;++i){
      double x=180+side*(75+i%2*8),y=75+i*22;
      cairo_save(c);cairo_translate(c,x,y);cairo_rotate(c,side*(i-1)*.38);
      ellipse(c,side*12,0,25*character.ear_size,8,edge);
      ellipse(c,side*12,0,22*character.ear_size,5.5,pink);
      for(int k=0;k<3;++k)ellipse(c,side*(12+k*8),-5,2,4,pink,.8);
      cairo_restore(c);
    }
  }else if(species==Species::robot){
    for(int side:{-1,1}){
      rgba(c,edge);rounded(c,180+side*75-12,91,24,39,6);cairo_fill(c);
      rgba(c,pink);rounded(c,180+side*75-9,96,18,29,4);cairo_fill(c);
    }
  }
  if(species==Species::robot){
    rgba(c,edge);rounded(c,103,48,154,123,24);cairo_fill(c);
    rgba(c,coat);rounded(c,107,52,146,115,21);cairo_fill(c);
    rgba(c,0xff2e3037);rounded(c,119,75,122,68,15);cairo_fill(c);
  }else{
    ellipse(c,180,110,species==Species::frog?81:75,species==Species::frog?53:62,edge);
    ellipse(c,180,109,species==Species::frog?78:72,species==Species::frog?50:59,coat);
  }
  if(species==Species::fox){
    ellipse(c,150,137,38,23,cream);ellipse(c,210,137,38,23,cream);
  }else if(species==Species::bear||species==Species::rabbit){
    ellipse(c,180,137,32,25,cream);
  }
  // Markings are contained in the head rather than floating outside the silhouette.
  cairo_save(c);
  if(species==Species::robot){rounded(c,107,52,146,115,21);cairo_clip(c);}
  else{cairo_save(c);cairo_translate(c,180,109);cairo_scale(c,species==Species::frog?78:72,species==Species::frog?50:59);cairo_arc(c,0,0,1,0,6.283185307);cairo_restore(c);cairo_clip(c);}
  if(character.marking==Marking::blaze){
    rgba(c,cream,.86);cairo_move_to(c,163,45);cairo_curve_to(c,190,66,165,90,195,105);
    cairo_curve_to(c,211,74,194,55,196,44);cairo_close_path(c);cairo_fill(c);
  }else if(character.marking==Marking::spots){
    for(auto pt:std::array<std::array<double,3>,5>{{{130,81,7},{143,65,4},{216,75,9},{228,90,4},{180,62,5}}})
      ellipse(c,pt[0],pt[1],pt[2],pt[2]*.80,marking_color,.65);
  }else if(character.marking==Marking::stripes){
    rgba(c,marking_color,.72);cairo_set_line_width(c,7);cairo_set_line_cap(c,CAIRO_LINE_CAP_ROUND);
    for(int i=-1;i<=1;++i){cairo_move_to(c,180+i*20,49);cairo_line_to(c,180+i*13,77+5*(i==0));}
    cairo_stroke(c);
  }cairo_restore(c);
  ellipse(c,159,84,44,23,light,.20);
  double open=std::max(.08,1-pose.blink);
  const double gaze=pose.lean*5.;
  const double ey=species==Species::frog?80.:109.;
  const double eye_offset=species==Species::frog?40.:29.;
  for(double ex:{180-eye_offset,180+eye_offset}){
    if(open<.18){
      rgba(c,eye);cairo_set_line_width(c,3);cairo_move_to(c,ex-12,ey+3);
      cairo_curve_to(c,ex-7,ey+9,ex+7,ey+9,ex+12,ey+3);cairo_stroke(c);
    }else{
      if(species==Species::robot){
        rgba(c,eye);rounded(c,ex-13+gaze*.4,ey-15*open,26,30*open,5);cairo_fill(c);
        rgba(c,eye,.20);rounded(c,ex-17,ey-19*open,34,38*open,7);cairo_fill(c);
      }else{
        ellipse(c,ex,ey,16,20*open,edge);
        ellipse(c,ex,ey,14,18*open,eye);
        ellipse(c,ex+gaze,ey+1,(species==Species::cat?5:8)+pose.energy*3,13*open,0xff15121b);
        ellipse(c,ex+gaze+3,ey-7,3.2,3.2*open,0xffffffff,.9);
      }
    }
  }
  if(species==Species::frog||species==Species::axolotl){
    ellipse(c,140,123,10,5,pink,.46);ellipse(c,220,123,10,5,pink,.46);
    rgba(c,edge);cairo_set_line_width(c,3);
    cairo_move_to(c,162,127);cairo_curve_to(c,170,144,190,144,198,127);cairo_stroke(c);
    if(species==Species::frog){
      ellipse(c,171,115,2,1.6,edge);ellipse(c,189,115,2,1.6,edge);
    }
  }else if(species==Species::robot){
    rgba(c,eye);rounded(c,161,130,38,4,2);cairo_fill(c);
    for(double x:{129.,231.})ellipse(c,x,150,3,3,pink);
  }else{
    ellipse(c,140,133,12,5,pink,.24);ellipse(c,220,133,12,5,pink,.24);
    rgba(c,species==Species::bear||species==Species::fox?edge:pink);
    cairo_move_to(c,174,131);cairo_curve_to(c,178,128,182,128,186,131);
    cairo_line_to(c,180,136);cairo_close_path(c);cairo_fill(c);
    rgba(c,species==Species::cat?light:edge);cairo_set_line_width(c,2.4);cairo_move_to(c,180,136);
    cairo_curve_to(c,178,143,170,144,166,139);
    cairo_move_to(c,180,136);cairo_curve_to(c,182,143,190,144,194,139);cairo_stroke(c);
    if(species==Species::rabbit){
      rgba(c,0xfffafafa);rounded(c,176,140,8,7,2);cairo_fill(c);
      rgba(c,edge,.5);cairo_set_line_width(c,1);cairo_move_to(c,180,141);cairo_line_to(c,180,146);cairo_stroke(c);
    }
    if(species==Species::cat||species==Species::fox||species==Species::rabbit){
      rgba(c,species==Species::cat?light:edge,.72);cairo_set_line_width(c,1.5);
      for(int i=0;i<3;++i){
        cairo_move_to(c,132,133+i*4);cairo_line_to(c,104,126+i*9);
        cairo_move_to(c,228,133+i*4);cairo_line_to(c,256,126+i*9);
      }cairo_stroke(c);
    }
  }
  if(character.accessory==Accessory::bow){
    double x=223,y=68;
    rgba(c,pink);cairo_move_to(c,x,y);cairo_line_to(c,x-22,y-13);
    cairo_curve_to(c,x-30,y-13,x-30,y+13,x-22,y+13);cairo_line_to(c,x,y);
    cairo_line_to(c,x+22,y-13);cairo_curve_to(c,x+30,y-13,x+30,y+13,x+22,y+13);
    cairo_close_path(c);cairo_fill(c);ellipse(c,x,y,7,8,edge);ellipse(c,x,y,5,6,pink);
  }else if(character.accessory==Accessory::headphones){
    rgba(c,edge);cairo_set_line_width(c,10);cairo_arc(c,180,106,78,3.36,6.06);cairo_stroke(c);
    rgba(c,pink);cairo_set_line_width(c,5);cairo_arc(c,180,106,78,3.36,6.06);cairo_stroke(c);
    for(double x:{103.,257.}){rgba(c,edge);rounded(c,x-11,96,22,41,8);cairo_fill(c);
      rgba(c,pink);rounded(c,x-8,100,16,33,6);cairo_fill(c);}
  }else if(character.accessory==Accessory::antenna){
    rgba(c,edge);cairo_set_line_width(c,5);cairo_move_to(c,180,53);cairo_line_to(c,180+tail_phase*4,29);cairo_stroke(c);
    ellipse(c,180+tail_phase*4,26,8,8,edge);ellipse(c,180+tail_phase*4,26,5.5,5.5,eye);
  }
  cairo_restore(c);
  // A miniature controller uses the exact logical input layout (including spans).
  if(in.deck=="guitar"){
    rgba(c,shadow);rounded(c,12,203,336,99,29);cairo_fill(c);
    rgba(c,mix_color(in.accent,shadow,.67));rounded(c,17,205,326,91,26);cairo_fill(c);
  }else{
    rgba(c,0xff191820);rounded(c,8,201,344,105,15);cairo_fill(c);
    rgba(c,in.deck=="arcade"?0xff4c3e33:0xff3b3540);rounded(c,10,201,340,99,13);cairo_fill(c);
    if(in.deck=="arcade"){
      for(double sx:{16.,344.})ellipse(c,sx,301,2,2,0xffaaa4a0);
    }
  }
  for(size_t i=0;i<rects.size()&&i<in.lanes.size();++i){
    const auto& r=rects[i];const auto& lane=in.lanes[i];
    const double age=lane.pressed<0?1.:std::clamp(double(now-lane.pressed)/240.,0.,1.);
    const double p=lane.down?1.:(1-age)*(1-age);
    const double dip=p*std::min(4.,r.h*.12);
    const double top=r.y+dip,hh=std::max(1.,r.h-4-dip);
    const auto base=mix_color(0xff55505c,lane.color|0xff000000u,p);
    if(in.deck=="drums"){
      double radius=std::min(r.w,hh)*.47;
      ellipse(c,r.x+r.w/2,top+hh/2,radius,radius,0xff211f27);
      ellipse(c,r.x+r.w/2,top+hh/2,std::max(1.,radius-2),std::max(1.,radius-2),base);
    }else{
      double radius=in.deck=="guitar"?std::min(r.w,hh)*.4:in.deck=="arcade"?std::min(14.,hh*.32):std::min(8.,hh*.22);
      rgba(c,0xff191820);rounded(c,r.x,r.y+3,r.w,r.h-3,radius);cairo_fill(c);
      rgba(c,base);rounded(c,r.x,top,r.w,hh,radius);cairo_fill(c);
      rgba(c,mix_color(base,0xffffffff,.20),.8);rounded(c,r.x+2,top+2,std::max(1.,r.w-4),std::max(1.,hh*.15),radius*.4);cairo_fill(c);
    }
    if(s.companion_labels&&r.w>=12&&hh>=10){
      cairo_save(c);cairo_rectangle(c,r.x,top,r.w,hh);cairo_clip(c);
      text(c,lane.label,r.x+1,top+std::max(0.,(hh-12)*.5),int(r.w)-2,std::clamp(int(hh*.40),8,15),contrast_ink(base),true,s.font);
      cairo_restore(c);
    }
  }
  auto paw=[&](CompanionPaw p,int side){
    double px=180+side*45,py=196;
    if(p.lane>=0&&size_t(p.lane)<rects.size()){
      auto r=rects[size_t(p.lane)];double reach=.40+.60*p.press;
      px+=(r.x+r.w*.5-px)*reach;
      py+=(r.y+r.h*.32-py)*reach;
    }
    const double shoulder=180+side*43;
    rgba(c,edge);cairo_set_line_width(c,23);cairo_move_to(c,shoulder,173+body_y);
    cairo_curve_to(c,shoulder+side*9,191,px,py-13,px,py);cairo_stroke(c);
    rgba(c,coat);cairo_set_line_width(c,18);cairo_move_to(c,shoulder,173+body_y);
    cairo_curve_to(c,shoulder+side*9,191,px,py-13,px,py);cairo_stroke(c);
    ellipse(c,px,py,15,10,edge);ellipse(c,px,py-1,13,9,light);
    for(int j=-1;j<=1;++j)ellipse(c,px+j*5,py+1,1.5,2.2,shadow,.7);
    if(p.lane>=0&&p.press>.15&&size_t(p.lane)<in.lanes.size()){
      rgba(c,in.lanes[size_t(p.lane)].color,.75*p.press);cairo_set_line_width(c,2);
      cairo_arc(c,px,py,17+5*(1-p.press),3.5,5.9);cairo_stroke(c);
    }
  };
  paw(pose.left,-1);paw(pose.right,1);
  if(pose.held>2)text(c,std::to_string(pose.held)+" held",256,171,86,12,in.accent,true,s.font);
  if(pose.sleep)text(c,"z Z",260,58,65,18,0xffd4c8dc,true,s.font);
  if(linked&&!o.linked_live)text(c,"Linked overlay unavailable",20,305,320,10,0xffe0d6e7,false,s.font);
  cairo_restore(c);
}
void paint(Overlay& o){
  if(!o.surface || cairo_image_surface_get_width(o.surface)!=o.w || cairo_image_surface_get_height(o.surface)!=o.h){
    if(o.surface)cairo_surface_destroy(o.surface);
    o.surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,o.w,o.h);
  }
  if(cairo_surface_status(o.surface)!=CAIRO_STATUS_SUCCESS)return;
  auto* c=cairo_create(o.surface);auto& s=o.cfg;
  o.theme=resolve_theme(o,clock_ms());
  cairo_set_operator(c,CAIRO_OPERATOR_SOURCE);rgba(c,s.bg);cairo_paint(c);
  cairo_set_operator(c,CAIRO_OPERATOR_OVER);
  if(o.companion){companion_paint(c,o);cairo_destroy(c);cairo_surface_flush(o.surface);return;}
  if(s.show_keys)for(size_t i=0;i<s.bindings.size();++i){
    const auto slot=s.layout.slots[i];
    const double x=s.gap+slot.x*(s.width+s.gap);
    const double y=s.gap+slot.y*(s.height+s.trail+s.gap);
    const double w=slot.span*(s.width+s.gap)-s.gap;
    const double base=y+(s.trail_down?0:s.trail);
    const double trail_y=y+(s.trail_down?s.height:0);
    const auto accent=i<s.colors.size() && s.colors[i]?*s.colors[i]:o.theme.active;
    auto& k=o.model.keys[i];
    const auto motion=scale_animation(animation_state(k,o.model.now,s.animation_ms,s.animation),s.animation_strength/100.);
    if(s.trail>0&&motion.lane_alpha>0){
      cairo_save(c);cairo_rectangle(c,x,trail_y,w,s.trail);cairo_clip(c);
      const double edge=s.trail_down?trail_y:base;
      auto* glow=cairo_pattern_create_linear(0,edge,0,edge+(s.trail_down?s.trail:-s.trail));
      const double r=(accent&255)/255.,g=((accent>>8)&255)/255.,b=((accent>>16)&255)/255.;
      const double alpha=((accent>>24)&255)/255.*motion.lane_alpha;
      cairo_pattern_add_color_stop_rgba(glow,0,r,g,b,alpha);
      cairo_pattern_add_color_stop_rgba(glow,1,r,g,b,0);
      cairo_set_source(c,glow);cairo_paint(c);cairo_pattern_destroy(glow);cairo_restore(c);
    }
    if(s.trail>0&&s.trail_fx!="solid"){
      paint_trail_fx(c,s,k,i,o.model.now,x,s.trail_down?trail_y:base,w,accent);
    }else if(s.trail>0&&s.trail_strength>0){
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
        rgba(c,accent,opacity*s.trail_strength/100.);
        rounded(c,x+5,clipped_top,w-10,clipped_bottom-clipped_top,std::min(5,s.radius));cairo_fill(c);
      }
      cairo_restore(c);
    }
    const double strength=press_strength(k,o.model.now,s.release_ms);
    const auto color=mix_color(o.theme.idle,accent,strength);
    const auto& art=o.artwork[i];
    auto image=select_svg(art,k.down);
    const bool custom_image=bool(image);
    cairo_save(c);
    cairo_rectangle(c,x,base,w,s.height);cairo_clip(c);
    if(motion.scale!=1.||motion.stretch_x!=1.||motion.stretch_y!=1.||motion.rotation!=0.||motion.offset_y!=0.){
      cairo_translate(c,x+w/2,base+s.height/2+motion.offset_y*s.height);
      cairo_rotate(c,motion.rotation);
      cairo_scale(c,motion.scale*motion.stretch_x,motion.scale*motion.stretch_y);
      cairo_translate(c,-x-w/2,-base-s.height/2);
    }
    const double radius=s.style=="capsule"?std::min(w,static_cast<double>(s.height))/2:s.radius;
    if(custom_image && art.spec.replace){
      // The artwork is the complete keycap; preserve its transparent silhouette.
    }else if(s.style=="outline"){
      rgba(c,color,.25+.45*strength);rounded(c,x,base,w,s.height,radius);cairo_fill(c);
      rgba(c,mix_color(o.theme.ink,accent,strength),.6+.4*strength);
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
    if(custom_image){
      std::optional<uint32_t> tint;
      if(art.spec.tint){
        auto desired=mix_color(custom_image && art.spec.replace?s.ink:o.theme.ink,accent,strength);
        tint=art.spec.replace?desired:readable_icon_tint(desired,color);
      }
      if(art.spec.replace)draw_svg(c,image,x,base,w,s.height,tint);
      else{
        double ih=std::max(1.,double(art.height));
        double iy=base+(s.counts||art.spec.label?3:(s.height-ih)/2);
        draw_svg(c,image,x+6,iy,w-12,ih,tint);
      }
    }
    if(motion.flash_alpha>0||motion.lane_alpha>0){
      const double alpha=std::max(motion.flash_alpha,motion.lane_alpha);
      // A modest accent highlight, below text; do not wash out custom SVG replacements.
      if(!(custom_image&&art.spec.replace)){
        rgba(c,mix_color(accent,o.theme.ink,.35),alpha);
        rounded(c,x+2,base+2,w-4,s.height-4,std::max(0.,radius-2));cairo_fill(c);
      }
    }
    if(motion.ring_alpha>0.){
      const double limit=std::min(w,static_cast<double>(s.height));
      if(s.animation=="ripple"){
        const double inset=limit*.38*(1.-motion.ring_progress)+2;
        // A light inner edge keeps the pulse visible even while the key is filled.
        rgba(c,mix_color(accent,o.theme.ink,.65),motion.ring_alpha*.95);
        cairo_set_line_width(c,2.5);
        rounded(c,x+inset,base+inset,w-2*inset,s.height-2*inset,std::max(0.,radius-inset*.5));cairo_stroke(c);
      }else if(s.animation=="edge_pulse"){
        const double inset=2+(1-motion.ring_progress)*limit*.10;
        rgba(c,mix_color(accent,o.theme.ink,.60),motion.ring_alpha);
        cairo_set_line_width(c,2+3*(1-motion.ring_progress));
        rounded(c,x+inset,base+inset,w-2*inset,s.height-2*inset,std::max(0.,radius-inset));cairo_stroke(c);
      }else if(s.animation=="glow"){
        for(int j=0;j<4;++j){
          double inset=2+j*2;
          rgba(c,mix_color(accent,o.theme.ink,.35),motion.ring_alpha*(.5-j*.10));
          cairo_set_line_width(c,3.);
          rounded(c,x+inset,base+inset,w-2*inset,s.height-2*inset,std::max(0.,radius-inset));cairo_stroke(c);
        }
      }
    }
    auto label=(!custom_image||art.spec.label||s.counts)?key_label_theme(o,color,(custom_image&&art.spec.replace)||s.style=="outline"||s.style=="soft"):KeyLabelTheme{o.cfg.ink,{}};
    const int label_size=s.key_font_size?s.key_font_size:std::clamp(s.height/3,12,30);
    if(!custom_image || art.spec.label){
      const bool icon=custom_image && !art.spec.replace;
      const double ly=icon?(s.counts?s.height*.43:s.height*.64):(s.counts?s.height*.12:s.height*.30);
      const int size=icon?std::min(label_size,std::max(9,s.height/5)):label_size;
      text(c,s.bindings[i].label,x+4,base+ly,static_cast<int>(w)-8,size,label.ink,true,s.font,label.backing);
    }
    if(s.counts)text(c,std::to_string(k.count),x+4,base+(custom_image?s.height*.72:s.height*.62),static_cast<int>(w)-8,std::clamp(s.height/5,10,18),label.ink,false,s.font,label.backing);
    cairo_restore(c);
  }
  if(s.graph){panel_theme(c,o,0,o.key_area(),o.w,o.graph_area()-s.gap);paint_graph(c,o);}
  if(s.rhythm){panel_theme(c,o,0,o.key_area()+o.graph_area(),o.w,o.rhythm_area()-s.gap);paint_rhythm(c,o);}
  if(s.tosu||s.map_view)panel_theme(c,o,0,o.key_area()+o.graph_area()+o.rhythm_area(),o.w,o.tosu_area()+o.map_area()-s.gap);
  if(s.tosu||s.map_view)artwork_backdrop(c,o,0,o.key_area()+o.graph_area()+o.rhythm_area(),o.w,o.tosu_area()+o.map_area()-s.gap);
  if(s.tosu)paint_tosu(c,o);
  if(s.map_view)paint_map(c,o);
  if(s.tablet){panel_theme(c,o,0,o.key_area()+o.graph_area()+o.rhythm_area()+o.tosu_area()+o.map_area(),o.w,o.tablet_area()-s.gap);paint_tablet(c,o);}
  if(s.artwork_mode!="off")paint_now_playing(c,o);
  if(s.stats){
    panel_theme(c,o,0,o.h-64,o.w,64);
    artwork_backdrop(c,o,0,o.h-64,o.w,64);
    const double y=o.h-61;
    char avg[32];std::snprintf(avg,sizeof avg,"%.1f",o.model.average());
    const std::string values[]={std::to_string(o.model.kps()),std::to_string(o.model.peak),avg,std::to_string(o.model.total)};
    const char* labels[]={"KPS","PEAK","AVERAGE","TOTAL"};
    const int cell=o.w/4;
    for(int i=0;i<4;++i){
      text(c,values[i],i*cell+2,y,cell-4,19,o.theme.ink,true,s.font);
      text(c,labels[i],i*cell+2,y+24,cell-4,11,o.theme.ink,false,s.font);
    }
    if(o.keyboard_count() && !o.input.ready())text(c,"X11 input unavailable",4,y+43,o.w-8,12,o.theme.ink,false,s.font);
    else if(o.pad_count() && !o.pad.ready())text(c,"Controller js"+std::to_string(s.pad_index)+" unavailable",4,y+43,o.w-8,12,o.theme.ink,false,s.font);
    else if(s.layout.invalid)text(c,"Invalid positions; using automatic grid",4,y+43,o.w-8,12,o.theme.ink,false,s.font);
    else if(o.input.valid_count()+o.pad.valid_count()!=s.bindings.size())text(c,"Check input bindings in Properties",4,y+43,o.w-8,12,o.theme.ink,false,s.font);
  }
  cairo_destroy(c);cairo_surface_flush(o.surface);
}
void defaults(obs_data_t* d){
  obs_data_set_default_string(d,"keys","z:Z,x:X,Mouse1:M1,Mouse2:M2");
  obs_data_set_default_string(d,"preset","custom");obs_data_set_default_string(d,"companion_deck","keys");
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
  obs_data_set_default_string(d,"trail_fx","solid");obs_data_set_default_int(d,"trail_density",5);
  obs_data_set_default_int(d,"trail_strength",100);obs_data_set_default_int(d,"animation_strength",100);
  obs_data_set_default_int(d,"release_ms",0);
  obs_data_set_default_string(d,"animation","none");obs_data_set_default_int(d,"animation_ms",240);
  obs_data_set_default_int(d,"pad_index",0);obs_data_set_default_int(d,"pad_threshold",60);
  obs_data_set_default_bool(d,"rhythm",false);obs_data_set_default_bool(d,"rhythm_holds",false);
  obs_data_set_default_bool(d,"tablet",false);obs_data_set_default_string(d,"tablet_path","");obs_data_set_default_int(d,"tablet_height",110);
  obs_data_set_default_bool(d,"tosu",false);obs_data_set_default_int(d,"tosu_port",24050);
  obs_data_set_default_bool(d,"map_view",false);
  obs_data_set_default_string(d,"beatmap_artwork_mode","off");
  obs_data_set_default_bool(d,"beatmap_artwork_full_theme",false);
  obs_data_set_default_bool(d,"beatmap_artwork_palette",false);obs_data_set_default_bool(d,"beatmap_artwork_backdrop",false);
  obs_data_set_default_int(d,"beatmap_artwork_height",112);obs_data_set_default_int(d,"beatmap_artwork_strength",70);
  obs_data_set_default_string(d,"telemetry_provider","tosu");obs_data_set_default_int(d,"sc_port",20727);
  obs_data_set_default_int(d,"rhythm_seconds",4);obs_data_set_default_int(d,"rhythm_row",14);
  obs_data_set_default_int(d,"reference_bpm",0);obs_data_set_default_int(d,"subdivision",2);
}
void update(void* data,obs_data_t* d){
  auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);
  auto integer=[&](const char* k,int lo,int hi){return static_cast<int>(std::clamp(obs_data_get_int(d,k),static_cast<long long>(lo),static_cast<long long>(hi)));};
  Settings n;
  if(o.companion){
    n.companion_link=obs_data_get_string(d,"companion_link");
    if(n.companion_link.size()>80)n.companion_link="invalid";
    n.companion_scale=integer("companion_scale",50,200);
    n.companion_coat=static_cast<uint32_t>(obs_data_get_int(d,"companion_coat"));
    n.companion_eyes=static_cast<uint32_t>(obs_data_get_int(d,"companion_eyes"));
    n.companion_labels=obs_data_get_bool(d,"companion_labels");
    n.companion_sleep=obs_data_get_bool(d,"companion_sleep");
    n.character_preset=obs_data_get_string(d,"character_preset");
    n.character_seed=obs_data_get_string(d,"character_seed");if(n.character_seed.size()>128)n.character_seed.resize(128);
    n.character_marking=obs_data_get_string(d,"character_marking");
    n.character_accessory=obs_data_get_string(d,"character_accessory");
    n.character_override=obs_data_get_bool(d,"character_override");
    n.character=make_character(n.character_preset,n.character_seed,n.character_override,n.companion_coat,n.companion_eyes,n.character_marking,n.character_accessory);
  }
  n.companion_deck=obs_data_get_string(d,"companion_deck");
  if(n.companion_deck!="drums"&&n.companion_deck!="arcade"&&n.companion_deck!="guitar")n.companion_deck="keys";
  n.bindings=parse_bindings(obs_data_get_string(d,"keys"));
  n.art_specs=read_svg_settings(d,n.bindings);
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
  n.trail_fx=obs_data_get_string(d,"trail_fx");if(!valid_trail_fx(n.trail_fx))n.trail_fx="solid";
  n.trail_strength=integer("trail_strength",0,100);n.trail_density=integer("trail_density",1,8);
  n.animation_strength=integer("animation_strength",0,100);
  n.trail_fade=obs_data_get_bool(d,"trail_fade");n.release_ms=integer("release_ms",0,500);
  n.animation=obs_data_get_string(d,"animation");n.animation_ms=integer("animation_ms",80,650);
  n.graph=obs_data_get_bool(d,"graph");n.graph_height=integer("graph_height",24,180);
  n.graph_seconds=integer("graph_seconds",2,30);n.graph_color=static_cast<uint32_t>(obs_data_get_int(d,"graph_color"));
  n.pad_index=integer("pad_index",0,15);n.pad_threshold=integer("pad_threshold",20,95);
  n.tablet=obs_data_get_bool(d,"tablet");n.tablet_path=obs_data_get_string(d,"tablet_path");n.tablet_height=integer("tablet_height",60,220);
  n.map_view=obs_data_get_bool(d,"map_view");
  n.artwork_mode=obs_data_get_string(d,"beatmap_artwork_mode");
  if(n.artwork_mode!="card"&&n.artwork_mode!="image")n.artwork_mode="off";
  n.artwork_full_theme=obs_data_get_bool(d,"beatmap_artwork_full_theme");
  n.artwork_palette=obs_data_get_bool(d,"beatmap_artwork_palette");
  n.artwork_backdrop=obs_data_get_bool(d,"beatmap_artwork_backdrop");
  n.artwork_height=integer("beatmap_artwork_height",80,360);
  n.artwork_strength=integer("beatmap_artwork_strength",0,100);
  n.tosu=obs_data_get_bool(d,"tosu");n.tosu_port=integer("tosu_port",1,65535);
  n.sc_port=integer("sc_port",1,65535);
  n.telemetry_provider=std::string(obs_data_get_string(d,"telemetry_provider"))=="sc"?TelemetryProvider::StreamCompanion:TelemetryProvider::Tosu;
  n.rhythm=obs_data_get_bool(d,"rhythm");n.rhythm_holds=obs_data_get_bool(d,"rhythm_holds");n.rhythm_seconds=integer("rhythm_seconds",2,12);
  n.rhythm_row=integer("rhythm_row",10,24);
  n.reference_bpm=integer("reference_bpm",0,400);if(n.reference_bpm>0)n.reference_bpm=std::max(30,n.reference_bpm);
  n.subdivision=integer("subdivision",1,8);
  if(o.companion){
    // Companion is a separate character surface, not a duplicate stats panel.
    n.stats=n.graph=n.rhythm=n.tablet=n.tosu=n.map_view=false;
    n.artwork_mode="off";n.artwork_backdrop=false;
    if(!n.companion_link.empty()){n.artwork_palette=n.artwork_full_theme=false;}
    if(n.companion_link!=o.cfg.companion_link){
      o.input.close();o.pad.close();o.linked_feed.reset();o.linked_state={};o.linked_live=false;
      o.model=Model(n.bindings.size());o.next_retry=o.next_pad_retry=0;o.companion_since=clock_ms();
    }
  }
  bool bindings_changed=n.bindings.size()!=o.cfg.bindings.size();
  if(!bindings_changed)for(size_t i=0;i<n.bindings.size();++i)
    if(lower(n.bindings[i].name)!=lower(o.cfg.bindings[i].name)){bindings_changed=true;break;}
  bool pad_changed=n.pad_index!=o.cfg.pad_index || n.pad_threshold!=o.cfg.pad_threshold;
  if(pad_changed && !bindings_changed){
    o.release_pad(clock_ms());o.pad.close();o.next_pad_retry=0;
  }
  if(n.tablet!=o.cfg.tablet || n.tablet_path!=o.cfg.tablet_path){o.tablet.close();o.next_tablet_retry=0;}
  if(!n.needs_art()||n.telemetry_port()!=o.cfg.telemetry_port()||n.telemetry_provider!=o.cfg.telemetry_provider)o.clear_beatmap_art();
  if(n.map_view!=o.cfg.map_view || n.needs_telemetry()!=o.cfg.needs_telemetry() || n.telemetry_port()!=o.cfg.telemetry_port() || n.telemetry_provider!=o.cfg.telemetry_provider){
    o.telemetry.reset();o.tosu_poller.configure(n.needs_telemetry() && o.visible,n.telemetry_port(),n.telemetry_provider,n.map_view);
  }
  o.cfg=std::move(n);
  if(bindings_changed){
    o.input.close();o.pad.close();o.model=Model(o.cfg.bindings.size());o.next_retry=o.next_pad_retry=0;
    if(o.feed&&o.feed_published){std::lock_guard lock(o.feed->mutex);o.feed->live=false;o.feed->state={};o.feed_published=false;}
  }
  o.dimensions();if(o.companion)o.dirty=true;else o.prepare_art();
}
void reset_hotkey(void* data,obs_hotkey_id,obs_hotkey_t*,bool pressed){if(pressed)static_cast<Overlay*>(data)->reset();}
void* create(obs_data_t* d,obs_source_t* source){
  auto* o=new Overlay(source);update(o,d);
  o->reset_hotkey=obs_hotkey_register_source(source,"jkps.reset","Reset JKPS statistics",reset_hotkey,o);
  return o;
}
void* create_companion(obs_data_t* d,obs_source_t* source){
  auto* o=new Overlay(source,true);update(o,d);return o;
}
void companion_defaults(obs_data_t* d){
  defaults(d);obs_data_set_default_string(d,"companion_deck","keys");
  obs_data_set_default_string(d,"companion_link","");
  obs_data_set_default_int(d,"companion_scale",100);
  obs_data_set_default_int(d,"companion_coat",0xff39323a);
  obs_data_set_default_int(d,"companion_eyes",0xffa9e7b5);
  obs_data_set_default_bool(d,"companion_labels",true);obs_data_set_default_bool(d,"companion_sleep",true);
  obs_data_set_default_string(d,"character_preset","classic");
  obs_data_set_default_string(d,"character_seed","1");
  obs_data_set_default_string(d,"character_marking","auto");
  obs_data_set_default_string(d,"character_accessory","auto");
  obs_data_set_default_bool(d,"character_override",false);
}
void destroy(void* data){delete static_cast<Overlay*>(data);}
bool reset_button(obs_properties_t*,obs_property_t*,void* data){if(data)static_cast<Overlay*>(data)->reset();return false;}
bool reload_art_button(obs_properties_t*,obs_property_t*,void* data){
  if(data){auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);o.prepare_art(true);}
  return false;
}
bool import_skin_button(obs_properties_t*,obs_property_t*,void* data){
  if(!data)return false;
  auto* path=obs_module_config_path("skin-assets");
  bool result=jkps::skin_dialog(static_cast<Overlay*>(data)->source,true,path);
  bfree(path);return result;
}
bool export_skin_button(obs_properties_t*,obs_property_t*,void* data){
  return data && jkps::skin_dialog(static_cast<Overlay*>(data)->source,false,nullptr);
}
bool layout_button(obs_properties_t*,obs_property_t*,void* data){
  return data && jkps::edit_source_layout(static_cast<Overlay*>(data)->source);
}
bool preset_changed(obs_properties_t*,obs_property_t*,obs_data_t* d){
  const std::string preset=obs_data_get_string(d,"preset");
  if(const auto* game=find_game_preset(preset)){
    obs_data_set_string(d,"companion_deck",preset=="clone_hero"?"guitar":
      (preset=="usc"||preset=="iidx"||preset=="popn"||preset.rfind("pump_",0)==0||preset.rfind("dance_",0)==0)?"arcade":"keys");
    obs_data_set_string(d,"keys",game->keys);obs_data_set_string(d,"positions",game->positions);
    obs_data_set_int(d,"columns",game->columns);obs_data_set_string(d,"key_colors",game->colors);
    obs_data_set_int(d,"key_width",game->width);obs_data_set_int(d,"key_height",game->height);
    obs_data_set_int(d,"gap",8);obs_data_set_int(d,"radius",18);obs_data_set_int(d,"key_font_size",13);
    obs_data_set_int(d,"trail_height",game->trail);obs_data_set_int(d,"trail_ms",750);
    obs_data_set_string(d,"trail_direction","up");obs_data_set_bool(d,"trail_fade",true);
    obs_data_set_string(d,"style",game->style);obs_data_set_string(d,"animation",game->animation);
    obs_data_set_string(d,"trail_fx",game->trail_fx);obs_data_set_int(d,"trail_density",5);
    obs_data_set_int(d,"trail_strength",100);obs_data_set_int(d,"animation_strength",100);
    obs_data_set_int(d,"animation_ms",160);obs_data_set_int(d,"release_ms",90);
    obs_data_set_bool(d,"show_keys",true);obs_data_set_bool(d,"counts",game->counts);
    obs_data_set_bool(d,"graph",game->graph);obs_data_set_bool(d,"stats",game->graph);
    obs_data_set_bool(d,"rhythm",true);obs_data_set_bool(d,"rhythm_holds",game->holds);
    obs_data_set_int(d,"rhythm_seconds",game->history);obs_data_set_int(d,"rhythm_row",14);
    obs_data_set_int(d,"reference_bpm",0);
    obs_data_set_int(d,"idle",0xff302b2b);obs_data_set_int(d,"active",0xffbd9769);
    obs_data_set_int(d,"ink",0xfff6f6f6);obs_data_set_int(d,"graph_color",0xffbd9769);
    obs_data_set_string(d,"preset","custom");
    return true;
  }
  const char* keys=nullptr;const char* positions="";int columns=4;
  const bool taiko=preset=="taiko"||preset=="taiko_fj";
  const bool catch_mode=preset=="catch"||preset=="catch_zx";
  if(taiko){
    keys=preset=="taiko"?"z:KAT L,x:DON L,c:DON R,v:KAT R":"d:KAT L,f:DON L,j:DON R,k:KAT R";
  }else if(catch_mode){
    keys=preset=="catch"?"Left:←,Right:→,Shift:DASH":"z:←,x:→,Shift:DASH";
    positions="0:0,3:0,1:0:2";columns=4;
  }else if(preset=="osu"){keys="z:Z,x:X,Mouse1:M1,Mouse2:M2";}
  else if(preset=="pad"){keys="Pad0:B0,Pad1:B1,Pad2:B2,Pad3:B3,Pad4:B4,Pad5:B5,Pad6:B6,Pad7:B7";}
  else if(preset=="pad_axis"){keys="PadAxis0-:←,PadAxis0+:→,PadAxis1-:↑,PadAxis1+:↓,Pad0:B0,Pad1:B1,Pad2:B2,Pad3:B3";positions="0:1,2:1,1:0,1:2,4:2,5:1,3:1,4:0";columns=6;}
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
  obs_data_set_bool(d,"rhythm_holds",catch_mode);
  obs_data_set_string(d,"companion_deck",taiko?"drums":"keys");
  if(taiko||catch_mode){
    // These are complete mode-oriented starting layouts, not game configuration.
    obs_data_set_bool(d,"show_keys",true);
    obs_data_set_bool(d,"rhythm",true);
    obs_data_set_int(d,"rhythm_seconds",taiko?4:6);
    obs_data_set_int(d,"rhythm_row",16);
    obs_data_set_int(d,"reference_bpm",0);
    obs_data_set_int(d,"key_width",taiko?78:70);
    obs_data_set_int(d,"key_height",taiko?78:56);
    obs_data_set_int(d,"key_font_size",taiko?14:16);
    obs_data_set_int(d,"gap",8);
    obs_data_set_int(d,"radius",taiko?32:18);
    obs_data_set_string(d,"style",taiko?"capsule":"soft");
    obs_data_set_string(d,"animation",taiko?"punch":"bounce");
    obs_data_set_string(d,"trail_fx",taiko?"sparks":"ribbon");
    obs_data_set_int(d,"trail_strength",100);obs_data_set_int(d,"trail_density",5);
    obs_data_set_int(d,"animation_strength",100);
    obs_data_set_int(d,"animation_ms",taiko?160:140);
    obs_data_set_int(d,"release_ms",taiko?70:100);
    obs_data_set_int(d,"trail_height",taiko?80:48);
    obs_data_set_int(d,"trail_ms",taiko?600:750);
    obs_data_set_string(d,"trail_direction","up");
    obs_data_set_bool(d,"trail_fade",true);
    obs_data_set_bool(d,"counts",taiko);
    obs_data_set_bool(d,"graph",taiko);
    obs_data_set_bool(d,"stats",taiko);
    obs_data_set_int(d,"idle",taiko?0xff322a28:0xff302b25);
    obs_data_set_int(d,"active",taiko?0xff6450ee:0xff81c98a);
    obs_data_set_int(d,"graph_color",taiko?0xff6450ee:0xff81c98a);
    obs_data_set_int(d,"ink",0xfff5f5f5);
    obs_data_set_string(d,"key_colors",taiko?"#3285CE,#E34C46,#E34C46,#3285CE":"#327AB5,#327AB5,#D39137");
  }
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
  obs_property_list_add_string(preset,"osu!taiko · Z X C V","taiko");
  obs_property_list_add_string(preset,"osu!taiko · D F J K","taiko_fj");
  obs_property_list_add_string(preset,"osu!catch · arrows + Shift","catch");
  obs_property_list_add_string(preset,"osu!catch · Z X + Shift","catch_zx");
  obs_property_list_add_string(preset,"osu!mania 4K","mania4");
  obs_property_list_add_string(preset,"osu!mania 6K","mania6");
  obs_property_list_add_string(preset,"osu!mania 7K","mania7");
  obs_property_list_add_string(preset,"osu!mania 9K","mania9");
  for(const auto& game:game_presets)obs_property_list_add_string(preset,game.name,game.id);
  obs_property_list_add_string(preset,"Numpad","numpad");
  obs_property_list_add_string(preset,"StepMania / DDR","dance");
  obs_property_list_add_string(preset,"WASD + mouse","wasd");
  obs_property_list_add_string(preset,"Controller buttons 0–7","pad");
  obs_property_list_add_string(preset,"Controller axes + buttons","pad_axis");
  obs_property_set_modified_callback(preset,preset_changed);
  obs_properties_add_button2(p,"visual_layout","Edit visual layout…",layout_button,data);
  obs_properties_add_button2(p,"reload_svg","Reload SVG artwork",reload_art_button,data);
  obs_properties_add_path(p,"skin_import_path","Skin to import",OBS_PATH_FILE,"JKPS skins (*.jkps-skin);;JSON (*.json)",nullptr);
  obs_properties_add_button2(p,"import_skin","Import selected skin",import_skin_button,data);
  obs_properties_add_path(p,"skin_export_path","Skin export destination",OBS_PATH_FILE_SAVE,"JKPS skins (*.jkps-skin)",nullptr);
  obs_properties_add_button2(p,"export_skin","Export skin to selected file",export_skin_button,data);
  auto* keys=obs_properties_add_text(p,"keys","Inputs (comma-separated, input:label)",OBS_TEXT_DEFAULT);
  obs_property_set_long_description(keys,"Keyboard and mouse names, Pad0 for controller button 0, PadAxis0+ or PadAxis0- for an axis direction. Controller mappings vary by device.");
  auto* device=obs_properties_add_int(p,"pad_index","Controller device index (jsN)",0,15,1);
  obs_property_set_long_description(device,"Only opened when Pad bindings are configured. Requires read access to /dev/input/jsN.");
  obs_properties_add_int_slider(p,"pad_threshold","Controller axis press threshold (%)",20,95,1);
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
  auto* trail_fx=obs_properties_add_list(p,"trail_fx","Trail effect",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(trail_fx,"Solid (classic)","solid");
  obs_property_list_add_string(trail_fx,"Off (keep space)","off");
  obs_property_list_add_string(trail_fx,"Ghost echoes","ghost");
  obs_property_list_add_string(trail_fx,"Smear","smear");
  obs_property_list_add_string(trail_fx,"Ribbon","ribbon");
  obs_property_list_add_string(trail_fx,"Segmented sustain","segmented");
  obs_property_list_add_string(trail_fx,"Sparks","sparks");
  obs_property_list_add_string(trail_fx,"Particle burst","particles");
  obs_property_list_add_string(trail_fx,"Wave","wave");
  obs_property_list_add_string(trail_fx,"Glow wake","glow");
  obs_property_list_add_string(trail_fx,"Inertia / reverb","inertia");
  obs_property_list_add_string(trail_fx,"Timed echoes","echo");
  obs_property_list_add_string(trail_fx,"Fuzz / glitch","fuzz");
  obs_property_list_add_string(trail_fx,"Tremolo bands","tremolo");
  obs_properties_add_int_slider(p,"trail_strength","Trail opacity (%)",0,100,5);
  auto* density=obs_properties_add_int_slider(p,"trail_density","Trail detail / particle count",1,8,1);
  obs_property_set_long_description(density,"Controls ghost echoes, segmented detail, wave resolution and particles per press.");
  obs_properties_add_int_slider(p,"release_ms","Release fade (ms)",0,500,10);
  auto* motion=obs_properties_add_list(p,"animation","Press animation",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(motion,"None (classic)","none");
  obs_property_list_add_string(motion,"Compression","compress");
  obs_property_list_add_string(motion,"Spring","spring");
  obs_property_list_add_string(motion,"Ripple","ripple");
  obs_property_list_add_string(motion,"Inner glow","glow");
  obs_property_list_add_string(motion,"Pop","pop");
  obs_property_list_add_string(motion,"Punch / squash","punch");
  obs_property_list_add_string(motion,"Bounce","bounce");
  obs_property_list_add_string(motion,"Wobble","wobble");
  obs_property_list_add_string(motion,"Flash fill","flash");
  obs_property_list_add_string(motion,"Edge pulse","edge_pulse");
  obs_property_list_add_string(motion,"Lane pulse","lane_strobe");
  obs_properties_add_int_slider(p,"animation_ms","Animation duration (ms)",80,650,10);
  obs_properties_add_int_slider(p,"animation_strength","Motion intensity (%)",0,100,5);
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
  obs_properties_add_bool(p,"rhythm","Show rhythm timeline");
  obs_properties_add_bool(p,"rhythm_holds","Timeline shows held durations instead of tap marks");
  obs_properties_add_int_slider(p,"rhythm_seconds","Timeline history (seconds)",2,12,1);
  obs_properties_add_int_slider(p,"rhythm_row","Timeline lane height",10,24,1);
  auto* bpm=obs_properties_add_int(p,"reference_bpm","Reference BPM (0 = off)",0,400,1);
  obs_property_set_long_description(bpm,"Optional visual grid anchored to the first recorded tap after reset. Not synchronized to game audio; offsets are not game judgments. Nonzero values below 30 are treated as 30 BPM.");
  auto* subdivisions=obs_properties_add_list(p,"subdivision","Grid subdivisions per beat",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_INT);
  for(int n:{1,2,3,4,6,8})obs_property_list_add_int(subdivisions,std::to_string(n).c_str(),n);
  obs_properties_add_bool(p,"tablet","Show tablet position and pressure");
  auto* tablet=obs_properties_add_path(p,"tablet_path","Tablet evdev device",OBS_PATH_FILE,"Input event devices (*)","/dev/input/");
  obs_property_set_long_description(tablet,"Choose a pressure-capable pen event device under /dev/input. Read only, no grabs or driver changes. OpenTabletDriver must expose a pen device (e.g. Linux Artist Mode).");
  obs_properties_add_int_slider(p,"tablet_height","Tablet panel height",60,220,5);
  auto* tosu=obs_properties_add_bool(p,"tosu","Show osu! telemetry");
  obs_property_set_long_description(tosu,"Optional read-only local API. Requires the selected telemetry provider running separately. Does not modify osu!.");
  auto* provider=obs_properties_add_list(p,"telemetry_provider","Telemetry provider",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(provider,"tosu (HTTP v2)","tosu");
  obs_property_list_add_string(provider,"StreamCompanion (WebSocket tokens)","sc");
  obs_properties_add_int(p,"tosu_port","tosu localhost port",1,65535,1);
  obs_properties_add_int(p,"sc_port","StreamCompanion localhost port",1,65535,1);
  auto* map_view=obs_properties_add_bool(p,"map_view","Show beatmap difficulty and timing");
  obs_property_set_long_description(map_view,"Relative strain curve and playback cursor from the selected provider; StreamCompanion also supplies beat timing points. Uses reported chart time, not audio synchronization or local input judgments.");
  auto* artwork_mode=obs_properties_add_list(p,"beatmap_artwork_mode","Beatmap artwork panel",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(artwork_mode,"Off","off");
  obs_property_list_add_string(artwork_mode,"Now playing card","card");
  obs_property_list_add_string(artwork_mode,"Artwork only","image");
  obs_properties_add_int_slider(p,"beatmap_artwork_height","Artwork panel height",80,360,4);
  auto* full_theme=obs_properties_add_bool(p,"beatmap_artwork_full_theme","Adaptive artwork theme");
  obs_property_set_long_description(full_theme,"Opt-in coordinated artwork surfaces, accents, highlights and contrast-aware key labels. Explicit per-key colors remain unchanged; the full theme takes priority over accent-only mode.");
  obs_properties_add_bool(p,"beatmap_artwork_palette","Use artwork accent colors");
  obs_properties_add_int_slider(p,"beatmap_artwork_strength","Artwork accent strength",0,100,5);
  obs_properties_add_bool(p,"beatmap_artwork_backdrop","Blurred artwork behind statistics and map panels");
  obs_properties_add_button2(p,"reset","Reset statistics",reset_button,data);
  return p;
}
obs_properties_t* companion_props(void* data){
  auto* p=obs_properties_create();
  auto* link=obs_properties_add_list(p,"companion_link","Follow JKPS Overlay",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(link,"Independent inputs","");
  obs_enum_sources([](void* param,obs_source_t* source){
    const char* type=obs_source_get_id(source);
    if(type&&std::strcmp(type,"jkps.key-overlay")==0){
      const char* id=obs_source_get_uuid(source);
      if(id&&*id)obs_property_list_add_string(static_cast<obs_property_t*>(param),obs_source_get_name(source),id);
    }return true;
  },link);
  obs_property_set_long_description(link,"Follow a visible regular JKPS Overlay's layout, held inputs, timestamps and artwork accent; no separate input capture or telemetry in linked mode.");
  if(data){
    auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);
    if(!o.cfg.companion_link.empty()){
      bool present=false;
      for(size_t i=0;i<obs_property_list_item_count(link);++i)
        if(o.cfg.companion_link==obs_property_list_item_string(link,i))present=true;
      if(!present)obs_property_list_add_string(link,"Unavailable linked overlay",o.cfg.companion_link.c_str());
    }
  }
  auto* preset=obs_properties_add_list(p,"preset","Load independent key layout",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(preset,"Custom / current","custom");
  obs_property_list_add_string(preset,"osu! standard","osu");
  obs_property_list_add_string(preset,"osu!taiko","taiko");
  obs_property_list_add_string(preset,"osu!catch","catch");
  obs_property_list_add_string(preset,"osu!mania 4K","mania4");
  obs_property_list_add_string(preset,"osu!mania 7K","mania7");
  for(const auto& game:game_presets)obs_property_list_add_string(preset,game.name,game.id);
  obs_property_set_modified_callback(preset,preset_changed);
  obs_properties_add_text(p,"keys","Independent inputs",OBS_TEXT_DEFAULT);
  obs_properties_add_int(p,"columns","Automatic columns",1,16,1);
  obs_properties_add_text(p,"positions","Custom positions",OBS_TEXT_DEFAULT);
  obs_properties_add_text(p,"key_colors","Per-input colors",OBS_TEXT_DEFAULT);
  obs_properties_add_int(p,"pad_index","Controller device index (jsN)",0,15,1);
  obs_properties_add_int_slider(p,"pad_threshold","Controller axis threshold (%)",20,95,1);
  auto* deck=obs_properties_add_list(p,"companion_deck","Independent controller style",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(deck,"Keyboard","keys");obs_property_list_add_string(deck,"Drum pads","drums");
  obs_property_list_add_string(deck,"Arcade deck","arcade");obs_property_list_add_string(deck,"Guitar deck","guitar");
  auto* character=obs_properties_add_list(p,"character_preset","Character",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  for(const auto& item:character_presets)obs_property_list_add_string(character,item.name,item.id);
  obs_property_list_add_string(character,"Seeded character creator","seeded");
  auto* seed=obs_properties_add_text(p,"character_seed","Character seed (name or number)",OBS_TEXT_DEFAULT);
  obs_property_set_long_description(seed,"Seeded creator: the same first 128 UTF-8 bytes reproduce the same v1 character. Try another name or number for a different mascot.");
  auto* marking=obs_properties_add_list(p,"character_marking","Markings",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(marking,"Automatic / preset","auto");obs_property_list_add_string(marking,"None","none");
  obs_property_list_add_string(marking,"Blaze","blaze");obs_property_list_add_string(marking,"Spots","spots");obs_property_list_add_string(marking,"Stripes","stripes");
  auto* accessory=obs_properties_add_list(p,"character_accessory","Accessory",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(accessory,"Automatic / preset","auto");obs_property_list_add_string(accessory,"None","none");
  obs_property_list_add_string(accessory,"Bow","bow");obs_property_list_add_string(accessory,"Headphones","headphones");obs_property_list_add_string(accessory,"Antenna","antenna");
  obs_properties_add_bool(p,"character_override","Override preset coat and eye colors");
  obs_properties_add_color(p,"companion_coat","Coat color (classic or override)");
  obs_properties_add_color(p,"companion_eyes","Eye color (classic or override)");obs_properties_add_color(p,"active","Input accent");
  obs_properties_add_int_slider(p,"companion_scale","Render size (%)",50,200,25);
  obs_properties_add_bool(p,"companion_labels","Show key labels");
  obs_properties_add_bool(p,"companion_sleep","Sleep when idle");
  obs_properties_add_bool(p,"beatmap_artwork_palette","Use artwork accent (independent)");
  obs_properties_add_int_slider(p,"beatmap_artwork_strength","Artwork accent strength",0,100,5);
  auto* provider=obs_properties_add_list(p,"telemetry_provider","Artwork provider",OBS_COMBO_TYPE_LIST,OBS_COMBO_FORMAT_STRING);
  obs_property_list_add_string(provider,"tosu","tosu");obs_property_list_add_string(provider,"StreamCompanion","sc");
  obs_properties_add_int(p,"tosu_port","tosu localhost port",1,65535,1);
  obs_properties_add_int(p,"sc_port","StreamCompanion localhost port",1,65535,1);
  return p;
}
void tick(void* data,float){
  auto& o=*static_cast<Overlay*>(data);std::lock_guard lock(o.mutex);
  jkps::Time now=clock_ms();bool showing=obs_source_showing(o.source);
  if(!showing){
    if(o.visible){o.unregister_feed();o.linked_feed.reset();o.linked_state={};o.linked_live=false;o.tosu_poller.configure(false,o.cfg.telemetry_port(),o.cfg.telemetry_provider,o.cfg.map_view);o.telemetry.reset();o.clear_beatmap_art();o.tablet.close();o.input.close();o.pad.close();o.model.release_all(now);o.visible=false;o.dirty=true;}
    return;
  }
  if(!o.visible){o.visible=true;o.companion_since=now;o.register_feed();o.next_retry=o.next_pad_retry=o.next_tablet_retry=0;o.tosu_poller.configure(o.cfg.needs_telemetry(),o.cfg.telemetry_port(),o.cfg.telemetry_provider,o.cfg.map_view);}
  if(o.companion&&!o.cfg.companion_link.empty()){
    o.linked_feed=lookup_feed(o.cfg.companion_link);
    const bool previously_live=o.linked_live;
    const auto previous_activity=o.linked_state.last_activity;
    o.linked_live=false;
    if(o.linked_feed){
      std::lock_guard lock(o.linked_feed->mutex);
      if(o.linked_feed->live){o.linked_state=o.linked_feed->state;o.linked_live=true;}
    }
    if(!o.linked_live)o.linked_state={};
    o.model.advance(now,o.cfg.duration);
    auto pose=companion_pose(o.linked_state,now,o.companion_since);
    if(previously_live!=o.linked_live||previous_activity!=o.linked_state.last_activity||now-o.last_draw>=(pose.energy>0?33:100))o.dirty=true;
    return;
  }
  if(o.cfg.tablet){
    if(!o.tablet.ready() && !o.cfg.tablet_path.empty() && now>=o.next_tablet_retry){
      if(o.tablet.open(o.cfg.tablet_path))o.dirty=true;
      o.next_tablet_retry=now+3000;
    }
    if(o.tablet.collect())o.dirty=true;
  }
  if(o.cfg.needs_telemetry()){
    auto next=o.tosu_poller.snapshot();
    if(next!=o.telemetry){o.telemetry=std::move(next);o.dirty=true;}
  }
  if(o.cfg.needs_art()){
    ArtRequest request{o.cfg.telemetry_provider,o.cfg.telemetry_port(),o.telemetry?o.telemetry->art_key:std::string{}};
    if(request!=o.art_request){
      o.art_request=std::move(request);o.art_worker.configure(o.art_request);
      o.beatmap_art.reset();o.art_started=-1;o.dirty=true;
    }
    auto art=o.art_worker.snapshot();
    if(art!=o.beatmap_art){o.beatmap_art=std::move(art);o.art_started=now;o.dirty=true;}
    if(o.beatmap_art&&o.last_draw<o.art_started+400&&now-o.last_draw>=33)o.dirty=true;
  }
  if(o.keyboard_count() && !o.input.ready() && now>=o.next_retry)o.connect(now);
  if(o.pad_count() && !o.pad.ready() && now>=o.next_pad_retry)o.connect_pad(now);
  const auto before=o.model.total;const auto before_kps=o.model.kps();
  bool trail_enabled=o.cfg.show_keys&&o.cfg.trail>0&&o.cfg.trail_fx!="off"&&o.cfg.trail_strength>0;
  auto moving_trails=[&]{
    return trail_enabled&&std::any_of(o.model.keys.begin(),o.model.keys.end(),[&](auto& k){
      return std::any_of(k.trails.begin(),k.trails.end(),[&](auto& trail){
        return trail_redraw_needed(trail,o.drawn_model_time,o.cfg.duration,o.cfg.trail_fx);
      });
    });
  };
  bool was_animated=moving_trails();
  auto events=o.input.collect(now);
  auto pad_events=o.pad.collect(now);
  events.insert(events.end(),pad_events.events.begin(),pad_events.events.end());
  apply_events(o.model,events);
  if(pad_events.disconnected){o.next_pad_retry=now+5000;o.dirty=true;}
  bool changed=!events.empty();o.model.advance(now,o.cfg.duration);
  if(o.companion){
    const bool active=std::any_of(o.model.keys.begin(),o.model.keys.end(),[&](auto& k){return k.down||(k.pressed_at>=0&&now-k.pressed_at<240);});
    if(changed||now-o.last_draw>=(active?33:100))o.dirty=true;
    return;
  }
  publish_feed(o,now);
  // Release transitions also need a repaint even when the total is unchanged.
  bool animation=moving_trails();
  bool fading=o.cfg.show_keys && o.cfg.release_ms>0 && std::any_of(o.model.keys.begin(),o.model.keys.end(),[&](auto& k){
    return !k.down && k.released_at>=0 && o.drawn_model_time<k.released_at+o.cfg.release_ms;
  });
  bool graph_moving=o.cfg.graph && o.model.last_press>=0 && o.last_draw/100!=now/100 &&
    o.last_draw<=o.model.last_press+o.cfg.graph_seconds*1000+1100;
  bool rhythm_moving=o.cfg.rhythm && now-o.last_draw>=33 &&
    (o.cfg.rhythm_holds?
      (std::any_of(o.model.keys.begin(),o.model.keys.end(),[](auto& k){return k.down;})||
       (o.model.last_hold_edge>=0&&o.last_draw<=o.model.last_hold_edge+o.cfg.rhythm_seconds*1000+100)):
      (o.model.rhythm.last>=0&&(o.last_draw<=o.model.rhythm.last+o.cfg.rhythm_seconds*1000+100 ||
       (o.cfg.reference_bpm>0 && o.model.rhythm.anchor>=0))));
  bool key_motion=o.cfg.show_keys && o.cfg.animation_strength>0 && o.cfg.animation!="none" &&
    std::any_of(o.model.keys.begin(),o.model.keys.end(),[&](const auto& k){
      auto edge=press_pulse_animation(o.cfg.animation)?k.pressed_at:std::max(k.pressed_at,k.released_at);
      return edge>=0 && o.drawn_model_time<edge+o.cfg.animation_ms;
    });
  if(changed || before!=o.model.total || before_kps!=o.model.kps() || fading || graph_moving || rhythm_moving || key_motion ||
     (trail_enabled && (was_animated || animation)) ||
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
    o.dirty=false;o.last_draw=clock_ms();o.drawn_model_time=o.model.now;o.drawn_average=static_cast<int64_t>(o.model.average()*10+.5);
  }
  auto* effect=obs_get_base_effect(OBS_EFFECT_DEFAULT);
  gs_effect_set_texture(gs_effect_get_param_by_name(effect,"image"),o.texture);
  gs_blend_state_push();gs_blend_function(GS_BLEND_ONE,GS_BLEND_INVSRCALPHA);
  while(gs_effect_loop(effect,"Draw"))gs_draw_sprite(o.texture,0,o.w,o.h);
  gs_blend_state_pop();
}
const char* name(void*){return "JKPS Overlay";}
const char* companion_name(void*){return "JKPS Companion";}
}
bool obs_module_load(void){
  static obs_source_info info{};
  info.id="jkps.key-overlay";info.type=OBS_SOURCE_TYPE_INPUT;
  info.output_flags=OBS_SOURCE_VIDEO|OBS_SOURCE_CUSTOM_DRAW;
  info.get_name=name;info.create=create;info.destroy=destroy;info.update=update;
  info.get_defaults=defaults;info.get_properties=props;info.get_width=width;info.get_height=height;
  info.video_tick=tick;info.video_render=render;
  obs_register_source(&info);
  static obs_source_info companion_info{};
  companion_info=info;companion_info.id="jkps.companion";companion_info.get_name=companion_name;
  companion_info.create=create_companion;companion_info.get_defaults=companion_defaults;
  companion_info.get_properties=companion_props;
  obs_register_source(&companion_info);return true;
}

void obs_module_post_load(void){jkps::director_start();}
void obs_module_unload(void){jkps::director_stop();}
