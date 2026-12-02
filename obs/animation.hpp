#pragma once
#include "overlay_model.hpp"
#include <algorithm>
#include <cmath>
#include <string_view>
namespace jkps {
struct KeyAnimation {
  double scale=1.,ring_progress=0.,ring_alpha=0.;
};
inline KeyAnimation animation_state(const Key& key,Time now,int duration,std::string_view kind){
  KeyAnimation state;
  duration=std::max(1,duration);
  auto progress=[&](Time from,double length){
    return std::clamp(double(now-from)/length,0.,1.);
  };
  if(kind=="ripple" || kind=="glow"){
    if(key.pressed_at>=0 && now>=key.pressed_at){
      double p=progress(key.pressed_at,duration);
      state.ring_progress=p;
      state.ring_alpha=(1.-p)*(1.-p);
    }
    return state;
  }
  if(kind!="compress" && kind!="spring")return state;
  auto pressed_scale=[&](Time at){
    if(key.pressed_at<0)return .84;
    double p=std::clamp(double(at-key.pressed_at)/(duration*.5),0.,1.);
    return 1.-.16*(1.-std::pow(1.-p,3));
  };
  if(key.down || (key.released_at>=0 && now<key.released_at)){
    state.scale=pressed_scale(now);
  }else if(key.released_at>=0){
    double p=progress(key.released_at,duration);
    double start=pressed_scale(key.released_at);
    if(kind=="spring")
      state.scale=1.-(1.-start)*std::exp(-5.*p)*std::cos(10.*p)*(1.-p);
    else
      state.scale=1.-(1.-start)*std::pow(1.-p,3);
  }
  return state;
}
}
