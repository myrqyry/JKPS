#pragma once
#include <libevdev/libevdev.h>
#include <linux/input.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <string>
#include <cerrno>
namespace jkps {
struct AxisRange {
  int min,max;
  double norm(int v)const{return max>min?std::clamp((double(v)-min)/(double(max)-min),0.,1.):0.;}
};
struct TabletState {
  double x=0,y=0,pressure=0;
  bool present=false,touch=false;
  bool operator==(const TabletState&)const=default;
};
class TabletDecoder {
  AxisRange x,y,p;
  TabletState pending,committed;
  bool pen=false,eraser=false;
public:
  TabletDecoder(AxisRange x={0,1},AxisRange y={0,1},AxisRange p={0,1}):x(x),y(y),p(p){}
  void consume(unsigned type,unsigned code,int value){
    if(type==EV_ABS){
      if(code==ABS_X)pending.x=x.norm(value);
      else if(code==ABS_Y)pending.y=y.norm(value);
      else if(code==ABS_PRESSURE)pending.pressure=p.norm(value);
    }else if(type==EV_KEY){
      if(code==BTN_TOOL_PEN)pen=value!=0;
      else if(code==BTN_TOOL_RUBBER)eraser=value!=0;
      else if(code==BTN_TOUCH)pending.touch=value!=0;
    }else if(type==EV_SYN && code==SYN_REPORT){
      pending.present=pen||eraser||pending.touch;
      committed=pending;
      if(!committed.present){committed.touch=false;committed.pressure=0;}
    }
  }
  TabletState state()const{return committed;}
};
class TabletInput {
  int fd=-1;
  libevdev* dev=nullptr;
  TabletDecoder decoder;
  bool syncing=false;
  void seed(){
    for(auto code:{ABS_X,ABS_Y,ABS_PRESSURE})
      decoder.consume(EV_ABS,code,libevdev_get_event_value(dev,EV_ABS,code));
    for(auto code:{BTN_TOOL_PEN,BTN_TOOL_RUBBER,BTN_TOUCH})
      decoder.consume(EV_KEY,code,libevdev_get_event_value(dev,EV_KEY,code));
    decoder.consume(EV_SYN,SYN_REPORT,0);
  }
public:
  TabletInput()=default;
  TabletInput(const TabletInput&)=delete;
  TabletInput& operator=(const TabletInput&)=delete;
  ~TabletInput(){close();}
  void close(){if(dev)libevdev_free(dev);dev=nullptr;if(fd>=0)::close(fd);fd=-1;decoder=TabletDecoder{};syncing=false;}
  bool ready()const{return dev!=nullptr;}
  bool open(const std::string& path){
    close();
    if(path.rfind("/dev/input/",0)!=0)return false;
    fd=::open(path.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if(fd<0)return false;
    if(libevdev_new_from_fd(fd,&dev)<0){close();return false;}
    auto* x=libevdev_get_abs_info(dev,ABS_X);auto* y=libevdev_get_abs_info(dev,ABS_Y);auto* p=libevdev_get_abs_info(dev,ABS_PRESSURE);
    if(!x||!y||!p||x->maximum<=x->minimum||y->maximum<=y->minimum||p->maximum<=p->minimum||
       !libevdev_has_event_code(dev,EV_KEY,BTN_TOOL_PEN)){close();return false;}
    decoder=TabletDecoder({x->minimum,x->maximum},{y->minimum,y->maximum},{p->minimum,p->maximum});seed();return true;
  }
  TabletState state()const{return decoder.state();}
  bool collect(){
    if(!ready())return false;
    auto before=state();
    for(int i=0;i<2048;++i){
      input_event event{};
      int r=libevdev_next_event(dev,syncing?LIBEVDEV_READ_FLAG_SYNC:LIBEVDEV_READ_FLAG_NORMAL,&event);
      if(r==LIBEVDEV_READ_STATUS_SYNC){syncing=true;continue;}
      if(r==-EAGAIN){
        if(syncing){syncing=false;seed();continue;}
        break;
      }
      if(r<0){close();return true;}
      decoder.consume(event.type,event.code,event.value);
    }
    return before!=state();
  }
};
}
