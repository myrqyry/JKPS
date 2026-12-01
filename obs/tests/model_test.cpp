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
  std::cout << "overlay model PASS\n";
}
