#pragma once
#include "layout.hpp"
#include <cmath>
namespace jkps {
struct CompanionLane {
  std::string label;
  uint32_t color=0xffc98b8b;
  bool down=false;
  Time pressed=-1;
  bool operator==(const CompanionLane&)const=default;
};
struct CompanionInput {
  Layout layout;
  std::vector<CompanionLane> lanes;
  std::string deck="keys";
  uint32_t accent=0xffc98b8b;
  Time last_activity=-1;
};
struct CompanionRect{double x,y,w,h;};
inline std::vector<CompanionRect> companion_deck(const Layout& layout){
  const double cw=332./std::max(1,layout.cols),ch=92./std::max(1,layout.rows);
  const double pad=std::min({3.,cw*.10,ch*.10});
  std::vector<CompanionRect> r;r.reserve(layout.slots.size());
  for(auto s:layout.slots)r.push_back({14+s.x*cw+pad,206+s.y*ch+pad,s.span*cw-2*pad,ch-2*pad});
  return r;
}
struct CompanionPaw {int lane=-1;double press=0;};
struct CompanionPose {
  CompanionPaw left,right;
  double lean=0,energy=0,blink=0;
  bool sleep=false;
  unsigned held=0;
};
inline CompanionPose companion_pose(const CompanionInput& in,Time now,Time since,bool allow_sleep=true){
  CompanionPose pose;
  Time latest=std::max(since,in.last_activity),left_time=-1,right_time=-1;
  double sum=0,weighted=0;
  for(size_t i=0;i<in.lanes.size();++i){
    const auto& k=in.lanes[i];
    latest=std::max(latest,k.pressed);
    if(k.down){++pose.held;latest=now;}
    const double age=k.pressed<0?1.:std::clamp(double(now-k.pressed)/240.,0.,1.);
    double press=k.down?1.:(1-age)*(1-age);
    if(press<=0)continue;
    const double x=i<in.layout.slots.size()?(in.layout.slots[i].x+in.layout.slots[i].span*.5)/std::max(1,in.layout.cols):(i+.5)/in.lanes.size();
    bool left=x<=.5;
    auto& paw=left?pose.left:pose.right;
    auto& stamp=left?left_time:right_time;
    if(paw.lane<0||k.pressed>stamp){paw={int(i),press};stamp=k.pressed;}
    sum+=press;weighted+=(x-.5)*press;
  }
  pose.energy=std::min(1.,sum*.5);
  pose.lean=sum>0?weighted/sum*2:0.;
  pose.sleep=allow_sleep&&!pose.held&&now-latest>=12000;
  const double phase=double(std::max<Time>(0,now-since)%4700);
  pose.blink=pose.sleep?1.:phase<180?std::sin(3.141592653589793*phase/180):0.;
  return pose;
}
}
