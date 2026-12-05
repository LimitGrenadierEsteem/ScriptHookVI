#include "../src/logger.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>
#include <chrono>

namespace fs=std::filesystem;
#define CHECK(x) do{if(!(x)){std::cerr<<"FAIL " #x "\n";return 1;}}while(0)

int main(){
    auto root=fs::temp_directory_path()/(L"sunward-logger-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));
    struct Cleanup{fs::path p;~Cleanup(){std::error_code e;fs::remove_all(p,e);}}cleanup{root};

    constexpr unsigned threads=4, per_thread=2000;
    const auto file=root/L"ScriptHookVI.log";
    {
        std::ofstream stale(file,std::ios::binary);
        CHECK(bool(stale));
        stale<<"stale-session-marker\n";
    }

    sunward::log::open(root);
    auto start=std::chrono::steady_clock::now();
    std::vector<std::thread> writers;
    for(unsigned t=0;t<threads;++t)writers.emplace_back([=]{
        for(unsigned i=0;i<per_thread;++i)sunward::log::message(L"stress-probe");
    });
    for(auto& t:writers)t.join();
    auto producer_ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    sunward::log::close();

    std::ifstream in(file);
    CHECK(bool(in));
    uint64_t accepted=0,dropped=0;
    for(std::string line;std::getline(in,line);){
        if(line.find("stress-probe")!=std::string::npos)++accepted;
        auto at=line.find("dropped ");
        if(at!=std::string::npos)dropped+=std::stoull(line.substr(at+8));
        CHECK(line.find("stale-session-marker")==std::string::npos);
    }
    in.close();
    CHECK(accepted>0);
    CHECK(accepted+dropped==threads*per_thread);

    // Reopening the logger must truncate the previous session as well.
    sunward::log::open(root);
    sunward::log::message(L"reopen-probe");
    sunward::log::close();
    std::ifstream again(file);
    CHECK(bool(again));
    bool found=false,old_session=false;
    for(std::string line;std::getline(again,line);){
        if(line.find("reopen-probe")!=std::string::npos)found=true;
        if(line.find("stress-probe")!=std::string::npos ||
           line.find("stale-session-marker")!=std::string::npos)old_session=true;
    }
    CHECK(found&&!old_session);
    std::cout<<"messages="<<threads*per_thread<<" written="<<accepted
             <<" dropped="<<dropped<<" producer_wall_ms="<<producer_ms
             <<" overwrite=PASS\n";
    return 0;
}
