#include "sunward_script_hook.h"
#include "../src/console/commands.h"
#include <fstream>
#include <windows.h>
#include <filesystem>
#include <iostream>
#include <string>
#include "console_capture.h"
using sunward::console::Command;
using sunward::console::parse;
namespace fs=std::filesystem;
#define CHECK(x) do { if(!(x)){std::cerr<<"FAIL: " #x "\n";return 1;} }while(0)
int wmain(int argc,wchar_t** argv){
    CHECK(argc==1 || argc==2);
    const bool interactive=argc==2 && std::wstring(argv[1])==L"--interactive";
    const bool capture=argc==2 && !interactive;
    CHECK(parse(L"  HELP\t")==Command::Help);
    CHECK(parse(L"?")==Command::Help);
    CHECK(parse(L"cls")==Command::Clear);
    CHECK(parse(L"status")==Command::Status);
    CHECK(parse(L"scripts")==Command::Scripts);
    CHECK(parse(L"api")==Command::Api);
    CHECK(parse(L"input")==Command::Input);
    CHECK(parse(L"mem")==Command::Memory);
    CHECK(parse(L"uptime")==Command::Uptime);
    CHECK(parse(L"version")==Command::Version);
    CHECK(parse(L"history")==Command::History);
    CHECK(parse(L"hist")==Command::History);
    CHECK(parse(L"exit")==Command::Close);
    CHECK(parse(L" \t")==Command::Empty);
    CHECK(parse(L"help extra")==Command::Unknown);
    auto root=fs::temp_directory_path()/(L"sunward-console-test-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));
    WNDCLASSW game_class{};
    game_class.lpfnWndProc=DefWindowProcW;
    game_class.hInstance=GetModuleHandleW(nullptr);
    game_class.lpszClassName=L"sgaWindowClass";
    if(!RegisterClassW(&game_class))CHECK(GetLastError()==ERROR_CLASS_ALREADY_EXISTS);
    HWND game=CreateWindowExW(0,L"sgaWindowClass",L"Console Probe Game",
        WS_OVERLAPPEDWINDOW|WS_VISIBLE,100,100,960,640,nullptr,nullptr,
        GetModuleHandleW(nullptr),nullptr);
    CHECK(game!=nullptr);
    if(interactive){
        ShowWindow(game,SW_SHOW);
        SetForegroundWindow(game);
        for(int i=0;i<100 && GetForegroundWindow()!=game;++i)Sleep(10);
        if(GetForegroundWindow()!=game){
            DestroyWindow(game);
            UnregisterClassW(L"sgaWindowClass",GetModuleHandleW(nullptr));
            std::error_code e;fs::remove_all(root,e);
            std::cout<<"SKIP: desktop did not grant foreground to the test window; no keyboard input sent\n";
            return 77;
        }
    }
    struct Cleanup{fs::path p;~Cleanup(){std::error_code e;fs::remove_all(p,e);}}cleanup{root};
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_OK);
    CHECK(SunwardHookLoadedCount()==0);
    HWND first=FindWindowW(L"SunwardDeveloperConsoleV1",nullptr);
    CHECK(first!=nullptr);
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    CHECK(!IsWindow(first));
    // A stale legacy ASI is ignored, not mapped and never counted.
    {std::ofstream f(root/L"scripts"/L"SunwardDeveloperConsole.asi");f<<"legacy fixture";}
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_OK);
    CHECK(SunwardHookLoadedCount()==0);
    CHECK(GetModuleHandleW(L"SunwardDeveloperConsole.asi")==nullptr);
    HWND console=FindWindowW(L"SunwardDeveloperConsoleV1",nullptr);
    CHECK(console!=nullptr);
    const LONG_PTR exstyle=GetWindowLongPtrW(console,GWL_EXSTYLE);
    CHECK((exstyle&WS_EX_NOACTIVATE)!=0);
    CHECK((exstyle&WS_EX_TRANSPARENT)!=0);
    CHECK(GetForegroundWindow()!=console);
    if(interactive)CHECK(GetForegroundWindow()==game);
    CHECK(!IsWindowVisible(console));
    HWND output=nullptr,input=nullptr,child=nullptr;
    while((child=FindWindowExW(console,child,L"EDIT",nullptr))!=nullptr){
        if(GetWindowLongPtrW(child,GWL_STYLE)&ES_READONLY)output=child;else input=child;
    }
    CHECK(input&&output);
    HWND canvas=FindWindowExW(console,nullptr,L"SunwardConsoleOutputV1",nullptr);
    CHECK(canvas && (GetWindowLongPtrW(canvas,GWL_STYLE)&WS_VISIBLE));
    CHECK(!(GetWindowLongPtrW(output,GWL_STYLE)&WS_VISIBLE));
    CHECK(!(GetWindowLongPtrW(input,GWL_STYLE)&WS_VISIBLE));
    auto run=[&](const wchar_t* command,const wchar_t* expected){
        SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(command));
        SendMessageW(console,WM_APP+1,0,0);
        wchar_t text[16384]{};
        SendMessageW(output,WM_GETTEXT,16384,reinterpret_cast<LPARAM>(text));
        return std::wstring(text).find(expected)!=std::wstring::npos;
    };
    CHECK(run(L"help",L"help | clear"));
    CHECK(run(L"status",L"Runtime PID:"));
    CHECK(run(L"scripts",L"Managed ASI: 0 loaded / 0 discovered"));
    CHECK(run(L"api",L"Game version: UNKNOWN"));
    CHECK(run(L"input",L"GameInput sample observations: 0"));
    CHECK(run(L"status",L"Hook completed ticks:"));
    CHECK(run(L"status",L"input source:"));
    CHECK(run(L"memory",L"Private commit:"));
    CHECK(run(L"uptime",L"Console uptime:"));
    CHECK(run(L"version",L"Developer Console 0.4.15"));
    CHECK(run(L"history",L"Recent commands:"));
    CHECK(run(L"bogus",L"Unknown command."));
    wchar_t current[513]{};
    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"b"));
    SendMessageW(input,EM_SETSEL,1,1);
    SendMessageW(console,WM_APP+2,VK_UP,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"bogus");
    SendMessageW(console,WM_APP+2,VK_DOWN,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"b");
    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"sta"));
    SendMessageW(input,EM_SETSEL,3,3);
    SendMessageW(console,WM_APP+2,VK_UP,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"status");
    SendMessageW(console,WM_APP+2,VK_DOWN,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"sta");

    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"VER --flag"));
    SendMessageW(input,EM_SETSEL,3,3);
    SendMessageW(input,EM_SETSEL,3,3);
    SendMessageW(console,WM_APP+2,VK_TAB,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"version --flag");

    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"s"));
    SendMessageW(input,EM_SETSEL,1,1);
    SendMessageW(input,EM_SETSEL,1,1);
    SendMessageW(console,WM_APP+2,VK_TAB,0);
    wchar_t matches[16384]{};
    SendMessageW(output,WM_GETTEXT,16384,reinterpret_cast<LPARAM>(matches));
    CHECK(std::wstring(matches).find(L"Commands:  status  scripts")!=std::wstring::npos);
    SendMessageW(console,WM_APP+2,VK_TAB,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"status");
    SendMessageW(console,WM_APP+2,VK_TAB,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"scripts");
    SendMessageW(console,WM_APP+2,VK_TAB,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"status");
    SendMessageW(console,WM_APP+2,VK_TAB,MAKELPARAM(0,2));
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"scripts");

    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"draft"));
    SendMessageW(input,EM_SETSEL,5,5);
    SendMessageW(console,WM_APP+2,VK_UP,0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"draft");
    SendMessageW(console,WM_APP+2,VK_PRIOR,0);
    SendMessageW(console,WM_APP+2,VK_NEXT,0);
    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""));
    SendMessageW(console,WM_APP+3,L'z',0);
    SendMessageW(input,WM_GETTEXT,513,reinterpret_cast<LPARAM>(current));
    CHECK(std::wstring(current)==L"z");
    SendMessageW(input,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L""));
    // Real keyboard input: the game stays foreground, the overlay never activates,
    // and the mouse capture remains empty while command entry is in progress.
    if(interactive){
    auto send_key=[&](WORD vk,bool release=false){
        if(GetForegroundWindow()!=game){
            std::cerr<<"FAIL: game test window lost foreground; no further keyboard input sent\n";
            return false;
        }
        INPUT in{};in.type=INPUT_KEYBOARD;const UINT mapped_scan=MapVirtualKeyW(vk,MAPVK_VK_TO_VSC_EX);
        in.ki.wScan=static_cast<WORD>(mapped_scan&0xff);
        in.ki.dwFlags=KEYEVENTF_SCANCODE|(release?KEYEVENTF_KEYUP:0)|((vk==VK_UP||vk==VK_DOWN||vk==VK_LEFT||vk==VK_RIGHT||vk==VK_HOME||vk==VK_END||vk==VK_PRIOR||vk==VK_NEXT||vk==VK_INSERT||vk==VK_DELETE)?KEYEVENTF_EXTENDEDKEY:0);
        const UINT sent=SendInput(1,&in,sizeof(in)); if(sent!=1) std::cerr<<"SendInput failed vk="<<vk<<" release="<<release<<" error="<<GetLastError()<<" foreground="<<GetForegroundWindow()<<" game="<<game<<" visible="<<IsWindowVisible(console)<<"\\n"; return sent==1;
    };
    auto tap=[&](WORD vk){return send_key(vk,false)&&send_key(vk,true);};
    auto type_text=[&](const std::wstring& value){
        for(wchar_t ch:value){
            const SHORT mapped=(ch>=L'a'&&ch<=L'z')?static_cast<SHORT>(L'A'+ch-L'a'):-1;
            if(mapped==-1)return false;
            const BYTE modifiers=HIBYTE(mapped);
            if((modifiers&1)&&!send_key(VK_SHIFT,false))return false;
            if((modifiers&2)&&!send_key(VK_CONTROL,false))return false;
            if((modifiers&4)&&!send_key(VK_MENU,false))return false;
            const bool ok=tap(LOBYTE(mapped));
            if(!ok)std::cerr<<"SendInput failed for vk "<<static_cast<int>(LOBYTE(mapped))<<"\\n";
            if(modifiers&4)send_key(VK_MENU,true);
            if(modifiers&2)send_key(VK_CONTROL,true);
            if(modifiers&1)send_key(VK_SHIFT,true);
            if(!ok)return false;
        }
        return true;
    };
    auto wait_input=[&](const std::wstring& expected){
        for(int i=0;i<80;++i){
            wchar_t value[513]{};
            GetWindowTextW(input,value,513);
            if(std::wstring(value)==expected)return true;
            Sleep(10);
        }
        return false;
    };
    CHECK(tap(VK_OEM_3));
    for(int i=0;i<80 && !IsWindowVisible(console);++i)Sleep(10);
    CHECK(IsWindowVisible(console));
    CHECK(GetForegroundWindow()==game);
    CHECK(SendMessageW(console,WM_APP+5,0,0)==TRUE);
    CHECK(type_text(L"ver"));
    CHECK(wait_input(L"ver"));
    CHECK(tap(VK_TAB));
    CHECK(wait_input(L"version"));
    CHECK(tap(VK_RETURN));
    for(int i=0;i<80;++i){
        wchar_t transcript[16384]{};
        SendMessageW(output,WM_GETTEXT,16384,reinterpret_cast<LPARAM>(transcript));
        if(std::wstring(transcript).find(L"Developer Console 0.4.15")!=std::wstring::npos)break;
        Sleep(10);
    }
    wchar_t transcript[16384]{};
    SendMessageW(output,WM_GETTEXT,16384,reinterpret_cast<LPARAM>(transcript));
    CHECK(std::wstring(transcript).find(L"Developer Console 0.4.15")!=std::wstring::npos);
    CHECK(type_text(L"hel"));
    CHECK(wait_input(L"hel"));
    CHECK(tap(VK_UP));
    CHECK(wait_input(L"help"));
    CHECK(tap(VK_DOWN));
    CHECK(wait_input(L"hel"));
    CHECK(GetForegroundWindow()==game);
    CHECK(SendMessageW(console,WM_APP+5,0,0)==TRUE);
    CHECK(tap(VK_ESCAPE));
    for(int i=0;i<80 && IsWindowVisible(console);++i)Sleep(10);
    CHECK(!IsWindowVisible(console));
    CHECK(GetForegroundWindow()==game);

    } // interactive keyboard contract; no SendInput in the deterministic test.
    fs::path captures;
    if(capture){captures=argv[1];fs::create_directories(captures);}
    CHECK(console_capture(console,canvas,input,900,420,captures.empty()?fs::path{}:captures/L"console-900x420.bmp"));
    std::uint64_t latest=0,older=0,restored=0;
    CHECK(console_capture(console,canvas,input,900,420,{},&latest));
    SendMessageW(console,WM_APP+2,VK_PRIOR,0);
    CHECK(console_capture(console,canvas,input,900,420,{},&older));
    CHECK(latest!=older);
    SendMessageW(console,WM_APP+2,VK_NEXT,0);
    CHECK(console_capture(console,canvas,input,900,420,{},&restored));
    CHECK(latest==restored);
    DWORD before=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    for(int i=0;i<20;++i)CHECK(console_capture(console,canvas,input,900,420));
    CHECK(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=before+2);
    CHECK(console_capture(console,canvas,input,1120,520,captures.empty()?fs::path{}:captures/L"console-1120x520.bmp"));
    CHECK(console_capture(console,canvas,input,320,220,captures.empty()?fs::path{}:captures/L"console-320x220.bmp"));
    SendMessageW(input,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);
    CHECK(console_capture(console,canvas,input,320,220));
    SendMessageW(input,WM_MOUSEWHEEL,MAKEWPARAM(MK_SHIFT,static_cast<WORD>(-WHEEL_DELTA)),0);
    CHECK(console_capture(console,canvas,input,320,220));
    CHECK(run(L"clear",L""));
    CHECK(SendMessageW(output,WM_GETTEXTLENGTH,0,0)==0);
    CHECK(console_capture(console,canvas,input,900,420,captures.empty()?fs::path{}:captures/L"console-cleared.bmp"));
    CHECK(run(L"help",L"help | clear"));
    CHECK(run(L"close",L"> close"));
    CHECK(!IsWindowVisible(console));
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    CHECK(!IsWindow(console));
    CHECK(SunwardHookLoadedCount()==0);
    CHECK(SunwardHookInitialize(root.c_str())==SUNWARD_OK);
    HWND restarted=FindWindowW(L"SunwardDeveloperConsoleV1",nullptr);
    CHECK(restarted && !IsWindowVisible(restarted));
    CHECK(SunwardHookShutdown()==SUNWARD_OK);
    CHECK(!IsWindow(restarted));
    DestroyWindow(game);
    UnregisterClassW(L"sgaWindowClass",GetModuleHandleW(nullptr));
    std::cout<<"Console parser, native GDI paint, history, resource lifetime and reload PASS\n";
    return 0;
}
