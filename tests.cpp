#define HOVERZOOM_TEST
#include "main.cpp"
#include <cassert>
#include <iostream>
#undef assert
#define assert(expr) do { if (!(expr)) { std::cerr<<"FAIL line "<<__LINE__<<" "<<#expr<<" win32="<<GetLastError()<<"\n"; std::exit(1); } } while(false)

BOOL CALLBACK collect(HMONITOR h,HDC,LPRECT,LPARAM data) {
    reinterpret_cast<std::vector<HMONITOR>*>(data)->push_back(h);
    return TRUE;
}

std::atomic<LONG> cursorX{800};
BOOL WINAPI testPosition(POINT* p) { *p={cursorX.load(),600}; return TRUE; }
std::atomic<float> observed{1};
std::atomic<int> observedX{0};
void observeFrame(Display& display) {
    float z=0; int x=0,y=0;
    auto h=MonitorFromPoint({800,600},MONITOR_DEFAULTTOPRIMARY);
    if (display.global) assert(MagGetFullscreenTransform(&z,&x,&y));
    else assert(display.get(h,&z,&x,&y));
    observedX=x;
    observed=z;
}

void exerciseRenderer() {
    cfg=parseConfig(readFile(L"hoverzoom.toml"));
    cfg.speed=1; cfg.hide=false; cfg.remember=false;
    consumed.reset(); active=false; dirty=false;
    ResetEvent(redraw);
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    auto desktop=GetThreadDesktop(GetCurrentThreadId());
    std::thread worker([desktop](){
        assert(SetThreadDesktop(desktop));
        render(testPosition);
    });
    Sleep(1100);
    auto level=[](){ return observed.load(); };
    auto start=Clock::now();
    assert(button(VK_F13,true));
    while(level()<=1 && Clock::now()-start<std::chrono::seconds(2)) SwitchToThread();
    double latency=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    Sleep(160);
    assert(level()==2 && observedX==400 && tracking);
    cursorX=600;
    SetEvent(redraw);
    Sleep(70);
    assert(observedX==300);
    assert(wheelDelta(120));
    Sleep(130);
    assert(level()==2.3f);
    assert(button(VK_F13,false));
    Sleep(180);
    assert(level()==1);
    for (bool single : {true,false}) {
        {
            std::lock_guard guard(stateLock);
            cfg.single=single;
            cfg.lockPosition=true;
            cfg.level=2;
            cfg.toggle=!single;
        }
        cursorX=800;
        assert(button(VK_F13,true));
        if (!single) assert(button(VK_F13,false));
        Sleep(170);
        assert(level()==2 && observedX==400 && !tracking);
        cursorX=600;
        SetEvent(redraw);
        Sleep(80);
        assert(observedX==400);
        assert(wheelDelta(120));
        Sleep(120);
        assert(level()==2.3f && observedX==offset(800,2.3));
        if (!single) assert(button(VK_F13,true));
        assert(button(VK_F13,false));
        Sleep(160);
        assert(level()==1);
        // A fresh activation must pick up the new mouse position.
        assert(button(VK_F13,true));
        Sleep(160);
        assert(observedX==offset(600,2.3));
        assert(button(VK_F13,false));
        if (!single) { assert(button(VK_F13,true)); assert(button(VK_F13,false)); }
        Sleep(160);
        assert(level()==1);
    }
    std::cout<<"PASS pointer following, fixed zoom, wheel anchoring and fresh anchors in both monitor modes\n";
    SetEvent(stopEvent);
    worker.join();
    std::cout<<"PASS renderer, first non-identity readback in "<<latency<<" ms, wheel and release\n";
}

void testMenu(const string& source) {
    cfg=parseConfig(source);
    HMENU menu=tray::makeMenu(cfg);
    assert(menu && GetMenuItemCount(menu)==14);
    wchar_t caption[64]{};
    assert(GetMenuStringW(menu,tray::Edit,caption,64,MF_BYCOMMAND));
    assert(std::wstring(caption)==L"&Edit Configurations");
    assert(!cfg.lockPosition && !(GetMenuState(menu,tray::LockPosition,MF_BYCOMMAND)&MF_CHECKED));
    auto legacy=source;
    auto pos=legacy.find("lock_position =");
    assert(pos!=string::npos);
    legacy.erase(pos,legacy.find('\n',pos)+1-pos);
    assert(!parseConfig(legacy).lockPosition);
    assert(parseConfig(withSetting(legacy,"lock_position","true")).lockPosition);
    assert(GetMenuItemID(menu,GetMenuItemCount(menu)-2)==tray::Restart);
    assert(GetMenuItemID(menu,GetMenuItemCount(menu)-1)==tray::Exit);
    assert(GetMenuState(menu,tray::Hold,MF_BYCOMMAND)&MF_CHECKED);
    assert(GetMenuState(menu,tray::PointerOnly,MF_BYCOMMAND)&MF_CHECKED);
    assert(GetMenuState(GetSubMenu(menu,0),tray::Level+2,MF_BYCOMMAND)&MF_CHECKED);
    assert(GetMenuState(GetSubMenu(menu,1),tray::Speed+1,MF_BYCOMMAND)&MF_CHECKED);
    DestroyMenu(menu);
    file=fs::path("build")/("menu-"+std::to_string(GetCurrentProcessId())+".toml");
    auto initial=string("# Custom settings\n")+source;
    { std::ofstream f(file,std::ios::binary); f<<initial; }
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    std::thread writer(settingsWorker,initial);
    tray::change(tray::Toggle);
    tray::change(tray::PointerOnly);
    tray::change(tray::LockPosition);
    tray::change(tray::Hide);
    tray::change(tray::Wheel);
    tray::change(tray::Speed+2);
    tray::change(tray::Level+4);
    tray::command(nullptr,tray::Restart);
    assert(tray::restartRequested && WaitForSingleObject(stopEvent,0)==WAIT_OBJECT_0);
    writer.join();
    auto result=readFile(file);
    auto saved=parseConfig(result);
    assert(saved.toggle && !saved.single && saved.hide && !saved.wheel && saved.lockPosition);
    assert(saved.level==3 && saved.speed==0.75);
    assert(result.find("# Custom settings\n")==0 && result.find("# Updated automatically")!=string::npos);
    assert(saved.triggers[0].vk==VK_F13 && saved.duration==95);
    assert(!configError && menuEdits.empty());
    tray::command(nullptr,tray::Exit);
    assert(!tray::restartRequested);
    menu=tray::makeMenu(saved);
    assert(GetMenuState(menu,tray::Toggle,MF_BYCOMMAND)&MF_CHECKED);
    assert(GetMenuState(menu,tray::Hide,MF_BYCOMMAND)&MF_CHECKED);
    assert(GetMenuState(menu,tray::LockPosition,MF_BYCOMMAND)&MF_CHECKED);
    DestroyMenu(menu);
    fs::remove(file);
    CloseHandle(stopEvent);
    cfg=parseConfig(source);
    std::cout<<"PASS tray menus, checked states, persisted settings and comments\n";
}

int main(int argc, char** argv) {
    if (argc>1 && string(argv[1])=="restart") {
        HWND owner=FindWindowW(tray::className,nullptr);
        assert(owner);
        DWORD pid=0;
        GetWindowThreadProcessId(owner,&pid);
        HANDLE old=OpenProcess(SYNCHRONIZE,FALSE,pid);
        assert(old && PostMessageW(owner,WM_COMMAND,tray::Restart,0));
        assert(WaitForSingleObject(old,5000)==WAIT_OBJECT_0);
        CloseHandle(old);
        DWORD replacement=0;
        for (int i=0; i<100 && !replacement; ++i) {
            Sleep(50);
            if (auto next=FindWindowW(tray::className,nullptr)) GetWindowThreadProcessId(next,&replacement);
        }
        assert(replacement && replacement!=pid);
        std::cout<<"PASS HoverZoom restart from PID "<<pid<<" to "<<replacement<<"\n";
        return 0;
    }
    if (argc>1 && string(argv[1])=="tray") {
        HWND owner=FindWindowW(tray::className,nullptr);
        assert(owner && !IsWindowVisible(owner));
        NOTIFYICONIDENTIFIER icon{sizeof(icon),owner,tray::iconId,{}};
        RECT r{};
        auto hr=Shell_NotifyIconGetRect(&icon,&r);
        std::cout<<"Tray query "<<std::hex<<hr<<std::dec<<" at "<<r.left<<","<<r.top
                 <<" size "<<r.right-r.left<<"x"<<r.bottom-r.top<<"\n";
        assert(SUCCEEDED(hr));
        return 0;
    }
    auto source=readFile(L"hoverzoom.toml");
    cfg=parseConfig(source);
    assert(cfg.level==2 && cfg.single && cfg.prewarm);
    assert(parseConfig(withLevel(source,2.3)).level==2.3);
    assert(withLevel(source,2.3).find("# Updated automatically")!=string::npos);
    assert(binding("Ctrl + Alt + Z").matches('Z',MOD_CONTROL|MOD_ALT));
    assert(!binding("Ctrl + Alt + Z").matches('Z',MOD_ALT));
    assert(binding("Mouse4").vk==VK_XBUTTON1 && binding("VK_0x7c").vk==VK_F13);
    assert(binding("F24").vk==VK_F24);
    bool invalid=false;
    try { parseConfig(source+"\nfoo = 0"); } catch (...) { invalid=true; }
    assert(invalid);
    assert(offset(-800,2)==-400 && offset(300,1.5)==100);
    assert(eased(1,2,0)==1 && eased(2,1,1)==1);
    redraw=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    saveEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    testMenu(source);
    assert(!wheelDelta(120) && !button('Z',true));
    assert(button(VK_F13,true) && active);
    assert(button(VK_F13,true) && active);
    assert(wheelDelta(120) && cfg.level==2.3 && dirty);
    assert(wheelDelta(-120) && cfg.level==2);
    assert(button(VK_F13,false) && !active);
    cfg.toggle=true;
    assert(button(VK_F13,true) && button(VK_F13,false) && active);
    assert(button(VK_F13,true) && button(VK_F13,false) && !active);
    button(VK_F13,true); button(VK_F13,false);
    assert(button(VK_ESCAPE,true) && !active);
    assert(button(VK_ESCAPE,false));
    cfg.triggers={binding("Mouse5")};
    assert(button(VK_XBUTTON2,true) && active);
    for (int i=0;i<100;i++) wheelDelta(120);
    assert(cfg.level==cfg.high);
    cfg.invert=true;
    for (int i=0;i<100;i++) wheelDelta(120);
    assert(cfg.level==cfg.low);
    std::cout<<"PASS config, hotkeys, wheel, hold/toggle, cancel, offsets\n";

    // Isolated desktop for actual OS calls. Never switch the visible desktop.
    auto name=L"HoverZoomTest"+std::to_wstring(GetCurrentProcessId());
    auto desktop=CreateDesktopW(name.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    assert(desktop && SetThreadDesktop(desktop));
    if (argc>1) {
        exerciseRenderer();
        return 0;
    }
    assert(MagInitialize());
    Display d;
    assert(d.get && d.set);
    std::vector<HMONITOR> screens;
    assert(EnumDisplayMonitors(nullptr,nullptr,collect,reinterpret_cast<LPARAM>(&screens)));
    assert(!screens.empty());
    assert(d.warmup(true));
    auto start=Clock::now();
    for (auto selected:screens) {
        assert(d.apply(selected,2,120,160));
        for (auto h:screens) {
            float z=0;
            int x=0,y=0;
            assert(d.get(h,&z,&x,&y));
            if (h==selected) assert(z==2 && x==120 && y==160);
            else assert(z==1 && x==0 && y==0);
        }
    }
    assert(d.reset());
    for (auto h:screens) {
        float z=0; int x=0,y=0;
        assert(d.get(h,&z,&x,&y) && z==1 && x==0 && y==0);
    }
    std::cout<<"PASS "<<screens.size()<<" monitor switches, readbacks and reset in "
        <<std::chrono::duration<double,std::milli>(Clock::now()-start).count()<<" ms after warmup\n";
    assert(d.apply(nullptr,2,30,60));
    float z=0; int x=0,y=0;
    assert(MagGetFullscreenTransform(&z,&x,&y) && z==2 && x==30 && y==60);
    assert(d.reset());
    assert(MagGetFullscreenTransform(&z,&x,&y) && z==1 && x==0 && y==0);
    assert(MagUninitialize());
    std::cout<<"PASS desktop-wide zoom and reset\n";
}
