#include "animation.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  Key k;
  check(animation_state(k,1000,200,"spring").scale==1,"idle neutral");
  k.down=true;k.pressed_at=1000;
  check(animation_state(k,1000,200,"compress").scale==1,"press starts at rest");
  auto held=animation_state(k,1200,200,"compress");
  check(held.scale<.9 && held.scale>.8,"held compression");
  k.down=false;k.released_at=1050;
  auto before=animation_state(k,1049,200,"compress").scale;
  auto after=animation_state(k,1050,200,"compress").scale;
  check(std::abs(before-after)<.003,"quick release starts at current scale");
  check(animation_state(k,1250,200,"compress").scale==1,"release settles");
  auto spring=animation_state(k,1100,200,"spring");
  check(spring.scale>1 && spring.scale<1.1,"spring overshoot");
  auto ripple=animation_state(k,1100,200,"ripple");
  check(ripple.ring_alpha>0 && ripple.ring_progress>.4 && ripple.ring_progress<.6,"subframe press still makes ripple");
  check(animation_state(k,1200,200,"ripple").ring_alpha==0,"pulse expires");
  check(animation_state(k,1100,200,"none").scale==1,"classic appearance");
  Key seeded;seeded.down=true;
  check(animation_state(seeded,1000,200,"compress").scale<1 && animation_state(seeded,1000,200,"ripple").ring_alpha==0,"seeded held key does not invent a pulse");
  std::cout<<"animation interpolation, quick tap and settling PASS\n";
}
