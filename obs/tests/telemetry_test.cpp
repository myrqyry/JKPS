#include "tosu.hpp"
#include "http_fixture.hpp"
#include <chrono>
using namespace std::chrono_literals;
#include <iostream>
#include <stdexcept>
using namespace jkps;
void check(bool b,const char* m){if(!b)throw std::runtime_error(m);}
int main(){
  auto mode=parse_tosu(R"({"state":{"number":2},"play":{"mode":{"number":1}}})");
  check(mode&&mode->context==GameContext{Activity::playing,1},"tosu explicit gameplay mode");
  mode=parse_tosu(R"({"state":{"number":5},"settings":{"mode":{"number":2}}})");
  check(mode&&mode->context==GameContext{Activity::selection,2},"tosu selection mode");
  check(!parse_tosu(R"({"state":{"number":2.5}})"),"reject fractional status");
  auto t=parse_tosu(R"({"state":{"number":2,"name":"Playing"},"beatmap":{"title":"Test","artist":"Artist","time":{"live":500,"lastObject":2000},"stats":{"bpm":{"common":180}}},"play":{"accuracy":98.5,"combo":{"current":42},"pp":{"current":123.4},"unstableRate":90,"hitErrorArray":[-15,0,20]}})");
  check(t && t->playing && t->title=="Test" && t->combo==42 && t->accuracy==98.5 && t->errors.size()==3,"documented v2 payload");
  check(t->progress==.25 && t->errors[0]==-15 && t->errors[2]==20,"progress and signed errors");
  t=parse_tosu(R"({"state":{"number":0,"name":"Menu"},"play":{"hitErrorArray":[1]}})");
  check(t && !t->playing && t->errors.empty(),"menu never displays stale hit errors");
  check(!parse_tosu("oops") && !parse_tosu("{}") && !parse_tosu(R"({"state":{"number":"2"}})"),"invalid or incomplete payload");
  t=parse_tosu(R"({"state":{"number":2},"play":{"accuracy":"bad","hitErrorArray":[null,"1",100000,-50]}})");
  check(t && !t->accuracy && t->errors.size()==1 && t->errors[0]==-50,"missing or invalid fields stay absent");
  jkps_test::HttpFixture server(jkps_test::example);
  auto fetched=fetch_tosu(server.port);
  check(fetched && fetched->combo==42 && fetched->errors.size()==2,"actual HTTP request and response");
  TosuPoller poller;poller.configure(true,server.port);
  for(int i=0;i<50&&!poller.snapshot();++i)std::this_thread::sleep_for(20ms);
  check(poller.snapshot() && poller.snapshot()->accuracy==98.5,"background worker publishes real HTTP response");
  server.stop();
  for(int i=0;i<75&&poller.snapshot();++i)std::this_thread::sleep_for(20ms);
  check(!poller.snapshot(),"disconnect clears stale data");
  poller.configure(false,server.port);
  std::cout<<"tosu v2 parsing and real loopback HTTP PASS\n";
}
