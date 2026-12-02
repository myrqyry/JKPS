#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include "beatmap_view.hpp"
#include "director_policy.hpp"
namespace jkps {
struct TosuSnapshot {
  bool playing=false;
  GameContext context;
  std::string title,artist,mods,difficulty,art_key;
  std::optional<double> accuracy,combo,pp,ur,bpm,progress;
  std::vector<double> errors;
  std::optional<double> map_time_ms,map_length_ms;
  std::vector<MapTiming> timing;
  std::vector<MapStrain> strain;
  bool operator==(const TosuSnapshot&)const=default;
};
std::optional<TosuSnapshot> parse_tosu(std::string_view json,bool include_map=true);
std::optional<TosuSnapshot> fetch_tosu(int port,bool include_map=true);
enum class TelemetryProvider { Tosu, StreamCompanion };
class TosuPoller {
  struct Impl;
  std::unique_ptr<Impl> impl;
public:
  TosuPoller();
  ~TosuPoller();
  void configure(bool enabled,int port,TelemetryProvider provider=TelemetryProvider::Tosu,bool include_map=false);
  std::optional<TosuSnapshot> snapshot()const;
};
}
