#include "companion.hpp"
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  CompanionInput in;
  in.layout=make_layout(4,4,"");
  in.lanes.resize(4);
  in.lanes[0].label="Z";in.lanes[3].label="V";
  auto idle=companion_pose(in,1000,1000);
  check(idle.left.lane==-1&&idle.right.lane==-1&&!idle.sleep,"idle paws");
  in.lanes[0].pressed=1100;in.lanes[3].pressed=1110;
  auto tap=companion_pose(in,1180,1000);
  check(tap.left.lane==0&&tap.right.lane==3&&tap.left.press>0&&tap.right.press>0,"subframe tap and independent paws");
  in.lanes[0].down=true;
  auto held=companion_pose(in,2000,1000);
  check(held.left.lane==0&&held.left.press==1&&held.right.lane==-1,"sustained paw and expired tap");
  check(!companion_pose(in,30000,1000).sleep,"held key prevents sleep");
  in.lanes[0].down=false;
  check(companion_pose(in,30000,1000).sleep,"inactivity sleeps");
  check(!companion_pose(in,30000,1000,false).sleep,"sleep disabled");
  in.last_activity=29900;
  check(!companion_pose(in,30000,1000).sleep,"release after a long hold keeps companion awake");
  in.lanes[2].pressed=30001;
  check(!companion_pose(in,30010,1000).sleep,"new edge wakes");
  auto layout=companion_deck(in.layout);
  check(layout.size()==4&&layout[0].x<layout[3].x,"deck follows layout order");
  in.layout=make_layout(3,4,"0:0,3:0,1:0:2");
  auto wide=companion_deck(in.layout);
  check(wide.size()==3&&wide[2].w>wide[0].w,"wide dash spans preserved");
  check(companion_deck(make_layout(0,4,"")).empty(),"empty deck");
  for(auto& rect:companion_deck(make_layout(32,8,"")))
    check(rect.x>=14&&rect.y>=206&&rect.x+rect.w<=346.01&&rect.y+rect.h<=298.01,"bounded deck geometry");
  std::cout<<"companion pose, short taps, holds, sleep and deck geometry PASS\n";
}
