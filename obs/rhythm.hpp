#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>
namespace jkps {
struct RhythmHit { size_t lane; int64_t time; };
struct RhythmMetrics { size_t intervals=0; double median=0,jitter=0; };
struct RhythmHistory {
  std::deque<RhythmHit> hits;
  std::deque<int64_t> intervals;
  int64_t anchor=-1,group=-1,last=-1;
  void prune(int64_t now){
    while(!hits.empty() && hits.front().time<=now-12000)hits.pop_front();
    if(last>=0 && now-last>2000){group=-1;intervals.clear();}
  }
  void hit(size_t lane,int64_t t){
    prune(t);
    if(anchor<0)anchor=t;
    if(group<0)group=t;
    else if(t-group>20){
      auto interval=t-group;
      if(interval>2000)intervals.clear();
      else{
        intervals.push_back(interval);
        if(intervals.size()>16)intervals.pop_front();
      }
      group=t;
    }
    last=t;hits.push_back({lane,t});
    if(hits.size()>2048)hits.pop_front();
  }
  static double median(std::vector<double> values){
    if(values.empty())return 0;
    std::sort(values.begin(),values.end());
    size_t n=values.size();
    return n%2?values[n/2]:(values[n/2-1]+values[n/2])/2;
  }
  RhythmMetrics metrics(int64_t now)const{
    if(last<0 || now-last>2000 || intervals.empty())return {};
    std::vector<double> values(intervals.begin(),intervals.end());
    double mid=median(values);
    for(auto& v:values)v=std::abs(v-mid);
    return {values.size(),mid,median(std::move(values))};
  }
  double grid_offset(int64_t t,int bpm,int subdivision)const{
    if(anchor<0 || bpm<=0 || subdivision<=0)return 0;
    double step=60000./bpm/subdivision;
    return std::remainder(double(t-anchor),step);
  }
  void reset(){hits.clear();intervals.clear();anchor=group=last=-1;}
};
}
