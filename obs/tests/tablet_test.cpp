#include "tablet_input.hpp"
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  TabletDecoder d({0,1000},{100,1100},{0,2047});
  d.consume(EV_ABS,ABS_X,250);d.consume(EV_ABS,ABS_Y,600);d.consume(EV_ABS,ABS_PRESSURE,1024);
  d.consume(EV_KEY,BTN_TOOL_PEN,1);d.consume(EV_KEY,BTN_TOUCH,1);
  check(!d.state().present,"report not published before sync");
  d.consume(EV_SYN,SYN_REPORT,0);
  auto s=d.state();check(s.present && s.touch && s.x==.25 && s.y==.5 && s.pressure>.49 && s.pressure<.51,"normalized atomic tablet sample");
  d.consume(EV_KEY,BTN_TOOL_PEN,0);d.consume(EV_KEY,BTN_TOUCH,0);d.consume(EV_SYN,SYN_REPORT,0);
  check(!d.state().present && !d.state().touch && d.state().pressure==0,"leave proximity clears pressure");
  d.consume(EV_ABS,ABS_X,99999);d.consume(EV_KEY,BTN_TOOL_PEN,1);d.consume(EV_SYN,SYN_REPORT,0);
  check(d.state().x==1,"clamp out-of-range coordinate");
  TabletInput device;check(!device.open("/dev/null"),"reject non-tablet");
  std::cout<<"tablet report normalization, proximity and device rejection PASS\n";
}
