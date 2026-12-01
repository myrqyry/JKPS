#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>
namespace jkps {
using Time = int64_t;
struct Binding { std::string name, label; };
inline std::string trim(std::string s) {
  auto first=s.find_first_not_of(" \t\r\n");
  return first==std::string::npos ? "" : s.substr(first,s.find_last_not_of(" \t\r\n")-first+1);
}
inline std::string lower(std::string s) {
  for(auto &c:s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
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
struct Key { bool down=false; uint64_t count=0; std::deque<Trail> trails; };
struct Model {
  explicit Model(size_t n=0):keys(n){}
  std::vector<Key> keys;
  std::deque<Time> presses;
  uint64_t total=0, peak=0;
  Time first=-1, now=0;
  void seed(size_t i,bool down) { if(i<keys.size()) keys[i].down=down; }
  void edge(size_t i,bool down,Time t) {
    if(i>=keys.size()) return;
    t=std::max(t,now);
    auto& k=keys[i];
    if(k.down==down) return;
    k.down=down;
    if(down) {
      if(first<0) first=t;
      ++total; ++k.count;
      presses.push_back(t);
      while(!presses.empty() && presses.front()<=t-1000) presses.pop_front();
      peak=std::max(peak,static_cast<uint64_t>(presses.size()));
      k.trails.push_back({t,-1});
      if(k.trails.size()>256) k.trails.pop_front();
    } else if(!k.trails.empty() && k.trails.back().end<0) k.trails.back().end=t;
  }
  void advance(Time t,Time trail_ms) {
    now=std::max(t,now);
    while(!presses.empty() && presses.front()<=now-1000) presses.pop_front();
    for(auto& k:keys)
      while(!k.trails.empty() && k.trails.front().end>=0 && k.trails.front().end<=now-trail_ms) k.trails.pop_front();
  }
  uint64_t kps() const {return presses.size();}
  double average() const {return first<0?0.0:1000.0*static_cast<double>(total)/std::max<Time>(1000,now-first);}
  void release_all(Time t){for(size_t i=0;i<keys.size();++i) edge(i,false,t);}
  void reset(Time t) {
    presses.clear(); total=peak=0; first=-1; now=t;
    for(auto& k:keys){k.count=0;k.trails.clear();}
  }
};
}
