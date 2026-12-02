#include "gamepad_input.hpp"
#include <fcntl.h>
#include <unistd.h>
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* message){if(!b)throw std::runtime_error(message);}
void send(int fd,uint32_t t,int16_t v,uint8_t type,uint8_t n){
  js_event e{t,v,type,n};check(write(fd,&e,sizeof e)==sizeof e,"write joystick event");
}
int main(int argc,char** argv){
  if(argc==2 && std::string(argv[1])=="--probe-device"){
    GamepadInput pad;
    auto bindings=parse_bindings("Pad0,PadAxis0+");
    check(pad.open(0,bindings,60),"real js0 device opened");
    check(pad.valid_count()==2,"real device capabilities");
    auto initial=pad.collect(1000);
    check(!initial.disconnected,"initial kernel events read");
    // Only validate connection and capabilities; do not print live control state.
    std::cout<<"Real js0 device open, capability negotiation and initial read PASS\n";
    return 0;
  }
  auto keys=parse_bindings("z:Z,Pad0:A,PadAxis0-:Left,PadAxis0+:Right,Pad00:Duplicate,Pad99:Invalid,PadAxis:Invalid");
  check(is_pad_name(keys[1].name) && !is_pad_name(keys[0].name),"partition bindings");
  PadDecoder decoder(keys,4,2,60);
  check(decoder.valid_count()==3,"capability and duplicate checks");
  int fds[2];check(pipe2(fds,O_NONBLOCK|O_CLOEXEC)==0,"isolated input pipe");
  Model m(keys.size());
  send(fds[1],100,1,JS_EVENT_BUTTON|JS_EVENT_INIT,0);
  send(fds[1],101,-25000,JS_EVENT_AXIS|JS_EVENT_INIT,0);
  auto r=read_pad_events(fds[0],decoder,1000);
  apply_events(m,r.events);
  check(!r.disconnected && m.total==0 && m.keys[1].down && m.keys[2].down,"initial held state without invented press");
  send(fds[1],110,0,JS_EVENT_BUTTON,0);
  send(fds[1],111,1,JS_EVENT_BUTTON,0);
  send(fds[1],112,1,JS_EVENT_BUTTON,0);
  send(fds[1],113,-17000,JS_EVENT_AXIS,0);
  send(fds[1],114,-12000,JS_EVENT_AXIS,0);
  send(fds[1],115,23000,JS_EVENT_AXIS,0);
  send(fds[1],116,17000,JS_EVENT_AXIS,0);
  send(fds[1],117,12000,JS_EVENT_AXIS,0);
  send(fds[1],118,1,JS_EVENT_BUTTON,3);
  r=read_pad_events(fds[0],decoder,1018);apply_events(m,r.events);
  check(m.total==2 && m.keys[1].down && !m.keys[2].down && !m.keys[3].down,"rising edges, axis hysteresis and configured-only input");
  // A kernel reinitialization can also report that a previously held input is now released.
  send(fds[1],119,0,JS_EVENT_BUTTON|JS_EVENT_INIT,0);
  r=read_pad_events(fds[0],decoder,1019);apply_events(m,r.events);
  check(!m.keys[1].down && m.keys[1].trails.back().end>=0,"resynchronization closes stale held trail");
  send(fds[1],120,1,JS_EVENT_BUTTON,0);
  r=read_pad_events(fds[0],decoder,1020);apply_events(m,r.events);
  check(m.keys[1].down && m.total==3,"new press after resynchronization");
  close(fds[1]);r=read_pad_events(fds[0],decoder,1020);apply_events(m,r.events);
  check(r.disconnected && !m.keys[1].down && m.total==3,"disconnect releases held state");
  close(fds[0]);
  std::cout<<"joystick event transport, decoding and disconnect PASS\n";
}
