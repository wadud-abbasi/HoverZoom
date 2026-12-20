#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <magnification.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <bitset>
#include <map>
#include "config.h"
#include "display.h"

using Clock=std::chrono::steady_clock;
constexpr auto StopName=L"Local\\HoverZoom.Fullscreen.Stop.1";
constexpr auto InstanceName=L"Local\\HoverZoom.Fullscreen.1";
HANDLE stopEvent, redraw, saveEvent;
fs::path file;
std::mutex stateLock, logLock;
Config cfg;
std::bitset<256> consumed;
bool active=false, dirty=false;
std::map<string,string> menuEdits;
std::atomic<bool> menuOpen{false}, configError{false}, zoomError{false};
unsigned long long revision=0;
std::atomic<bool> tracking{false};

void report(const char* what) {
    std::lock_guard guard(logLock);
    std::ofstream log(file.parent_path()/L"hoverzoom.log",std::ios::app);
    log<<what<<'\n';
}

int modifiers() {
    auto down=[](int vk){return (GetAsyncKeyState(vk)&0x8000)!=0;};
    return (down(VK_CONTROL)?MOD_CONTROL:0)|(down(VK_SHIFT)?MOD_SHIFT:0)|
           (down(VK_MENU)?MOD_ALT:0)|((down(VK_LWIN)||down(VK_RWIN))?MOD_WIN:0);
}

// Hooks only change the requested state. No filesystem or compositor calls here.
bool button(int key, bool pressed) {
    if (key<=0 || key>=255) return false;
    std::lock_guard guard(stateLock);
    if (consumed[key]) {
        if (!pressed) {
            consumed.reset(key);
            if (key!=cfg.cancel.vk && !cfg.toggle && active) {
                auto held=consumed;
                held.reset(cfg.cancel.vk);
                if (held.none()) { active=false; SetEvent(redraw); }
            }
        }
        return true;
    }
    if (!pressed || menuOpen) return false;
    auto match=[&](const Binding& b){
        return b.vk==key && b.matches(key,b.mods?modifiers():0);
    };
    if (active && match(cfg.cancel)) active=false;
    else if (std::any_of(cfg.triggers.begin(),cfg.triggers.end(),match))
        active=!cfg.toggle || !active;
    else return false;
    consumed.set(key);
    SetEvent(redraw);
    return true;
}

bool wheelDelta(int delta) {
    std::lock_guard guard(stateLock);
    if (!active || !cfg.wheel) return false;
    double steps=double(delta)/WHEEL_DELTA*(cfg.invert?-1:1);
    double z=std::clamp(cfg.level*std::pow(cfg.factor,steps),cfg.low,cfg.high);
    if (z!=cfg.level) {
        cfg.level=z;
        ++revision;
        SetEvent(redraw);
        if (cfg.remember) { dirty=true; SetEvent(saveEvent); }
    }
    return true;
}

LRESULT CALLBACK keyboard(int code,WPARAM msg,LPARAM data) {
    if (code==HC_ACTION) {
        auto& k=*reinterpret_cast<KBDLLHOOKSTRUCT*>(data);
        if (button(k.vkCode,!(k.flags&LLKHF_UP))) return 1;
    }
    return CallNextHookEx(nullptr,code,msg,data);
}
LRESULT CALLBACK mouse(int code,WPARAM msg,LPARAM data) {
    if (code==HC_ACTION) {
        auto& m=*reinterpret_cast<MSLLHOOKSTRUCT*>(data);
        int key=0;
        switch (msg) {
            case WM_MOUSEMOVE: if (tracking.load(std::memory_order_relaxed)) SetEvent(redraw); break;
            case WM_MOUSEWHEEL: if (wheelDelta(short(HIWORD(m.mouseData)))) return 1; break;
            case WM_LBUTTONDOWN: case WM_LBUTTONUP: key=VK_LBUTTON; break;
            case WM_RBUTTONDOWN: case WM_RBUTTONUP: key=VK_RBUTTON; break;
            case WM_MBUTTONDOWN: case WM_MBUTTONUP: key=VK_MBUTTON; break;
            case WM_XBUTTONDOWN: case WM_XBUTTONUP:
                key=HIWORD(m.mouseData)==XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2; break;
        }
        if (key && button(key,msg==WM_LBUTTONDOWN || msg==WM_RBUTTONDOWN ||
                            msg==WM_MBUTTONDOWN || msg==WM_XBUTTONDOWN)) return 1;
    }
    return CallNextHookEx(nullptr,code,msg,data);
}

void settingsWorker(string known) {
    HANDLE events[]={stopEvent,saveEvent};
    string error;
    for (;;) {
        bool stopping=WaitForMultipleObjects(2,events,FALSE,1000)==WAIT_OBJECT_0;
        try {
            double level;
            bool pending;
            std::map<string,string> edits;
            unsigned long long serial;
            {
                std::lock_guard guard(stateLock);
                level=cfg.level; pending=dirty; serial=revision;
                edits=menuEdits;
            }
            if (stopping && !pending && edits.empty()) return;
            string disk=readFile(file);
            if (pending || !edits.empty()) {
                auto current=parseConfig(disk);
                auto updated=disk;
                for (const auto& [key,value]:edits)
                    updated=withSetting(std::move(updated),key.c_str(),value);
                if (pending && current.remember && current.level==parseConfig(known).level)
                    updated=withLevel(std::move(updated),std::clamp(level,current.low,current.high));
                parseConfig(updated);
                if (disk!=updated) saveConfig(file,disk,updated);
                if (disk==known) known=updated;
                disk=updated;
                std::lock_guard guard(stateLock);
                if (revision==serial) { dirty=false; menuEdits.clear(); }
            }
            if (disk!=known) {
                auto next=parseConfig(disk);
                std::lock_guard guard(stateLock);
                if (!active && !dirty && menuEdits.empty() && consumed.none() && revision==serial) {
                    cfg=std::move(next);
                    known=disk;
                }
            }
            error.clear();
            configError=false;
        } catch (const std::exception& e) {
            configError=true;
            if (error!=e.what()) { error=e.what(); report(e.what()); }
        }
        if (stopping) return;
    }
}

struct Pointer {
    int saved=0, applied=0;
    bool hidden=false;
    void begin(double speed,bool hide) {
        if (hide) hidden=MagShowSystemCursor(FALSE)!=FALSE;
        if (speed<1 && SystemParametersInfoW(SPI_GETMOUSESPEED,0,&saved,0)) {
            int slower=std::max(1,int(std::lround(saved*speed)));
            if (slower!=saved && SystemParametersInfoW(SPI_SETMOUSESPEED,0,
                    reinterpret_cast<void*>(INT_PTR(slower)),0)) applied=slower;
        }
    }
    void restore() {
        if (hidden) MagShowSystemCursor(TRUE);
        int now=0;
        if (applied && SystemParametersInfoW(SPI_GETMOUSESPEED,0,&now,0) && now==applied)
            SystemParametersInfoW(SPI_SETMOUSESPEED,0,reinterpret_cast<void*>(INT_PTR(saved)),0);
        applied=0; hidden=false;
    }
};

int offset(LONG p,double zoom) {
    // Solve (p - offset) * zoom = p in physical pixels relative to primary.
    return int(std::lround(p*(1.0-1.0/zoom)));
}
double eased(double from,double to,double t) {
    if (t>=1) return to;
    double r=1-t;
    return to+(from-to)*r*r*r;
}

using ReadCursor=BOOL(WINAPI*)(LPPOINT);
#ifdef HOVERZOOM_TEST
void observeFrame(Display& display);
#endif
void render(ReadCursor cursorPosition) {
    if (!MagInitialize()) { report("MagInitialize failed"); SetEvent(stopEvent); return; }
    Display display;
    bool prewarm,single;
    {
        std::lock_guard guard(stateLock);
        prewarm=cfg.prewarm; single=cfg.single;
    }
    if (prewarm && !display.warmup(single))
        report("Display warmup unavailable. Will retry on activation.");
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    if (!timer) timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
    HANDLE events[]={stopEvent,redraw,timer};
    Pointer pointer;
    double zoom=1,from=1,target=1,ms=0;
    auto start=Clock::now(),next=start;
    bool on=false, moving=false, locked=false;
    POINT anchor{};
    int x=0,y=0;
    HMONITOR previous=nullptr;
    while (timer) {
        {
            // Check that the input desktop is still available if a release
            // was missed during a lock or secure desktop transition.
            DWORD result=WaitForMultipleObjects(3,events,FALSE,on ? 250 : INFINITE);
            if (result==WAIT_OBJECT_0 || result==WAIT_FAILED) break;
        }
        bool requested,hide;
        int duration,wheelMs,fps;
        double z,speed;
        {
            std::lock_guard guard(stateLock);
            requested=active; z=requested?cfg.level:1;
            duration=cfg.duration; wheelMs=cfg.wheelMs; fps=cfg.fps;
            hide=cfg.hide; speed=cfg.speed;
            if (requested && !on) {
                single=cfg.single;
                locked=cfg.lockPosition;
            }
        }
        auto now=Clock::now();
        bool changed=on!=requested;
        bool retarget=changed || target!=z;
        auto arm=[&](){
            LARGE_INTEGER due;
            due.QuadPart=-std::max<long long>(1,std::chrono::duration_cast<std::chrono::nanoseconds>(next-Clock::now()).count()/100);
            SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE);
        };
        if (!retarget && now<next) { arm(); continue; }
        if (retarget) {
            from=zoom; target=z; ms=changed?duration:wheelMs;
            start=now;
            on=requested;
            tracking=on && !locked;
        }
        double elapsed=std::chrono::duration<double,std::milli>(now-start).count();
        // Submit a visible first step immediately instead of waiting out a frame.
        double t=ms>0 ? (elapsed+1000.0/fps)/ms : 1.0;
        double value=eased(from,target,t);
        moving=t<1 && from!=target;
        POINT p{};
        if ((value!=1 || on) && !cursorPosition(&p)) {
            display.reset();
            pointer.restore();
            tracking=false;
            on=false; from=target=zoom=1; x=y=0; previous=nullptr;
            CancelWaitableTimer(timer);
            std::lock_guard guard(stateLock);
            active=false; consumed.reset();
            continue;
        }
        // Save desktop coordinates before converting to monitor-relative pixels.
        // Wheel zoom and the release animation use the same anchor.
        if (changed && on) anchor=p;
        if (locked) p=anchor;
        HMONITOR h=nullptr;
        if (single && value!=1) {
            h=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
            MONITORINFO info{};
            info.cbSize=sizeof(info);
            if (!h || !GetMonitorInfoW(h,&info)) { report("Display disconnected"); break; }
            p.x-=info.rcMonitor.left;
            p.y-=info.rcMonitor.top;
        }
        int nx=offset(p.x,value),ny=offset(p.y,value);
        if (value!=zoom || x!=nx || y!=ny || previous!=h) {
            if (!display.apply(h,float(value),nx,ny)) {
                zoomError=true;
                report("Windows declined the zoom transform. Check monitor mode and other magnifiers.");
                display.reset();
                pointer.restore();
                tracking=false;
                on=false; from=target=zoom=1; x=y=0; previous=nullptr;
                CancelWaitableTimer(timer);
                std::lock_guard guard(stateLock);
                active=false;
                continue;
            }
            zoomError=false;
            x=nx; y=ny; zoom=value; previous=h;
#ifdef HOVERZOOM_TEST
            observeFrame(display);
#endif
            auto submitted=Clock::now();
            if (retarget && submitted-now>std::chrono::milliseconds(16)) start=submitted;
        }
        if (changed) {
            if (on) pointer.begin(speed,hide);
            else pointer.restore();
        }
        next=now+std::chrono::nanoseconds(1000000000/fps);
        if (moving) arm();
        else CancelWaitableTimer(timer);
    }
    display.reset();
    pointer.restore();
    if (timer) CloseHandle(timer);
    MagUninitialize();
    SetEvent(stopEvent);
}

#include "tray.h"
#ifndef HOVERZOOM_TEST
// Keep the editable TOML outside Windows Installer's file ownership. Never
// overwrite a user's existing settings on reinstall, repair or upgrade.
bool createDefaults(HINSTANCE instance) {
    auto resource=FindResourceW(instance,MAKEINTRESOURCEW(101),RT_RCDATA);
    if (!resource) return false;
    auto bytes=LockResource(LoadResource(instance,resource));
    auto size=SizeofResource(instance,resource);
    if (!bytes || !size) return false;
    HANDLE out=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (out==INVALID_HANDLE_VALUE) return GetLastError()==ERROR_FILE_EXISTS;
    DWORD written=0;
    bool ok=WriteFile(out,bytes,size,&written,nullptr) && written==size;
    CloseHandle(out);
    if (!ok) DeleteFileW(file.c_str());
    return ok;
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR cmd,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring args(cmd);
    args.erase(args.find_last_not_of(L" \t\r\n")+1);
    args.erase(0,args.find_first_not_of(L" \t\r\n"));
    if (args==L"--stop") {
        HANDLE e=OpenEventW(EVENT_MODIFY_STATE,FALSE,StopName);
        if (e) {
            SetEvent(e); CloseHandle(e);
            for (int retry=0;retry<250;++retry) {
                HANDLE running=OpenMutexW(SYNCHRONIZE,FALSE,InstanceName);
                if (!running) return 0;
                CloseHandle(running);
                Sleep(20);
            }
            return 6;
        }
        return 0;
    }
    wchar_t path[32768];
    GetModuleFileNameW(nullptr,path,32768);
    file=fs::path(path).parent_path()/L"hoverzoom.toml";
    if (args==L"--init") return createDefaults(instance) ? 0 : 2;
    if (!args.empty() && args!=L"--check") return 1;
    if (args!=L"--check" && GetFileAttributesW(file.c_str())==INVALID_FILE_ATTRIBUTES
        && !createDefaults(instance)) return 2;
    string source;
    try { source=readFile(file); cfg=parseConfig(source); }
    catch (const std::exception& e) { report(e.what()); return 2; }
    if (args==L"--check") return 0;
    HANDLE instanceLock=CreateMutexW(nullptr,FALSE,InstanceName);
    if (!instanceLock || GetLastError()==ERROR_ALREADY_EXISTS) return 3;
    stopEvent=CreateEventW(nullptr,TRUE,FALSE,StopName);
    redraw=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    saveEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if (!stopEvent || !redraw || !saveEvent) return 4;
    auto kb=SetWindowsHookExW(WH_KEYBOARD_LL,keyboard,instance,0);
    auto ms=SetWindowsHookExW(WH_MOUSE_LL,mouse,instance,0);
    if (!kb || !ms) { report("Failed to register input hooks"); return 5; }
    std::thread renderer(render,GetCursorPos);
    std::thread writer(settingsWorker,source);
    std::thread notification(tray::run,instance);
    while (MsgWaitForMultipleObjects(1,&stopEvent,FALSE,INFINITE,QS_ALLINPUT)==WAIT_OBJECT_0+1) {
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if (msg.message==WM_QUIT) SetEvent(stopEvent);
            DispatchMessageW(&msg);
        }
    }
    UnhookWindowsHookEx(kb); UnhookWindowsHookEx(ms);
    SetEvent(stopEvent);
    if (HWND owner=tray::window.load()) PostMessageW(owner,WM_CANCELMODE,0,0);
    notification.join(); renderer.join(); writer.join();
    CloseHandle(saveEvent); CloseHandle(redraw); CloseHandle(stopEvent);
    CloseHandle(instanceLock);
    // Release the tray, hooks and single-instance mutex before starting a replacement.
    if (tray::restartRequested) {
        STARTUPINFOW startup{};
        startup.cb=sizeof(startup);
        PROCESS_INFORMATION child{};
        std::wstring commandLine=L"\""+std::wstring(path)+L"\"";
        if (!CreateProcessW(path,commandLine.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&child)) {
            report("Could not restart HoverZoom");
            return 7;
        }
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
    }
    return 0;
}
#endif
