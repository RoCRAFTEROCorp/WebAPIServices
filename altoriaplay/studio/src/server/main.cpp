#include "server/dedicated_server.hpp"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

namespace { volatile std::sig_atomic_t g_running=1; void stop_server(int){g_running=0;} }

int main(int argc,char** argv){
    std::string place;int port=27015;float tickRate=60.0f;bool validateOnly=false;
    for(int i=1;i<argc;++i){const std::string arg=argv[i];if(arg=="--place"&&i+1<argc)place=argv[++i];else if(arg=="--port"&&i+1<argc)port=std::atoi(argv[++i]);else if(arg=="--tick-rate"&&i+1<argc)tickRate=std::strtof(argv[++i],nullptr);else if(arg=="--validate")validateOnly=true;else if(arg=="--help"){std::cout<<"AltoriaPlay dedicated place server\n  --place FILE.atpf --port 27015 --tick-rate 60 [--validate]\n";return 0;}else{std::cerr<<"Unknown or incomplete argument: "<<arg<<"\n";return 2;}}
    if(place.empty()){std::cerr<<"--place FILE.atpf is required\n";return 2;}
    altoria::server::DedicatedServer server;std::string error;if(!server.load_place(place,error)){std::cerr<<"Place load failed: "<<error<<"\n";return 1;}
    if(validateOnly){std::cout<<"Valid place: "<<server.document().name<<" ("<<server.document().instances.size()<<" instances)\n";return 0;}
    if(port<1||port>65535){std::cerr<<"Port must be between 1 and 65535\n";return 2;}
    altoria::server::DedicatedServerConfig config;config.port=static_cast<uint16_t>(port);config.tick_rate=tickRate;
    if(!server.start(config,error)){std::cerr<<"Server start failed: "<<error<<"\n";return 1;}
    std::signal(SIGINT,stop_server);std::signal(SIGTERM,stop_server);
    std::cout<<"AltoriaPlay server for '"<<server.document().name<<"' listening on TCP/UDP backend port "<<port<<" using "<<server.network_backend()<<".\n";
    const auto frame=std::chrono::duration<double>(1.0/static_cast<double>(tickRate));auto previous=std::chrono::steady_clock::now();
    while(g_running){const auto now=std::chrono::steady_clock::now();const float dt=std::chrono::duration<float>(now-previous).count();previous=now;server.tick(dt);std::this_thread::sleep_for(frame);}
    server.shutdown();std::cout<<"Server stopped. Ticks: "<<server.stats().ticks<<"\n";return 0;
}
