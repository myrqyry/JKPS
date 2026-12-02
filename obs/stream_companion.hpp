#pragma once
#include "tosu.hpp"
#include <functional>
namespace jkps {
class ScTokens {
  std::optional<TosuSnapshot> state;
  bool status_known=false;
  std::optional<bool> running;
  std::string background_hash;
  std::optional<double> map_id,time,total_time;
public:
  std::optional<TosuSnapshot> apply(std::string_view message);
};
void run_sc_session(int port,bool include_map,const std::function<bool()>& cancelled,
                    const std::function<void(std::optional<TosuSnapshot>)>& publish);
}
