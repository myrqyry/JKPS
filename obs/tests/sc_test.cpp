#include "stream_companion.hpp"
#include <iostream>
#include <cstdlib>
#include <chrono>
#include <thread>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  ScTokens game;
  auto g=game.apply(R"({"osuIsRunning":1,"status":8,"gameMode":"Taiko"})");
  check(g&&g->context==GameContext{Activity::watching,1},"SC state and mode");
  g=game.apply(R"({"combo":3})");
  check(g&&g->context==GameContext{Activity::watching,1},"SC delta retains mode");
  check(!game.apply(R"({"osuIsRunning":0})"),"stopped game invalidates state");
  check(!game.apply(R"({"osuIsRunning":1})"),"restart waits for status");
  g=game.apply(R"({"status":32,"gameMode":"Mania"})");
  check(g&&g->context==GameContext{Activity::results,3},"fresh results");
  ScTokens split;
  check(!split.apply(R"({"titleRoman":"Split title","acc":97,"mapid":5})"),"initial delta waits for status");
  auto initial=split.apply(R"({"status":2,"combo":1})");
  check(initial && initial->title=="Split title" && initial->accuracy==97,"initial metadata before status is retained");
  check(!split.apply(R"({"status":"bad"})"),"invalid status invalidates session state");
  check(!split.apply(R"({"combo":2})"),"wait for a fresh valid status");
  initial=split.apply(R"({"status":1})");
  check(initial && !initial->playing && !initial->combo && initial->title.empty(),"invalid status clears old metadata");
  ScTokens tokens;
  check(!tokens.apply(R"({"combo":9})"),"wait for initial status");
  auto t=tokens.apply(R"({"status":2,"mapid":12,"titleRoman":"Song","artistRoman":"Artist","acc":98.5,"combo":42,"ppIfMapEndsNow":123,"unstableRate":90,"hitErrors":[-20,15],"time":10,"totaltime":40000,"currentBpm":180,"mods":"HD"})");
  check(t && t->playing && t->title=="Song" && t->accuracy==98.5 && t->progress==.25 && t->errors.size()==2 && t->mods=="HD","initial token snapshot");
  t=tokens.apply(R"({"combo":43,"hitErrors":[-20,15,0]})");
  check(t && t->combo==43 && t->title=="Song" && t->accuracy==98.5 && t->errors.size()==3,"delta cache");
  t=tokens.apply(R"({"status":1})");
  check(t && !t->playing && !t->combo && t->errors.empty(),"menu clears play values");
  t=tokens.apply(R"({"status":2,"time":0})");
  check(t && t->playing && !t->accuracy && t->errors.empty(),"new play does not reuse old metrics");
  t=tokens.apply(R"({"combo":100,"time":20,"hitErrors":[20]})");
  t=tokens.apply(R"({"time":1,"combo":1})");
  check(t && t->combo==1 && t->errors.empty(),"retry clears old errors");
  t=tokens.apply(R"({"mapid":13,"time":0})");
  check(t && t->title=="Song" && !t->combo && t->progress==0,"map transition clears play but retains unchanged metadata");
  t=tokens.apply(R"({"acc":99,"hitErrors":[null,"bad",999999,-14]})");
  check(t && t->accuracy==99 && t->errors.size()==1 && t->errors[0]==-14,"reject malformed fields");
  check(!tokens.apply("not json"),"invalid message");
  if(auto* port=std::getenv("JKPS_SC_TEST_PORT")){
    using namespace std::chrono_literals;
    TosuPoller poller;
    poller.configure(true,std::stoi(port),TelemetryProvider::StreamCompanion);
    bool merged=false;
    for(int i=0;i<80;++i){
      auto next=poller.snapshot();
      if(next && next->combo==43 && next->title=="Fixture song" && next->errors.size()==2){merged=true;break;}
      std::this_thread::sleep_for(25ms);
    }
    check(merged,"real token subscription and delta merge");
    for(int i=0;i<150 && poller.snapshot();++i)std::this_thread::sleep_for(25ms);
    check(!poller.snapshot(),"WebSocket EOF clears telemetry");
    poller.configure(false,std::stoi(port),TelemetryProvider::StreamCompanion);
  }
  std::cout<<"SC delta, status, retry, map and invalid field checks PASS\n";
}
