#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <memory>
namespace jkps {
struct TosuSnapshot {
  bool playing=false;
  std::string title,artist,mods;
  std::optional<double> accuracy,combo,pp,ur,bpm,progress;
  std::vector<double> errors;
  bool operator==(const TosuSnapshot&)const=default;
};
std::optional<TosuSnapshot> parse_tosu(std::string_view json);
std::optional<TosuSnapshot> fetch_tosu(int port);
enum class TelemetryProvider { Tosu, StreamCompanion };
class TosuPoller {
  struct Impl;
  std::unique_ptr<Impl> impl;
public:
  TosuPoller();
  ~TosuPoller();
  void configure(bool enabled,int port,TelemetryProvider provider=TelemetryProvider::Tosu);
  std::optional<TosuSnapshot> snapshot()const;
};
}
