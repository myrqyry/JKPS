#include "overlay_model.hpp"
#include <iostream>
#include <stdexcept>
#include <cmath>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  RhythmHistory r;
  r.hit(0,1000);r.hit(1,1008); // chord
  r.hit(0,1250);r.hit(1,1500);r.hit(0,1760);
  auto m=r.metrics(1800);
  check(m.intervals==3 && m.median==250 && m.jitter==0,"chord grouping and median absolute deviation");
  check(r.hits.size()==5,"timeline preserves separate inputs");
  check(std::abs(r.grid_offset(1250,120,2))<.01,"exact subdivision");
  check(std::abs(r.grid_offset(1760,120,2)-10)<.01,"signed grid offset");
  r.hit(1,4000);check(r.metrics(4000).intervals==0,"long gaps start a new interval run");
  r.hit(0,4250);check(r.metrics(4250).median==250,"new run interval");
  check(r.metrics(6500).intervals==0,"idle metrics expire");
  r.prune(18000);check(r.hits.empty(),"time-bounded history");
  for(int i=0;i<5000;++i)r.hit(0,20000+i);
  check(r.hits.size()<=2048,"event cap");
  r.reset();check(r.hits.empty() && r.anchor<0,"reset timeline and reference grid");
  Model model(2);model.edge(0,true,100);model.edge(0,true,110);model.edge(0,false,120);model.seed(1,true);
  check(model.rhythm.hits.size()==1,"model records only new presses");
  model.reset(200);check(model.rhythm.hits.empty(),"model reset");
  std::cout<<"rhythm history, intervals, reference grid and bounds PASS\n";
}
