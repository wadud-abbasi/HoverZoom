#pragma once
#include "third_party/toml.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <vector>
#include <filesystem>
#include <charconv>

namespace fs = std::filesystem;
using std::string;

struct Binding {
    int vk = 0, mods = 0;
    bool matches(int key, int held) const {
        return vk == key && (!mods || mods == held);
    }
};

inline int keyCode(const string& name) {
    if (name.size() == 1 && ((name[0]>='0' && name[0]<='9') || (name[0]>='A' && name[0]<='Z'))) return name[0];
    static const std::pair<const char*, int> names[] = {
        {"MOUSE1",VK_LBUTTON},{"MOUSE2",VK_RBUTTON},{"MOUSE3",VK_MBUTTON},
        {"MOUSE4",VK_XBUTTON1},{"MOUSE5",VK_XBUTTON2},{"SPACE",VK_SPACE},
        {"ESCAPE",VK_ESCAPE},{"TAB",VK_TAB},{"ENTER",VK_RETURN},{"BACKSPACE",VK_BACK},
        {"INSERT",VK_INSERT},{"DELETE",VK_DELETE},{"HOME",VK_HOME},{"END",VK_END},
        {"PAGEUP",VK_PRIOR},{"PAGEDOWN",VK_NEXT},{"LEFT",VK_LEFT},{"UP",VK_UP},
        {"RIGHT",VK_RIGHT},{"DOWN",VK_DOWN},{"CAPSLOCK",VK_CAPITAL},{"PAUSE",VK_PAUSE},
        {"SCROLLLOCK",VK_SCROLL},{"PRINTSCREEN",VK_SNAPSHOT},{"LCTRL",VK_LCONTROL},
        {"RCTRL",VK_RCONTROL},{"LALT",VK_LMENU},{"RALT",VK_RMENU},{"LSHIFT",VK_LSHIFT},
        {"RSHIFT",VK_RSHIFT},{"LWIN",VK_LWIN},{"RWIN",VK_RWIN}
    };
    for (auto& [s,k] : names) if (s==name) return k;
    int n = 0;
    auto number = [&](size_t start, int base) {
        const char* end = name.data()+name.size();
        auto r = std::from_chars(name.data()+start,end,n,base);
        return r.ec==std::errc{} && r.ptr==end;
    };
    if (name.rfind("F",0)==0 && number(1,10) && n>=1 && n<=24) return VK_F1+n-1;
    if (name.rfind("VK_0X",0)==0 && number(5,16) && n>0 && n<255) return n;
    throw std::runtime_error("Unknown key: "+name);
}

inline Binding binding(string name) {
    name.erase(std::remove(name.begin(),name.end(),' '),name.end());
    for (char& c : name) c=char(std::toupper(static_cast<unsigned char>(c)));
    Binding b;
    for (auto i=name.find('+'); i!=string::npos; i=name.find('+')) {
        auto m=name.substr(0,i);
        if (m=="CTRL") b.mods|=MOD_CONTROL;
        else if (m=="ALT") b.mods|=MOD_ALT;
        else if (m=="SHIFT") b.mods|=MOD_SHIFT;
        else if (m=="WIN") b.mods|=MOD_WIN;
        else throw std::runtime_error("Unknown modifier: "+m);
        name.erase(0,i+1);
    }
    b.vk=keyCode(name);
    return b;
}

struct Config {
    std::vector<Binding> triggers;
    Binding cancel;
    bool toggle, remember, wheel, invert, hide, single, prewarm, lockPosition;
    double level, low, high, factor, speed;
    int duration, wheelMs, fps;
};

inline Config parseConfig(const string& data) {
    auto t=toml::parse(data);
    Config c{};
    auto bad=[](string k){throw std::runtime_error("Invalid or missing setting: "+k);};
    auto num=[&](const char* k,double lo,double hi){
        auto v=t[k].value<double>();
        if (!v || !std::isfinite(*v) || *v<lo || *v>hi) bad(k);
        return *v;
    };
    auto integer=[&](const char* k,int lo,int hi){
        if (!t[k].is_integer()) bad(k);
        return int(num(k,lo,hi));
    };
    auto flag=[&](const char* k){
        if (!t[k].is_boolean()) bad(k);
        return t[k].as_boolean()->get();
    };
    auto list=t["triggers"].as_array();
    if (!list || list->empty()) bad("triggers");
    c.cancel=binding(t["cancel"].value_or(""));
    for (auto& v:*list) {
        auto b=binding(v.value_or(""));
        if (b.vk==c.cancel.vk) bad("triggers and cancel overlap");
        c.triggers.push_back(b);
    }
    auto mode=t["mode"].value_or(string{});
    if (mode!="hold" && mode!="toggle") bad("mode");
    c.toggle=mode=="toggle";
    auto scope=t["monitor"].value_or(string{});
    if (scope!="pointer" && scope!="all") bad("monitor");
    c.single=scope=="pointer";
    c.lockPosition=t.contains("lock_position") && flag("lock_position");
    c.prewarm=flag("prewarm");
    c.remember=flag("remember");
    c.wheel=flag("wheel");
    c.invert=flag("invert_wheel");
    c.hide=flag("hide_cursor");
    c.low=num("min_level",1,64);
    c.high=num("max_level",c.low,64);
    c.level=num("level",c.low,c.high);
    c.factor=num("wheel_factor",1.001,10);
    c.speed=num("speed_factor",0.01,1);
    c.duration=integer("animation_ms",0,2000);
    c.wheelMs=integer("wheel_ms",0,2000);
    c.fps=integer("fps",30,500);
    if (t.size()!=(t.contains("lock_position")?18u:17u)) bad("unexpected key");
    return c;
}

inline string readFile(const fs::path& path) {
    std::ifstream f(path,std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open hoverzoom.toml");
    return string(std::istreambuf_iterator<char>(f),{});
}

// Replace only the selected value. TOML source columns count UTF-8 code points.
inline string withSetting(string data, const char* key, const string& value) {
    auto table=toml::parse(data);
    // Older installations have no lock_position entry. Add it on first use.
    if (!table.contains(key) && std::string_view(key)=="lock_position") {
        const char* newline=data.find("\r\n")==string::npos ? "\n" : "\r\n";
        if (!data.empty() && data.back()!='\n') data+=newline;
        return data+"lock_position = "+value+newline;
    }
    auto src=table.at(key).source();
    auto index=[&](toml::source_position point) {
        size_t pos=data.compare(0,3,"\xEF\xBB\xBF")==0 ? 3 : 0;
        for (unsigned i=1;i<point.line;++i) pos=data.find('\n',pos)+1;
        for (unsigned i=1;i<point.column;++i) {
            ++pos;
            while (pos<data.size() && (data[pos]&0xc0)==0x80) ++pos;
        }
        return pos;
    };
    const auto start=index(src.begin);
    data.replace(start,index(src.end)-start,value);
    return data;
}

inline string withLevel(string data, double level) {
    char buf[48];
    auto conv=std::to_chars(buf,buf+sizeof(buf),level,std::chars_format::general,12);
    data=withSetting(std::move(data),"level",string(buf,conv.ptr));
    auto check=parseConfig(data);
    if (std::abs(check.level-level)>1e-8) throw std::runtime_error("Level write failed validation");
    return data;
}

inline void saveConfig(const fs::path& path, const string& before, const string& after) {
    auto tmp=path;
    tmp+=L".tmp";
    {
        std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
        f<<after;
        f.close();
        if (!f) throw std::runtime_error("Cannot write temporary TOML");
    }
    if (readFile(path)!=before || !MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))
        throw std::runtime_error("TOML changed or busy, retrying");
}
