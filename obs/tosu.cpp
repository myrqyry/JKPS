#include "tosu.hpp"
#include "local_http.hpp"
#include <QCryptographicHash>
#include "stream_companion.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <curl/curl.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <chrono>
namespace jkps {
std::optional<TosuSnapshot> parse_tosu(std::string_view json,bool include_map){
  if(json.size()>2*1024*1024)return {};
  QJsonParseError err;
  auto doc=QJsonDocument::fromJson(QByteArray(json.data(),qsizetype(json.size())),&err);
  if(err.error!=QJsonParseError::NoError || !doc.isObject())return {};
  auto root=doc.object(),state=root.value("state").toObject();
  if(!state.value("number").isDouble())return {};
  const auto raw=state.value("number").toDouble(-1);
  if(!std::isfinite(raw)||raw!=std::floor(raw)||raw<0||raw>1000)return {};
  TosuSnapshot s;s.playing=int(raw)==2;s.context.activity=tosu_activity(int(raw));
  auto mode=[&](QJsonObject o){
    auto v=o.value("mode").toObject().value("number");
    double n=v.toDouble(-1);return n>=0&&n<=3&&std::floor(n)==n?int(n):-1;
  };
  if(s.playing)s.context.mode=mode(root.value("play").toObject());
  else if(s.context.activity==Activity::results){
    s.context.mode=mode(root.value("resultsScreen").toObject());
    if(s.context.mode<0)s.context.mode=mode(root.value("resultScreen").toObject());
  }else s.context.mode=mode(root.value("settings").toObject());
  auto map=root.value("beatmap").toObject();
  s.title=map.value("title").toString().left(180).toStdString();
  s.artist=map.value("artist").toString().left(180).toStdString();
  s.difficulty=map.value("version").toString().left(180).toStdString();
  auto checksum=map.value("checksum").toString().left(128);
  if(!checksum.isEmpty()||!s.title.empty()){
    QJsonArray identity{checksum,map.value("id"),map.value("set"),QString::fromStdString(s.title),QString::fromStdString(s.artist),QString::fromStdString(s.difficulty),
      root.value("files").toObject().value("background")};
    s.art_key=QCryptographicHash::hash(QJsonDocument(identity).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex().toStdString();
  }
  auto number=[](QJsonValue v,double min,double max)->std::optional<double>{
    if(!v.isDouble())return {};
    double n=v.toDouble();return std::isfinite(n)&&n>=min&&n<=max?std::optional<double>(n):std::nullopt;
  };
  s.bpm=number(map.value("stats").toObject().value("bpm").toObject().value("common"),1,2000);
  auto time=map.value("time").toObject();
  auto live=number(time.value("live"),-600000,100000000),last=number(time.value("lastObject"),1,100000000);
  s.map_length_ms=last;
  auto graph=root.value("performance").toObject().value("graph").toObject();
  auto axis=graph.value("xaxis").toArray();auto series=graph.value("series").toArray();
  if(include_map && axis.size()<=65536 && series.size()<=32){
    std::vector<std::optional<double>> peak(size_t(axis.size()));
    for(const auto& item:series){
      auto a=item.toObject().value("data").toArray();if(a.size()!=axis.size())continue;
      for(qsizetype i=0;i<a.size();++i)
        if(auto v=number(a.at(i),0,100000000);v&&(!peak[size_t(i)]||*v>*peak[size_t(i)]))peak[size_t(i)]=v;
    }
    for(qsizetype i=0;i<axis.size();++i)
      if(auto t=number(axis.at(i),0,100000000);t&&peak[size_t(i)])s.strain.push_back({*t,*peak[size_t(i)]});
    normalize_strain(s.strain);
  }
  if(!s.playing)return s;
  s.map_time_ms=live;
  auto play=root.value("play").toObject();
  s.accuracy=number(play.value("accuracy"),0,100);s.combo=number(play.value("combo").toObject().value("current"),0,10000000);
  s.pp=number(play.value("pp").toObject().value("current"),0,10000000);s.ur=number(play.value("unstableRate"),0,100000);
  if(live&&last)s.progress=std::clamp(*live / *last,0.,1.);
  auto arr=play.value("hitErrorArray").toArray();
  for(qsizetype i=std::max<qsizetype>(0,arr.size()-64);i<arr.size();++i)
    if(auto n=number(arr.at(i),-2000,2000))s.errors.push_back(*n);
  return s;
}
static size_t receive(char* p,size_t size,size_t nmemb,void* context){
  auto& buf=*static_cast<std::string*>(context);
  const auto n=size*nmemb;
  if(n>2*1024*1024-buf.size())return 0;
  try{buf.append(p,n);return n;}catch(...){return 0;}
}
std::optional<TosuSnapshot> fetch_tosu(int port,bool include_map){
  if(port<1||port>65535)return {};
  if(!initialize_curl())return {};
  std::unique_ptr<CURL,decltype(&curl_easy_cleanup)> curl(curl_easy_init(),curl_easy_cleanup);
  if(!curl)return {};
  std::string body,url="http://127.0.0.1:"+std::to_string(port)+"/json/v2";
  auto* h=curl.get();
  curl_easy_setopt(h,CURLOPT_URL,url.c_str());curl_easy_setopt(h,CURLOPT_PROXY,"");
  curl_easy_setopt(h,CURLOPT_FOLLOWLOCATION,0L);curl_easy_setopt(h,CURLOPT_NOSIGNAL,1L);
  curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT_MS,150L);curl_easy_setopt(h,CURLOPT_TIMEOUT_MS,350L);
  curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,receive);curl_easy_setopt(h,CURLOPT_WRITEDATA,&body);
  if(curl_easy_perform(h)!=CURLE_OK)return {};
  long code=0;curl_easy_getinfo(h,CURLINFO_RESPONSE_CODE,&code);
  if(code!=200)return {};
  return parse_tosu(body,include_map);
}
struct TosuPoller::Impl {
  mutable std::mutex mutex;
  std::condition_variable cv;
  bool enabled=false,stopping=false,include_map=false;
  int port=24050;
  TelemetryProvider provider=TelemetryProvider::Tosu;
  unsigned generation=0;
  std::optional<TosuSnapshot> latest;
  std::thread worker;
  ~Impl(){
    {std::lock_guard lock(mutex);stopping=true;cv.notify_all();}
    if(worker.joinable())worker.join();
  }
  void run(){
    std::unique_lock lock(mutex);
    while(!stopping){
      cv.wait(lock,[&]{return stopping||enabled;});if(stopping)break;
      auto g=generation;auto p=port;auto backend=provider;auto map=include_map;lock.unlock();
      if(backend==TelemetryProvider::StreamCompanion){
        run_sc_session(p,map,[&]{std::lock_guard guard(mutex);return stopping||g!=generation||!enabled;},
          [&](auto next){std::lock_guard guard(mutex);if(g==generation&&enabled)latest=std::move(next);});
        lock.lock();if(g==generation)latest.reset();
      }else{
        auto next=fetch_tosu(p,map);lock.lock();
        if(g==generation && enabled)latest=std::move(next);
      }
      cv.wait_for(lock,latest?std::chrono::milliseconds(200):std::chrono::milliseconds(1000),[&]{return stopping||g!=generation;});
    }
  }
};
TosuPoller::TosuPoller():impl(std::make_unique<Impl>()){}
TosuPoller::~TosuPoller()=default;
void TosuPoller::configure(bool enabled,int port,TelemetryProvider provider,bool include_map){
  std::lock_guard lock(impl->mutex);
  if(impl->enabled==enabled && impl->port==port && impl->provider==provider && impl->include_map==include_map)return;
  impl->enabled=enabled;impl->port=port;impl->provider=provider;impl->include_map=include_map;++impl->generation;impl->latest.reset();
  if(enabled&&!impl->worker.joinable())impl->worker=std::thread([p=impl.get()]{p->run();});
  impl->cv.notify_all();
}
std::optional<TosuSnapshot> TosuPoller::snapshot()const{
  std::lock_guard lock(impl->mutex);return impl->latest;
}
}
