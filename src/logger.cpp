#include "logger.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstring>
namespace sunward::log {
namespace {
constexpr size_t capacity=128, line_capacity=5600;
struct Line { DWORD size=0; char data[line_capacity]; };
struct Logger {
    std::mutex mutex;
    std::condition_variable cv;
    std::array<Line,capacity> queue{};
    size_t head=0,count=0;
    bool running=false;
    HANDLE file=INVALID_HANDLE_VALUE;
    std::thread worker;
    std::atomic<uint64_t> dropped{0};
};
Logger& state(){ static auto* s=new Logger;return *s; }
void write_all(HANDLE file,const char* data,DWORD size){
    while(size){DWORD n=0;if(!WriteFile(file,data,size,&n,nullptr)||!n)break;data+=n;size-=n;}
}
void consume(Logger& s){
    std::array<char,16*line_capacity> batch{};
    for(;;){
        size_t bytes=0;
        {
            std::unique_lock<std::mutex> lock(s.mutex);
            s.cv.wait(lock,[&]{return s.count||!s.running;});
            if(!s.count&&!s.running)break;
            for(size_t n=0;n<16&&s.count;++n){
                auto& line=s.queue[s.head];
                std::memcpy(batch.data()+bytes,line.data,line.size);
                bytes+=line.size;s.head=(s.head+1)%capacity;--s.count;
            }
        }
        // Never hold producer lock while performing disk I/O.
        write_all(s.file,batch.data(),static_cast<DWORD>(bytes));
    }
    const auto lost=s.dropped.load(std::memory_order_relaxed);
    if(lost){char text[128]{};int n=sprintf_s(text,"[Script Hook VI] dropped %llu log messages\r\n",static_cast<unsigned long long>(lost));if(n>0)write_all(s.file,text,static_cast<DWORD>(n));}
}
}
void open(const std::filesystem::path& game_root){
    const auto path=game_root/L"ScriptHookVI.log";
    auto& s=state();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.file=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
        nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(s.file==INVALID_HANDLE_VALUE)return;
    s.head=s.count=0;s.dropped.store(0);s.running=true;
    try{s.worker=std::thread([&s]{consume(s);});}
    catch(...){s.running=false;CloseHandle(s.file);s.file=INVALID_HANDLE_VALUE;}
}
void close(){
    auto& s=state();
    {std::lock_guard<std::mutex> lock(s.mutex);s.running=false;}
    s.cv.notify_one();
    if(s.worker.joinable())s.worker.join();
    if(s.file!=INVALID_HANDLE_VALUE){CloseHandle(s.file);s.file=INVALID_HANDLE_VALUE;}
}
void __cdecl message(const wchar_t* text){
    try{
        if(IsDebuggerPresent())OutputDebugStringW(text?text:L"(null)");
        SYSTEMTIME now{};GetSystemTime(&now);
        wchar_t clean[1025]{};
        if(text) for(size_t i=0;i<1024&&text[i];++i){
            const auto c=text[i];
            clean[i]=(c<32||c==127||c==0x2028||c==0x2029)?L' ':c;
        }
        wchar_t line[1400]{};
        _snwprintf_s(line,_countof(line),_TRUNCATE,L"%04u-%02u-%02uT%02u:%02u:%02uZ [%lu:%lu] %.1024ls\r\n",
            now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond,GetCurrentProcessId(),GetCurrentThreadId(),text?clean:L"(null)");
        char utf8[line_capacity]{};
        int n=WideCharToMultiByte(CP_UTF8,0,line,-1,utf8,sizeof(utf8),nullptr,nullptr);
        if(n<=1)return;
        auto& s=state();
        {std::lock_guard<std::mutex> lock(s.mutex);
            if(!s.running)return;
            if(s.count==capacity){s.dropped.fetch_add(1,std::memory_order_relaxed);return;}
            auto& dst=s.queue[(s.head+s.count)%capacity];dst.size=static_cast<DWORD>(n-1);
            std::memcpy(dst.data,utf8,dst.size);++s.count;
        }
        s.cv.notify_one();
    }catch(...){}
}
void record(const SunwardModuleInfoV1& r,const wchar_t* reason){
    wchar_t text[512]{};
    _snwprintf_s(text,_countof(text),_TRUNCATE,L"%ls: %ls (Win32=%u, init=%d)",r.name,reason,r.win32_error,r.init_status);
    message(text);
}
}
