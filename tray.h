#pragma once
#include <shellapi.h>
#include <windowsx.h>
#include <iomanip>

namespace tray {
constexpr UINT callback=WM_APP+10, iconId=1;
constexpr wchar_t className[]=L"HoverZoom.Notification";
constexpr int levels[]={125,150,200,250,300,400,600,800,1200};
constexpr int speeds[]={25,50,75,100};
enum Command : UINT { Hold=1, Toggle, PointerOnly, Hide, Wheel, Edit, Restart, Exit, LockPosition, Level=100, Speed=200 };
std::atomic<HWND> window{nullptr};
bool restartRequested=false; // Read by the main thread only after joining this thread.

std::wstring label(double value, const wchar_t* unit) {
    std::wostringstream out;
    out<<std::setprecision(4)<<value<<unit;
    return out.str();
}

HMENU makeMenu(const Config& c) {
    HMENU menu=CreatePopupMenu();
    auto row=[&](UINT id, const wchar_t* title,bool checked=false) {
        AppendMenuW(menu,MF_STRING|(checked?MF_CHECKED:0),id,title);
    };
    auto presets=[&](const wchar_t* title,UINT base,auto& values,double current,bool speed) {
        auto sub=CreatePopupMenu();
        auto format=[&](double n){return speed ? label(n*100,L"%") : label(n,L"×");};
        for (size_t i=0;i<std::size(values);++i) {
            double value=values[i]/100.0;
            if (!speed && (value<c.low || value>c.high)) continue;
            UINT id=base+UINT(i);
            AppendMenuW(sub,MF_STRING,id,format(value).c_str());
            if (std::abs(current-value)<1e-8) CheckMenuRadioItem(sub,id,id,id,MF_BYCOMMAND);
        }
        if (!GetMenuItemCount(sub)) AppendMenuW(sub,MF_GRAYED,0,L"Custom range");
        auto text=title+std::wstring(L"\t")+format(current);
        AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(sub),text.c_str());
    };
    if (configError) AppendMenuW(menu,MF_GRAYED,0,L"Check hoverzoom.toml");
    if (zoomError) AppendMenuW(menu,MF_GRAYED,0,L"Windows zoom unavailable");
    presets(L"&Zoom level",Level,levels,c.level,false);
    presets(L"Pointer &speed",Speed,speeds,c.speed,true);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    row(Hold,L"&Hold to zoom");
    row(Toggle,L"Press to &toggle");
    CheckMenuRadioItem(menu,Hold,Toggle,c.toggle?Toggle:Hold,MF_BYCOMMAND);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    row(PointerOnly,L"Only zoom &monitor under pointer",c.single);
    row(LockPosition,L"&Lock zoom position",c.lockPosition);
    row(Hide,L"Hide &pointer while zoomed",c.hide);
    row(Wheel,L"&Scroll to zoom",c.wheel);
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    row(Edit,L"&Edit Configurations");
    row(Restart,L"&Restart HoverZoom");
    row(Exit,L"E&xit HoverZoom");
    return menu;
}

// Only the settings worker writes to disk. Update the in-memory values here
// so another click or a quick press of the trigger uses the new choice.
void change(UINT id) {
    std::lock_guard guard(stateLock);
    auto decimal=[](double number) {
        char buf[32];
        auto result=std::to_chars(buf,buf+sizeof(buf),number);
        return string(buf,result.ptr);
    };
    auto flip=[](const char* key,bool& flag) {
        flag=!flag;
        menuEdits[key]=flag?"true":"false";
    };
    if (id==Hold || id==Toggle) {
        cfg.toggle=id==Toggle;
        menuEdits["mode"]=cfg.toggle?"\"toggle\"":"\"hold\"";
    } else if (id==PointerOnly) {
        cfg.single=!cfg.single;
        menuEdits["monitor"]=cfg.single?"\"pointer\"":"\"all\"";
    } else if (id==LockPosition) flip("lock_position",cfg.lockPosition);
    else if (id==Hide) flip("hide_cursor",cfg.hide);
    else if (id==Wheel) flip("wheel",cfg.wheel);
    else if (id>=Level && id<Level+std::size(levels)) {
        double value=levels[id-Level]/100.0;
        if (value<cfg.low || value>cfg.high) return;
        cfg.level=value;
        dirty=false;
        menuEdits["level"]=decimal(value);
    } else if (id>=Speed && id<Speed+std::size(speeds)) {
        cfg.speed=speeds[id-Speed]/100.0;
        menuEdits["speed_factor"]=decimal(cfg.speed);
    } else return;
    ++revision;
    SetEvent(saveEvent);
}

void showMenu(HWND owner,POINT p) {
    if (menuOpen.exchange(true)) return;
    Config snapshot;
    {
        std::lock_guard guard(stateLock);
        if (active) { active=false; SetEvent(redraw); }
        snapshot=cfg;
    }
    if (p.x==-1 && p.y==-1) {
        NOTIFYICONIDENTIFIER icon{sizeof(icon),owner,iconId,{}};
        RECT r{};
        if (SUCCEEDED(Shell_NotifyIconGetRect(&icon,&r))) p={r.left,r.top};
        else GetCursorPos(&p);
    }
    auto menu=makeMenu(snapshot);
    SetForegroundWindow(owner);
    TrackPopupMenuEx(menu,TPM_RIGHTBUTTON|
        TPM_RIGHTALIGN|TPM_BOTTOMALIGN,p.x,p.y,owner,nullptr);
    DestroyMenu(menu);
    PostMessageW(owner,WM_NULL,0,0);
    menuOpen=false;
}

void command(HWND owner,UINT id) {
    if (id==Edit) {
        auto arg=L"\""+file.wstring()+L"\"";
        if (INT_PTR(ShellExecuteW(owner,L"open",L"notepad.exe",arg.c_str(),nullptr,SW_SHOWNORMAL))<=32)
            report("Unable to open hoverzoom.toml in Notepad");
    } else if (id==Restart || id==Exit) {
        restartRequested=id==Restart;
        SetEvent(stopEvent);
    }
    else if (id) change(id);
}

NOTIFYICONDATAW info{};
UINT recreated=0;
void addIcon(HWND owner) {
    info.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP|NIF_SHOWTIP;
    if (Shell_NotifyIconW(NIM_ADD,&info)) {
        info.uVersion=NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION,&info);
        KillTimer(owner,1);
    } else SetTimer(owner,1,2500,nullptr);
}
LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l) {
    if (msg==WM_COMMAND && !l && !HIWORD(w)) {
        command(hwnd,LOWORD(w));
        return 0;
    }
    if (msg==callback) {
        auto event=LOWORD(l);
        if (event==WM_CONTEXTMENU || event==NIN_SELECT || event==NIN_KEYSELECT)
            showMenu(hwnd,{GET_X_LPARAM(w),GET_Y_LPARAM(w)});
        return 0;
    }
    if (msg==WM_TIMER || (recreated && msg==recreated)) { addIcon(hwnd); return 0; }
    if (msg==WM_CLOSE || (msg==WM_ENDSESSION && w)) {
        SetEvent(stopEvent);
        return 0;
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

// A hidden top-level message recipient receives TaskbarCreated when Explorer
// restarts. Its thread can wait in the menu without stalling the input hooks.
void run(HINSTANCE instance) {
    WNDCLASSW wc{};
    wc.hInstance=instance;
    wc.lpfnWndProc=proc;
    wc.lpszClassName=className;
    if (!RegisterClassW(&wc)) { report("Could not register tray class"); return; }
    HWND hwnd=CreateWindowExW(WS_EX_TOOLWINDOW,className,L"HoverZoom",WS_POPUP,
        0,0,0,0,nullptr,nullptr,instance,nullptr);
    if (!hwnd) { report("Could not create tray message recipient"); return; }
    window=hwnd;
    recreated=RegisterWindowMessageW(L"TaskbarCreated");
    info.cbSize=sizeof(info);
    info.hWnd=hwnd;
    info.uID=iconId;
    info.uCallbackMessage=callback;
    info.hIcon=HICON(LoadImageW(instance,MAKEINTRESOURCEW(1),IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),0));
    wcscpy_s(info.szTip,L"HoverZoom");
    addIcon(hwnd);
    while (MsgWaitForMultipleObjects(1,&stopEvent,FALSE,INFINITE,QS_ALLINPUT)==WAIT_OBJECT_0+1) {
        MSG msg;
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    window=nullptr;
    Shell_NotifyIconW(NIM_DELETE,&info);
    DestroyIcon(info.hIcon);
    DestroyWindow(hwnd);
    UnregisterClassW(className,instance);
}
}
