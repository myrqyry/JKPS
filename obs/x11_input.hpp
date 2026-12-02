#pragma once
#include "overlay_model.hpp"
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XInput2.h>
#include <cstdlib>
namespace jkps {
class X11Input {
  struct Code { bool mouse; unsigned int value; };
  Display* display=nullptr;
  int opcode=0;
  std::vector<Code> codes;
public:
  ~X11Input(){close();}
  X11Input()=default;
  X11Input(const X11Input&)=delete;
  X11Input& operator=(const X11Input&)=delete;
  void close(){if(display) XCloseDisplay(display);display=nullptr;codes.clear();}
  bool open(const std::vector<Binding>& bindings,Model& model,Time now=-1) {
    close();
    display=XOpenDisplay(nullptr);
    if(!display) return false;
    int event,error,major=2,minor=1;
    if(!XQueryExtension(display,"XInputExtension",&opcode,&event,&error) ||
       XIQueryVersion(display,&major,&minor)!=Success || (major==2 && minor<1)) {close();return false;}
    for(auto& b:bindings){
      auto name=lower(b.name);
      if(is_pad_name(name)){codes.push_back({false,0});continue;}
      if(name.rfind("mouse",0)==0 || name.rfind("xbutton",0)==0 || name.rfind("wheel",0)==0){
        bool conventional=name.rfind("mouse",0)==0;
        auto n=name.substr(std::min(name.size(),conventional?size_t{5}:size_t{7}));
        char* end=nullptr;long button=std::strtol(n.c_str(),&end,10);
        bool valid=!n.empty() && *end=='\0' && button>=1 && button<=32;
        // Conventional mouse button names: left, right, middle, back, forward.
        if(conventional){
          if(button==2) button=3;else if(button==3) button=2;
          else if(button==4) button=8;else if(button==5) button=9;
        }
        if(name=="wheelup"){button=4;valid=true;}
        else if(name=="wheeldown"){button=5;valid=true;}
        else if(name=="wheelleft"){button=6;valid=true;}
        else if(name=="wheelright"){button=7;valid=true;}
        codes.push_back({true,valid?static_cast<unsigned>(button):0});
      }else{
        std::string alias;
        if(name=="enter")alias="Return";
        else if(name=="esc")alias="Escape";
        else if(name=="shift")alias="Shift_L";
        else if(name=="ctrl" || name=="control")alias="Control_L";
        else if(name=="alt")alias="Alt_L";
        else if(name=="backspace")alias="BackSpace";
        else if(name=="capslock")alias="Caps_Lock";
        else if(name=="tab")alias="Tab";
        else if(name=="left")alias="Left";else if(name=="right")alias="Right";
        else if(name=="up")alias="Up";else if(name=="down")alias="Down";
        KeySym sym=XStringToKeysym(alias.empty()?b.name.c_str():alias.c_str());
        if(sym==NoSymbol) sym=XStringToKeysym(name.c_str());
        codes.push_back({false,sym==NoSymbol?0u:static_cast<unsigned>(XKeysymToKeycode(display,sym))});
      }
    }
    // Different aliases can resolve to the same physical input. Only count it once.
    for(size_t i=0;i<codes.size();++i)
      for(size_t j=0;j<i;++j)
        if(codes[i].mouse==codes[j].mouse && codes[i].value==codes[j].value){codes[i].value=0;break;}
    unsigned char mask[XIMaskLen(XI_LASTEVENT)]={};
    XISetMask(mask,XI_RawKeyPress);XISetMask(mask,XI_RawKeyRelease);
    XISetMask(mask,XI_RawButtonPress);XISetMask(mask,XI_RawButtonRelease);
    XIEventMask selection{XIAllMasterDevices,static_cast<int>(sizeof mask),mask};
    if(XISelectEvents(display,DefaultRootWindow(display),&selection,1)!=Success){close();return false;}
    XSync(display,False);
    char keys[32]={}; XQueryKeymap(display,keys);
    Window root,child;int rx,ry,wx,wy;unsigned state=0;
    XQueryPointer(display,DefaultRootWindow(display),&root,&child,&rx,&ry,&wx,&wy,&state);
    for(size_t i=0;i<codes.size();++i){
      const auto c=codes[i];
      if(is_pad_name(bindings[i].name))continue;
      bool down=c.mouse?(c.value>=1 && c.value<=5 && (state & (Button1Mask<<(c.value-1)))):
        (c.value>0 && (static_cast<unsigned char>(keys[c.value/8]) & (1u<<(c.value%8))));
      model.seed(i,down,now);
    }
    return true;
  }
  bool ready()const{return display!=nullptr;}
  size_t valid_count()const{return std::count_if(codes.begin(),codes.end(),[](auto c){return c.value!=0;});}
  std::vector<InputEvent> collect(Time now) {
    if(!display)return {};
    struct Edge {size_t index;bool down;uint32_t time;};
    std::vector<Edge> edges; uint32_t latest=0;
    // Bound processing per video tick; ignore all unconfigured keys.
    for(unsigned n=0;n<4096 && XPending(display);++n){
      XEvent e;XNextEvent(display,&e);
      if(e.type!=GenericEvent || e.xcookie.extension!=opcode || !XGetEventData(display,&e.xcookie))continue;
      const int type=e.xcookie.evtype;
      if(type==XI_RawKeyPress || type==XI_RawKeyRelease || type==XI_RawButtonPress || type==XI_RawButtonRelease){
        auto* raw=static_cast<XIRawEvent*>(e.xcookie.data);
        bool mouse=type==XI_RawButtonPress||type==XI_RawButtonRelease;
        bool down=type==XI_RawKeyPress||type==XI_RawButtonPress;
        latest=static_cast<uint32_t>(raw->time);
        if(mouse || !(raw->flags & XIKeyRepeat)){
          for(size_t i=0;i<codes.size();++i)
            if(codes[i].value && codes[i].mouse==mouse && codes[i].value==static_cast<unsigned>(raw->detail))
              edges.push_back({i,down,latest});
        }
      }
      XFreeEventData(display,&e.xcookie);
    }
    std::vector<InputEvent> result;result.reserve(edges.size());
    for(auto& e:edges)result.push_back({e.index,e.down,now-static_cast<Time>(static_cast<uint32_t>(latest-e.time)),false});
    return result;
  }
  bool drain(Model& model,Time now) {
    auto events=collect(now);apply_events(model,events);return !events.empty();
  }
};
}
