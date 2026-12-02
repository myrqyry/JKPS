#include "x11_input.hpp"
#include <X11/extensions/XTest.h>
#include <iostream>
#include <stdexcept>
using jkps::Model;
void check(bool b,const char* message){if(!b)throw std::runtime_error(message);}
int main(){
  Display* d=XOpenDisplay(nullptr);
  check(d!=nullptr,"X11 test display required");
  jkps::X11Input input;Model model(2);
  check(input.open(jkps::parse_bindings("z,Mouse1"),model),"XI2.1 backend open");
  check(input.valid_count()==2,"binding resolution");
  auto z=XKeysymToKeycode(d,XStringToKeysym("z"));
  auto x=XKeysymToKeycode(d,XStringToKeysym("x"));
  XTestFakeKeyEvent(d,x,True,0);XTestFakeKeyEvent(d,x,False,0);
  for(int i=0;i<4;++i){XTestFakeKeyEvent(d,z,True,0);XTestFakeKeyEvent(d,z,False,0);}
  XTestFakeButtonEvent(d,1,True,0);XTestFakeButtonEvent(d,1,False,0);
  XSync(d,False);
  check(input.drain(model,1000),"raw events delivered");
  check(model.total==5 && model.keys[0].count==4 && model.keys[1].count==1,"all fast taps and only configured input");
  check(!model.keys[0].down && !model.keys[1].down,"releases observed");
  input.close();
  XTestFakeKeyEvent(d,z,True,0);XSync(d,False);
  check(input.open(jkps::parse_bindings("z,Mouse1"),model),"reopen");
  check(model.keys[0].down && model.total==5,"held key seeded without phantom count");
  XTestFakeKeyEvent(d,z,False,0);XSync(d,False);input.drain(model,1010);
  check(!model.keys[0].down,"release after reconnect");
  input.close();
  Model aliases(5);
  check(input.open(jkps::parse_bindings("Enter,Return,Mouse4,WheelUp,wheel"),aliases),"invalid and alias bindings do not throw");
  check(input.valid_count()==3,"reject duplicate physical key and invalid wheel name");
  auto enter=XKeysymToKeycode(d,XStringToKeysym("Return"));
  XTestFakeKeyEvent(d,enter,True,0);XTestFakeKeyEvent(d,enter,False,0);
  XTestFakeButtonEvent(d,8,True,0);XTestFakeButtonEvent(d,8,False,0);
  XTestFakeButtonEvent(d,4,True,0);XTestFakeButtonEvent(d,4,False,0);
  XSync(d,False);input.drain(aliases,1020);
  check(aliases.total==3 && aliases.keys[0].count==1 && aliases.keys[2].count==1 && aliases.keys[3].count==1,"side buttons, scroll, and alias deduplication");
  input.close();
  Model mixed(2);mixed.seed(1,true);
  check(input.open(jkps::parse_bindings("z,Pad0"),mixed),"mixed X11/controller setup");
  check(input.valid_count()==1 && mixed.keys[1].down,"X11 initialization leaves controller state intact");
  XTestFakeKeyEvent(d,z,True,0);XTestFakeKeyEvent(d,z,False,0);XSync(d,False);
  auto events=input.collect(1040);events.push_back({1,false,1030,false});
  apply_events(mixed,events);
  check(mixed.total==1 && !mixed.keys[0].down && !mixed.keys[1].down,"mixed backend chronological dispatch");
  input.close();XCloseDisplay(d);
  std::cout<<"XInput2 real event integration PASS\n";
}
