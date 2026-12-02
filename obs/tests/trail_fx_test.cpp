#include "trail_fx.hpp"
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  auto span=trail_span({1000,1200},1300,600,120);
  check(span && span->near==20 && span->far==60,"release interval maps to exact trail distance");
  auto hold=trail_span({1000,-1},2000,600,120);
  check(hold && hold->near==0 && hold->far==120,"held trail saturates at height");
  check(!trail_span({1000,1200},1900,600,120),"expired interval");
  check(!trail_span({1000,-1},900,600,120),"future edge not shown");
  check(!trail_span({1000,-1},1100,600,0),"disabled geometry");
  auto tap=trail_span({1000,1000},1000,600,120);
  check(tap && tap->far>=2,"subframe taps visible");
  for(int i=0;i<8;++i){
    auto a=trail_particle(1234,2,i,.4),b=trail_particle(1234,2,i,.4);
    check(a==b && a.x>=0 && a.x<=1 && a.distance>=0 && a.distance<=1 && a.alpha>0 && a.alpha<=1,"bounded deterministic particle");
    check(trail_particle(1234,2,i,1).alpha==0,"particle expires");
  }
  check(trail_particle(1234,2,0,.4)!=trail_particle(1234,2,1,.4),"distinct particles");
  check(valid_trail_fx("ghost")&&valid_trail_fx("ribbon")&&valid_trail_fx("particles")&&!valid_trail_fx("invalid"),"known trail modes");
  check(trail_redraw_needed({1000,-1},1100,600,"ribbon"),"held trail grows");
  check(!trail_redraw_needed({1000,-1},1600,600,"ribbon"),"saturated held ribbon stops repainting");
  check(!trail_redraw_needed({1000,-1},1600,600,"particles"),"expired particles stop repainting even when key remains held");
  check(trail_redraw_needed({1000,1500},1800,600,"solid")&&!trail_redraw_needed({1000,1500},2100,600,"solid"),"release moves and then clears");
  check(!trail_redraw_needed({1000,-1},1100,600,"off"),"disabled effects do not repaint");
  std::cout<<"trail geometry and deterministic particle bounds PASS\n";
}
