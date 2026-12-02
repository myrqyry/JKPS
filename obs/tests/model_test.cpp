#include "overlay_model.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
int main() {
  Model m(2);
  m.edge(0, true, 100); m.edge(0, true, 110);
  m.edge(0, false, 120); m.edge(0, true, 130); m.edge(0, false, 131);
  m.edge(1, true, 150); m.edge(9, true, 155);
  check(m.total == 3 && m.keys[0].count == 2 && m.keys[1].count == 1, "rising edges, no repeat or invalid lane");
  m.advance(150, 500);
  check(m.kps() == 3 && m.peak == 3 && m.keys[0].trails.size() == 2, "subframe taps preserved");
  check(m.keys[0].trails[0].end == 120 && m.keys[1].down, "held durations");
  m.advance(1100, 500);
  check(m.kps() == 2 && m.peak == 3 && m.keys[0].trails.empty(), "exact rolling window and trail pruning");
  check(m.keys[1].trails.size() == 1, "held trail retained");
  m.release_all(1100); check(!m.keys[1].down, "release on suspension");
  m.reset(1100); check(m.total == 0 && m.peak == 0 && m.kps() == 0, "reset");
  m.seed(0, true); m.edge(0,true,1200); m.edge(0,false,1210); m.edge(0,true,1220);
  check(m.total == 1, "already-held input does not fabricate a press");
  auto keys = parse_bindings(" Z:Left , x:Right, Mouse1, , Z:duplicate, Mouse2 ");
  check(keys.size()==4 && keys[0].label=="Left" && keys[2].name=="Mouse1", "custom labels and deduplication");
  Model graph(1);
  graph.edge(0,true,1000);graph.edge(0,false,1001);
  graph.edge(0,true,1099);graph.edge(0,false,1099);
  graph.edge(0,true,1100);graph.edge(0,false,1101);
  graph.advance(1200,750);
  auto history=graph.rate_history(2);
  check(history.size()==21 && history[18]==0 && history[19]==2 && history[20]==3,"fixed 100ms history boundaries plus live point");
  graph.advance(2099,750);check(graph.kps()==1,"last press remains before the exact boundary");
  graph.advance(2100,750);history=graph.rate_history(2);
  check(history[19]==3 && history.back()==0,"history expires on the correct boundary");
  check(graph.keys[0].released_at==1101 && graph.keys[0].pressed_at==1100,"animation edge timestamps");
  graph.advance(10000000,750);
  check(graph.rate_history(30).size()==301 && graph.buckets.size()<=311 && graph.rate_history(30).back()==0,"bounded long idle history");
  graph.reset(10000001);
  check(graph.buckets.empty() && graph.keys[0].released_at<0 && graph.keys[0].pressed_at<0,"reset clears graph and animation");
  Model holds(2);
  holds.advance(1000,100);
  holds.edge(0,true,1000);holds.edge(1,true,1100);holds.edge(0,false,1600);
  holds.advance(1900,100);
  check(holds.keys[0].trails.empty() && holds.keys[0].holds.size()==1,"hold history independent of decorative trails");
  check(holds.keys[0].holds.front().start==1000 && holds.keys[0].holds.front().end==1600,"completed hold retains exact duration");
  check(holds.keys[1].holds.back().end==-1,"ongoing hold");
  holds.reset(2000);
  check(holds.keys[0].holds.empty() && holds.keys[1].holds.front().start==2000 && holds.total==0,"reset retains current held state without fabricating a press");
  holds.release_all(2300);holds.advance(15000,100);
  check(holds.keys[1].holds.empty(),"old hold history pruned");
  holds.seed(0,true,15000);
  check(holds.total==0 && holds.keys[0].holds.back().start==15000,"seeded hold begins at observation time");
  holds.seed(0,false,15100);
  check(holds.keys[0].holds.back().end==15100,"seed release closes history");
  std::cout << "overlay model PASS\n";
}
