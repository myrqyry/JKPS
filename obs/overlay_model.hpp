#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
#include "rhythm.hpp"
namespace jkps {
using Time = int64_t;
struct Binding { std::string name, label; };
struct InputEvent { size_t lane; bool down; Time time; bool seed=false; };
inline std::string trim(std::string s) {
  auto first=s.find_first_not_of(" \t\r\n");
  return first==std::string::npos ? "" : s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
}
inline std::string lower(std::string s) {
  for(auto &c:s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
inline bool is_pad_name(const std::string& name){return lower(name).rfind("pad",0)==0;}
inline std::vector<Binding> parse_bindings(const std::string& input) {
  std::vector<Binding> result;
  for(size_t p=0;p<input.size() && result.size()<32;) {
    auto end=input.find(',',p);
    auto item=trim(input.substr(p,end-p)); auto colon=item.find(':');
    auto name=trim(item.substr(0,colon));
    auto label=colon==std::string::npos ? name : trim(item.substr(colon+1));
    if(!name.empty() && std::none_of(result.begin(),result.end(),[&](auto& b){return lower(b.name)==lower(name);}))
      result.push_back({name,label.empty()?name:label});
    if(end==std::string::npos) break;
    p=end+1;
  }
  return result;
}
struct Trail { Time start; Time end=-1; };
struct Key {
  bool down=false;
  uint64_t count=0;
  Time pressed_at=-1,released_at=-1;
  std::deque<Trail> trails,holds;
};
struct RateBucket { Time bin; uint64_t count; };
struct Model {
  explicit Model(size_t n=0):keys(n){}
  std::vector<Key> keys;
  std::deque<Time> presses;
  uint64_t total=0, peak=0;
  Time first=-1, now=0,last_press=-1;
  // Sparse 100 ms bins retain at most 30 seconds plus the rolling-rate window.
  std::deque<RateBucket> buckets;
  RhythmHistory rhythm;
  void prune_buckets(Time t){
    while(!buckets.empty() && buckets.front().bin<t/100-310)buckets.pop_front();
  }
  void record_rate(Time t){
    prune_buckets(t);
    if(!buckets.empty() && buckets.back().bin==t/100)++buckets.back().count;
    else buckets.push_back({t/100,1});
    last_press=t;
  }
  std::vector<uint64_t> rate_history(int seconds)const{
    const int samples=std::clamp(seconds,1,30)*10;
    std::vector<uint64_t> values;values.reserve(samples+1);
    auto start=buckets.begin(),end=start;
    uint64_t sum=0;
    for(Time boundary=now/100-samples;boundary<now/100;++boundary){
      while(end!=buckets.end() && end->bin<boundary){sum+=end->count;++end;}
      while(start!=end && start->bin<boundary-10){sum-=start->count;++start;}
      values.push_back(sum);
    }
    values.push_back(kps());
    return values;
  }
  Time last_hold_edge=-1;
  void hold_edge(Key& k,bool down,Time t){
    last_hold_edge=std::max(last_hold_edge,t);
    if(down){
      k.holds.push_back({t,-1});
      if(k.holds.size()>256)k.holds.pop_front();
    }else if(!k.holds.empty()&&k.holds.back().end<0)k.holds.back().end=std::max(k.holds.back().start,t);
  }
  void seed(size_t i,bool down,Time t=-1) {
    if(i>=keys.size()||keys[i].down==down)return;
    auto& k=keys[i];k.down=down;hold_edge(k,down,std::max(now,t));
  }
  void edge(size_t i,bool down,Time t) {
    if(i>=keys.size()) return;
    t=std::max(t,now);
    auto& k=keys[i];
    if(k.down==down) return;
    k.down=down;hold_edge(k,down,t);
    if(down) {
      if(first<0) first=t;
      ++total; ++k.count;
      k.pressed_at=t;record_rate(t);rhythm.hit(i,t);
      presses.push_back(t);
      while(!presses.empty() && presses.front()<=t-1000) presses.pop_front();
      peak=std::max(peak,static_cast<uint64_t>(presses.size()));
      k.trails.push_back({t,-1});
      if(k.trails.size()>256) k.trails.pop_front();
    } else {
      k.released_at=t;
      if(!k.trails.empty() && k.trails.back().end<0)k.trails.back().end=t;
    }
  }
  void advance(Time t,Time trail_ms) {
    now=std::max(t,now);prune_buckets(now);rhythm.prune(now);
    while(!presses.empty() && presses.front()<=now-1000) presses.pop_front();
    for(auto& k:keys){
      while(!k.trails.empty() && k.trails.front().end>=0 && k.trails.front().end<=now-trail_ms) k.trails.pop_front();
      while(!k.holds.empty() && k.holds.front().end>=0 && k.holds.front().end<=now-12000) k.holds.pop_front();
    }
  }
  uint64_t kps() const {return presses.size();}
  double average() const {return first<0?0.0:1000.0*static_cast<double>(total)/std::max<Time>(1000,now-first);}
  void release_all(Time t){for(size_t i=0;i<keys.size();++i) edge(i,false,t);}
  void reset(Time t) {
    presses.clear();buckets.clear();rhythm.reset(); total=peak=0; first=last_press=-1; now=t;
    last_hold_edge=-1;
    for(auto& k:keys){k.count=0;k.trails.clear();k.holds.clear();k.pressed_at=k.released_at=-1;
      if(k.down)hold_edge(k,true,t);
    }
  }
};
inline void apply_events(Model& model,std::vector<InputEvent>& events){
  std::stable_sort(events.begin(),events.end(),[](auto& a,auto& b){return a.time<b.time;});
  for(auto& event:events){
    if(event.seed && event.down)model.seed(event.lane,true,event.time);
    else model.edge(event.lane,event.down,event.time);
  }
}
}
