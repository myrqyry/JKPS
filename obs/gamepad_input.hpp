#pragma once
#include "layout.hpp"
#include <linux/joystick.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
namespace jkps {
struct PadCode {
  bool axis;
  int number,direction;
  bool operator==(const PadCode&)const=default;
};
inline std::optional<PadCode> parse_pad(const std::string& input){
  auto s=lower(input);
  if(s.rfind("padaxis",0)==0 && s.size()>8 && (s.back()=='+' || s.back()=='-')){
    auto n=number(s.substr(7,s.size()-8),0,255);
    if(n)return PadCode{true,*n,s.back()=='+'?1:-1};
  }else if(s.rfind("pad",0)==0){
    auto n=number(s.substr(3),0,255);
    if(n)return PadCode{false,*n,0};
  }
  return {};
}
struct PadRawEdge {size_t lane;bool down;uint32_t time;bool seed;};
class PadDecoder {
  struct Lane {std::optional<PadCode> code;bool down=false;};
  std::vector<Lane> lanes;
  int press=0,release=0;
public:
  PadDecoder()=default;
  PadDecoder(const std::vector<Binding>& bindings,int buttons,int axes,int threshold){
    threshold=std::clamp(threshold,20,95);
    press=32767*threshold/100;release=32767*std::max(5,threshold-15)/100;
    for(auto& b:bindings){
      auto c=parse_pad(b.name);
      if(c && (c->number>=(c->axis?axes:buttons) ||
          std::any_of(lanes.begin(),lanes.end(),[&](auto& lane){return lane.code==c;})))c.reset();
      lanes.push_back({c,false});
    }
  }
  size_t valid_count()const{return std::count_if(lanes.begin(),lanes.end(),[](auto& lane){return lane.code.has_value();});}
  void consume(const js_event& event,std::vector<PadRawEdge>& out){
    const bool initial=(event.type&JS_EVENT_INIT)!=0;
    const auto type=event.type&~JS_EVENT_INIT;
    if(type!=JS_EVENT_BUTTON && type!=JS_EVENT_AXIS)return;
    for(size_t i=0;i<lanes.size();++i){
      auto& lane=lanes[i];if(!lane.code)continue;
      const auto c=*lane.code;
      if(c.axis!=(type==JS_EVENT_AXIS) || c.number!=event.number)continue;
      const int v=static_cast<int>(event.value)*c.direction;
      const bool down=c.axis?(v>=(initial||!lane.down?press:release)):event.value!=0;
      if(initial || down!=lane.down){out.push_back({i,down,event.time,initial});lane.down=down;}
    }
  }
  void disconnect(std::vector<InputEvent>& events,Time now){
    for(size_t i=0;i<lanes.size();++i)
      if(lanes[i].down){events.push_back({i,false,now,false});lanes[i].down=false;}
  }
};
struct PadRead {std::vector<InputEvent> events;bool disconnected=false;};
inline PadRead read_pad_events(int fd,PadDecoder& decoder,Time now){
  PadRead result;
  std::vector<PadRawEdge> raw;uint32_t latest=0;
  for(int i=0;i<1024;++i){
    js_event e{};
    auto n=read(fd,&e,sizeof e);
    if(n==sizeof e){latest=e.time;decoder.consume(e,raw);continue;}
    if(n<0 && errno==EINTR)continue;
    if(n<0 && (errno==EAGAIN || errno==EWOULDBLOCK))break;
    result.disconnected=true;break;
  }
  result.events.reserve(raw.size());
  for(auto& e:raw)result.events.push_back({e.lane,e.down,now-static_cast<Time>(static_cast<uint32_t>(latest-e.time)),e.seed});
  if(result.disconnected)decoder.disconnect(result.events,now);
  return result;
}
class GamepadInput {
  int fd=-1;
  PadDecoder decoder;
public:
  GamepadInput()=default;
  GamepadInput(const GamepadInput&)=delete;
  GamepadInput& operator=(const GamepadInput&)=delete;
  ~GamepadInput(){close();}
  void close(){if(fd>=0)::close(fd);fd=-1;decoder=PadDecoder{};}
  bool open(int index,const std::vector<Binding>& bindings,int threshold){
    close();
    if(index<0 || index>15)return false;
    const auto path="/dev/input/js"+std::to_string(index);
    fd=::open(path.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if(fd<0)return false;
    unsigned char buttons=0,axes=0;
    if(ioctl(fd,JSIOCGBUTTONS,&buttons)<0 || ioctl(fd,JSIOCGAXES,&axes)<0){close();return false;}
    decoder=PadDecoder(bindings,buttons,axes,threshold);
    return true;
  }
  bool ready()const{return fd>=0;}
  size_t valid_count()const{return decoder.valid_count();}
  PadRead collect(Time now){
    if(!ready())return {};
    auto result=read_pad_events(fd,decoder,now);
    if(result.disconnected)close();
    return result;
  }
};
}
