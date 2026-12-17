#pragma once

// Windows 11 per-monitor entry points are not in the public SDK yet.
// Resolve only on supported x64 Windows builds, and require a successful
// monitor readback. Never silently zoom every display in pointer mode.
struct MonitorTransform {
    HMONITOR monitor;
    float zoom;
    int x,y;
};
static_assert(sizeof(MonitorTransform)==24);
struct Display {
    using Get=BOOL(WINAPI*)(HMONITOR,float*,int*,int*);
    using Set=BOOL(WINAPI*)(UINT,const MonitorTransform*);
    Get get=nullptr;
    Set set=nullptr;
    HMONITOR last=nullptr;
    bool global=false;
    Display() {
        auto dll=GetModuleHandleW(L"Magnification.dll");
        if (dll) {
            get=reinterpret_cast<Get>(GetProcAddress(dll,"MagGetFullscreenTransformForMonitor"));
            set=reinterpret_cast<Set>(GetProcAddress(dll,"MagSetFullscreenTransformForMonitors"));
            if (!get || !set) {
                // Ordinals verified using Microsoft's public Magnification.pdb.
                OSVERSIONINFOEXW os{};
                os.dwOSVersionInfoSize=sizeof(os);
                os.dwBuildNumber=26100;
                auto mask=VerSetConditionMask(0,VER_BUILDNUMBER,VER_GREATER_EQUAL);
                if (VerifyVersionInfoW(&os,VER_BUILDNUMBER,mask)) {
                    get=reinterpret_cast<Get>(GetProcAddress(dll,MAKEINTRESOURCEA(100)));
                    set=reinterpret_cast<Set>(GetProcAddress(dll,MAKEINTRESOURCEA(101)));
                }
            }
        }
    }
    bool reset() {
        if (last) {
            MonitorTransform clear{last,1,0,0};
            if (!set(1,&clear)) return false;
            last=nullptr;
        }
        if (global && !MagSetFullscreenTransform(1,0,0)) return false;
        global=false;
        return true;
    }
    bool apply(HMONITOR h,float zoom,int x,int y) {
        if (zoom==1) return reset();
        if (!h) {
            if (last && !reset()) return false;
            if (!MagSetFullscreenTransform(zoom,x,y)) return false;
            global=true;
            return true;
        }
        if (!get || !set || (global && !reset())) return false;
        if (h!=last) {
            float z;
            int dx,dy;
            if (!get(h,&z,&dx,&dy) || z!=1) return false;
        }
        MonitorTransform views[]={{h,zoom,x,y},{last,1,0,0}};
        if (!set(last && last!=h ? 2:1,views)) return false;
        last=h;
        return true;
    }
    bool warmup(bool single) {
        float z;
        int x,y;
        if (!MagGetFullscreenTransform(&z,&x,&y) || z!=1) return false;
        HMONITOR h=single?MonitorFromPoint({0,0},MONITOR_DEFAULTTOPRIMARY):nullptr;
        return apply(h,std::nextafter(1.0f,2.0f),0,0) && reset();
    }
};
