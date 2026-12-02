#pragma once
#include "overlay_model.hpp"
#include <cmath>
#include <optional>
#include <string_view>
namespace jkps {
inline bool valid_trail_fx(std::string_view kind){
  return kind=="solid"||kind=="off"||kind=="ghost"||kind=="smear"||kind=="ribbon"||
    kind=="segmented"||kind=="sparks"||kind=="particles"||kind=="wave"||kind=="glow";
}
inline bool trail_redraw_needed(const Trail& t,Time painted,int duration,std::string_view kind){
  if(kind=="off"||duration<=0)return false;
  const auto edge=(kind=="particles"||kind=="sparks"||t.end<0)?t.start:t.end;
  return painted<edge+duration;
}
struct TrailSpan {double near,far;};
inline std::optional<TrailSpan> trail_span(const Trail& t,Time now,int duration,int height){
  if(duration<=0||height<=0||t.start>now)return {};
  const Time end=t.end<0?now:std::min(t.end,now);
  const double factor=double(height)/duration;
  const double near=std::max(0.,double(now-end)*factor);
  if(near>=height)return {};
  const double far=std::min(double(height),std::max(double(now-t.start)*factor,near+2));
  if(far<=near)return {};
  return TrailSpan{near,far};
}
inline uint32_t fx_hash(uint32_t x){
  x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;x^=x>>16;return x;
}
struct TrailParticle {
  double x,distance,alpha,size;
  bool operator==(const TrailParticle&)const=default;
};
inline TrailParticle trail_particle(Time start,size_t lane,int index,double progress){
  const auto seed=fx_hash(uint32_t(start)^fx_hash(uint32_t(lane+1))^fx_hash(uint32_t(index+1)));
  auto unit=[](uint32_t v){return double(v&65535)/65535.;};
  const double p=std::clamp(progress,0.,1.);
  double u=unit(seed),v=unit(fx_hash(seed)),w=unit(fx_hash(seed+1));
  return {.5+(u-.5)*(.25+.68*p),std::clamp(p*(.55+.44*v),0.,1.),
    (1-p)*(1-p)*(.6+.4*w),.6+.4*v};
}
}
