#pragma once
#include <sys/socket.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#include <thread>
#include <atomic>
#include <string>
#include <stdexcept>
namespace jkps_test {
class HttpFixture {
  int fd=-1;
  std::atomic<bool> stop_flag=false;
  std::thread worker;
public:
  int port=0;
  std::atomic<int> requests{0},art_requests{0};
  explicit HttpFixture(std::string body,std::string art={}){
    fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0);
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    socklen_t n=sizeof addr;
    if(fd<0 || bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof addr)<0 ||
       getsockname(fd,reinterpret_cast<sockaddr*>(&addr),&n)<0 || listen(fd,4)<0){
      if(fd>=0)close(fd);throw std::runtime_error("loopback server setup");
    }
    port=ntohs(addr.sin_port);
    worker=std::thread([this,body=std::move(body),art=std::move(art)]{
      while(!stop_flag){
        pollfd p{fd,POLLIN,0};
        if(poll(&p,1,30)<=0)continue;
        int client=accept4(fd,nullptr,nullptr,SOCK_CLOEXEC);
        if(client<0)continue;
        timeval timeout{0,200000};setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
        char buffer[4096];auto len=recv(client,buffer,sizeof buffer,0);
        std::string_view request(buffer,len>0?size_t(len):0);
        bool metadata=request.starts_with("GET /json/v2 ");
        bool artwork=request.starts_with("GET /files/beatmap/background ")||request.starts_with("GET /backgroundImage ");
        if(metadata||artwork){
          if(metadata)++requests;else ++art_requests;
          auto& payload=metadata?body:art;
          std::string response="HTTP/1.1 200 OK\r\nContent-Type: "+std::string(metadata?"application/json":"image/png")+"\r\nConnection: close\r\nContent-Length: "+std::to_string(payload.size())+"\r\n\r\n"+payload;
          send(client,response.data(),response.size(),MSG_NOSIGNAL);
        }
        close(client);
      }
    });
  }
  void stop(){stop_flag=true;if(worker.joinable())worker.join();if(fd>=0)close(fd);fd=-1;}
  ~HttpFixture(){stop();}
};
inline std::string artwork_png(){
  static constexpr unsigned char png[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,32,0,0,0,18,8,2,0,0,0,181,170,75,5,0,0,0,31,73,68,65,84,120,156,99,184,163,145,66,83,196,48,106,193,168,5,163,22,140,90,48,106,193,168,5,244,176,0,0,240,183,42,46,192,65,143,68,0,0,0,0,73,69,78,68,174,66,96,130};
  return std::string(reinterpret_cast<const char*>(png),sizeof png);
}
inline const char* example=R"({"state":{"number":2,"name":"Playing"},"beatmap":{"title":"Test","artist":"Artist","time":{"live":500,"lastObject":2000},"stats":{"bpm":{"common":180}}},"play":{"accuracy":98.5,"combo":{"current":42},"pp":{"current":123.4},"unstableRate":90,"hitErrorArray":[-75,75]},"performance":{"graph":{"xaxis":[0,500,1000,1500,2000],"series":[{"name":"aim","data":[1,5,2,4,1]}]}}})";
}
