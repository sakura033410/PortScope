// From the project root: g++ -std=c++20 -Os -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00
// -static -DPORTSCOPE_SERIAL_TEST -Wno-narrowing tests/migration_test.cpp canvas.cpp controls.cpp
// model.cpp layout.cpp monitor.cpp commands.cpp dialogs.cpp plot.cpp protocol.cpp tools.cpp serial.cpp
// placement.cpp -ld2d1 -ldwrite -ldwmapi -luxtheme -lcomctl32 -lcomdlg32 -lshcore -lgdi32 -lole32 -luuid
// -lshell32 -o migration_test.exe
#include "../app.hpp"

#ifndef PORTSCOPE_SERIAL_TEST
#error This test requires the offline serial backend.
#endif

namespace serial_backend {
std::vector<PortInfo> enumerate() { return {}; }
std::unique_ptr<Wire> attach(const PortInfo&,const SerialConfig&) {
    throw runtime_error("Unexpected attempt to open a serial port");
}
}

namespace {
int failures = 0;
void expect(bool ok,const string& message) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr,"FAIL: %s\n",message.c_str());
}

// Keep the production backup/corruption paths active. An invisible window
// receives SetWindowPos calls; only the serial-device discovery is stubbed.
struct Sandbox {
    HWND window = nullptr;
    wstring dir,path,backup;
    Sandbox() {
        wchar_t temp[MAX_PATH+1]{};
        DWORD n=GetTempPathW(MAX_PATH,temp);
        if (!n || n>=MAX_PATH) throw runtime_error("Temporary directory unavailable");
        dir=wstring(temp)+L"PortScope-迁移-"+std::to_wstring(GetCurrentProcessId())+
            L"-"+std::to_wstring(GetTickCount64());
        path=dir+L"\\sessions.json";
        backup=dir+L"\\sessions.pre-native.json";
        if (!CreateDirectoryW(dir.c_str(),nullptr)) throw runtime_error("Cannot create isolated directory");
        window=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP,0,0,16,16,
                               nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!window) {
            RemoveDirectoryW(dir.c_str());
            throw runtime_error("Cannot create test window");
        }
    }
    ~Sandbox() {
        DestroyWindow(window);
        DeleteFileW(path.c_str());
        DeleteFileW(backup.c_str());
        RemoveDirectoryW(dir.c_str());
    }
    void load(App& app) const {
        app.hwnd=window;
        app.home=dir;
        app.load();
    }
    J saved() const { return J::parse(readFile(path)); }
};

// Independent data from the legacy app.js cmd()/configOf(), plot.js settings()
// and protocol.js config() contracts, not from the new native serializers.
J command(string text,int form=0,int eol=0) {
    return {{"text",text},{"form",form},{"eol",eol},{"code","UTF-8"},
            {"check","无"},{"name",""},{"gap",500}};
}
J defaults() {
    return J::array({command("Hello, world!",0,3),command("00 FF 55 AA",1),
                     command("01 02 03 04",1),command("0D 0A",1)});
}
J v105() {
    J cfg=J::parse(R"({
        "active":"COM88","tabs":["LOOP","COM88"],"dark":true,"dense":true,
        "collapsed":true,"alwaysOnTop":true,"hexRatio":0.5237,
        "sidebarWidth":315,"sendHeight":205,
        "sessions":{
            "COM88":{
                "config":{"baud":250000,"bits":7,"stop":1.5,"parity":"E","flow":"software",
                          "dtr":true,"rts":false,"auto":false},
                "mode":1,"time":false,"follow":false,"decode":"GBK","every":175,
                "draft":{"text":"温度?","form":0,"eol":3,"check":"XOR","code":"GBK"},
                "history":[{"text":"01 03 00 00 00 02","form":1,"eol":0,"check":"CRC16","code":"ASCII"}],
                "plot":{"range":"-1000","separate":true,
                    "source":{"format":"binary","tx":true,"split":"bar","line":"cr","prefix":"CH",
                              "head":"AA 55","tail":"0D 0A","length":8,
                              "fields":[{"at":2,"le":false,"type":"Float32","factor":0.75,"bias":-6}]},
                    "channels":[]},
                "protocol":{"mode":"custom","byMode":{},
                    "fields":[{"name":"温度","unit":"℃","type":"INT16","offset":2,
                               "endian":"BE","scale":0.1,"bias":-5}]}
            },
            "LOOP":{"config":{"baud":9600},"mode":0,"every":733,"decode":"UTF-16LE","history":[]},
            "COM99":{"config":{"baud":57600},"decode":"ASCII","history":[]}
        }
    })");
    auto& port=cfg["sessions"]["COM88"];
    for (int i=1;i<=32;++i)
        port["plot"]["channels"].push_back({{"name","传感器 "+to_string(i)},{"unit","mV"},
                                             {"visible",i%2!=0},{"color","#12ab34"}});
    for (string key:{"raw","custom","modbus","at"}) {
        string method=key=="modbus"?"rtu":key=="at"?"line":key=="custom"?"marks":"idle";
        port["protocol"]["byMode"][key]={{"method",method},{"ms",75},{"length",16},
            {"delimiter","0D 0A"},{"header","A5 5A"},{"tail","FF"},{"slave",key=="modbus"}};
    }
    auto cmd=command("AA 55",1);
    cmd.update({{"name","读取"},{"enabled",false},{"gap",876},{"check","SUM8"}});
    cfg["shortcuts"]=J::array({cmd,command("查询",0,1),cmd});
    return cfg;
}

// Adding native defaults is fine; changing an existing value or list order is not.
void containsAll(const J& saved,const J& source,const string& path) {
    if (source.is_object() || source.is_array()) {
        expect(saved.type()==source.type(),path+" type");
        if (source.is_array()) expect(saved.size()==source.size(),path+" length");
        for (auto& [id,value]:source.items()) {
            J::json_pointer p("/"+id);
            if (!saved.contains(p)) expect(false,path+"/"+id+" missing");
            else containsAll(saved.at(p),value,path+"/"+id);
        }
    } else if (source.is_number_float() && saved.is_number()) {
        expect(std::abs(saved.get<double>()-source.get<double>())<1e-6,path+" numeric value");
    } else expect(saved==source,path+" value");
}

void current() {
    Sandbox box;
    J source=v105();
    const auto original=source.dump(2);
    writeFile(box.path,original);
    {
        App a;
        box.load(a);
        expect(!a.readonly && a.active=="COM88" && a.tabs==vector<string>{"LOOP","COM88"},"active tab and ordering");
        expect(a.dark && a.collapsed && a.dense && a.pinned,"appearance");
        expect(a.sideWidth==315 && a.sendHeight==205 && std::abs(a.ratio-.5237)<1e-6,"split positions");
        expect(a.tab().cfg.baud==250000 && a.sessions.at("LOOP").cfg.baud==9600,"per-port configuration");
        expect(a.tab().state=="closed" && a.tab().draft.code=="GBK" && a.tab().history.size()==1,"draft and history");
        expect(a.commands.size()==3 && a.commands[0].gap==876 && !a.commands[0].enabled,"shared shortcuts");
        a.page(1);a.page(2);a.page(0);
        a.persist();
        containsAll(box.saved(),source,"v1.0.5");
        expect(readFile(box.backup)==original,"byte-for-byte backup");
    }
    App b;
    box.load(b);
    expect(!b.readonly,"native reload");
    b.tab().cfg.baud=921600;
    b.switchTo("COM99");
    expect(b.tab().cfg.baud==57600 && b.commands.size()==3,"closed session, shared commands");
    b.switchTo("COM88");
    b.persist();
    source["tabs"].push_back("COM99");
    source["sessions"]["COM88"]["config"]["baud"]=921600;
    containsAll(box.saved(),source,"second run");
    expect(readFile(box.backup)==original,"first backup is not replaced on restart");
}

void legacy() {
    J source=v105();
    source.erase("shortcuts");
    auto& ports=source["sessions"];
    J edited=command("0xAA,0xBB",1),duplicate=command("aa bb",1);
    edited.update({{"gap",19},{"enabled",false}});
    duplicate.update({{"gap",300},{"code","GBK"}});
    auto extra=command("AT+INFO?",0,3),inactive=command("PING",0,2);
    ports["COM88"]["shortcuts"]=J::array({edited,edited});
    ports["LOOP"]["shortcuts"]=defaults();
    ports["LOOP"]["shortcuts"].push_back(duplicate);
    ports["LOOP"]["shortcuts"].push_back(extra);
    ports["COM99"]["shortcuts"]=J::array({inactive});
    auto check=[&](const J& expected) {
        Sandbox box;
        writeFile(box.path,source.dump());
        App a;
        box.load(a);
        expect(!a.readonly,"legacy migration");
        a.persist();
        auto result=box.saved();
        containsAll(result.at("shortcuts"),expected,"legacy");
        for(auto& port:result.at("sessions")) expect(!port.contains("shortcuts"),"per-port list removed");
    };
    check(J::array({edited,edited,extra,inactive}));
    ports["COM88"]["shortcuts"]=defaults();
    ports["COM88"]["shortcuts"][0]["gap"]=73;
    ports["LOOP"]["shortcuts"]=defaults();
    ports["COM99"].erase("shortcuts");
    check(ports["COM88"]["shortcuts"]);
    ports["COM88"]["shortcuts"]=J::array();
    check(J::array());
    source["shortcuts"]=J::array();
    ports["COM88"]["shortcuts"]=J::array({edited});
    check(J::array());
}

void damaged() {
    for (const string payload:{"{\"sessions\":","[]",R"({"shortcuts":[{"text":"bad"}]})",
                               R"({"sessions":"invalid","tabs":["LOOP"]})"}) {
        Sandbox box;
        writeFile(box.path,payload);
        App a;
        box.load(a);
        expect(a.readonly && a.active=="LOOP","invalid profile: read-only fallback for "+payload);
        a.persist();
        expect(readFile(box.path)==payload,"invalid profile: untouched for "+payload);
    }
}

void extensions() {
    J source=v105();
    auto& port=source["sessions"]["COM88"];
    J marker={{"saved",true},{"revision",22}};
    source["extra"]=port["extra"]=port["config"]["extra"]=marker;
    source["shortcuts"][0]["extra"]=port["draft"]["extra"]=port["history"][0]["extra"]=marker;
    port["plot"]["extra"]=port["protocol"]["extra"]=marker;
    Sandbox box;
    writeFile(box.path,source.dump());
    App a;
    box.load(a);
    a.page(1);a.page(2);a.page(0);
    a.persist();
    containsAll(box.saved(),source,"extensions");
}
}

int main() {
    try {
        current();legacy();damaged();extensions();
    } catch (const std::exception& e) {
        std::fprintf(stderr,"Migration test failed: %s\n",e.what());
        return 2;
    }
    if (failures) return 1;
    std::puts("v1.0.5, backup/reload, legacy command merging, invalid profiles and extension preservation passed.");
}
