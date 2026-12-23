// g++ -std=c++20 -DPORTSCOPE_SERIAL_TEST -DNOMINMAX -DUNICODE -Os -static serial.cpp tests/serial_test.cpp -o serial-test.exe
// Without the test driver define, only codec and LOOP run; no physical port is enumerated or opened.
#include "../serial.hpp"
#include <windows.h>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <stdexcept>
#include <thread>
using namespace std::chrono_literals;

namespace {
struct TemporaryFile {
    wchar_t path[MAX_PATH]{};
    TemporaryFile(const Bytes& body) {
        wchar_t folder[MAX_PATH]{};
        assert(GetTempPathW(MAX_PATH, folder) && GetTempFileNameW(folder,L"串口",0,path));
        FILE* f = _wfopen(path, L"wb");
        assert(f && fwrite(body.data(),1,body.size(),f)==body.size());
        fclose(f);
    }
    std::string contents() const {
        FILE* f = _wfopen(path,L"rb");
        assert(f);
        std::string text;
        for (int b; (b=fgetc(f))!=EOF;) text+=char(b);
        assert(!ferror(f));
        fclose(f);
        return text;
    }
    ~TemporaryFile() { DeleteFileW(path); }
};
template<typename F> void rejected(F run) {
    try { run(); }
    catch (const std::runtime_error&) { return; }
    assert(false && "Invalid input accepted");
}
struct Recorder {
    std::atomic<int> wakes{0};
    SerialTransport io{[this]{++wakes;}};
    std::vector<SerialEvent> seen;
    SerialEvent wait(const std::string& type, const std::string& state="", const std::string& id="") {
        auto until = std::chrono::steady_clock::now()+4s;
        while (std::chrono::steady_clock::now() < until) {
            auto events = io.poll(1);
            if (events.empty()) { std::this_thread::sleep_for(2ms); continue; }
            seen.emplace_back(std::move(events[0]));
            const auto& e = seen.back();
            if (e.type == type && (state.empty() || e.state == state) && (id.empty() || id == e.port)) return e;
        }
        throw std::runtime_error("Timeout: "+type+" "+state+" "+id);
    }
    Bytes stream(bool tx) const {
        Bytes out;
        for (const auto& e : seen) if (e.type=="data" && e.tx==tx)
            out.insert(out.end(), e.bytes.begin(), e.bytes.end());
        return out;
    }
};
void codecs() {
    assert(hex(parseHex("0x01,0X02 aaBB"))=="01 02 AA BB");
    for (auto s : {"1", "12G0", "00.01", "0x", " "}) rejected([&]{ parseHex(s); });
    for (auto code : {"UTF-8", "UTF-16LE", "GBK"}) {
        std::string text = std::string("串口测试，A")+char(0)+"招收";
        if (std::string(code)!="GBK") text+="🌕";
        auto bytes = encode(text,code);
        assert(decode(bytes,code)==text);
        Bytes tail;
        std::string split;
        for (uint8_t b : bytes) split += decodeChunk({b},code,tail);
        assert(split==text && tail.empty());
    }
    assert(decode({65,255},"ASCII")=="A·");
    rejected([]{ encode("🌕","GBK"); });
    rejected([]{ encode("中文","ASCII"); });
    assert(hex(packCommand("A",0,3,"UTF-16LE","无"),"")=="41000D000A00");
    assert(hex(packCommand("01 03 00 00 00 02",1,0,"UTF-8","CRC16"),"")=="010300000002C40B");
    Bytes v{255,1,2};
    assert(checksum(v,"XOR")==Bytes{252} && checksum(v,"LRC")==Bytes{254} && checksum(v,"SUM8")==Bytes{2});
}
void loopAndJobs() {
    Recorder r;
    auto& io = r.io;
    rejected([&]{ io.open("loop://"); });
    rejected([&]{ io.open("LOOP",SerialConfig{0}); });
    io.open("LOOP");
    r.wait("state","open");
    assert(r.wakes);
    rejected([&]{ io.open("LOOP"); });
    rejected([&]{ io.send("LOOP",{}); });
    rejected([&]{ io.sequence("LOOP",{{{1},0}},0); });
    io.sequence("LOOP",{{{'A'},10},{{'B'},20}},2);
    auto done=r.wait("job","done");
    assert(done.done==4 && done.total==4);
    assert(r.stream(false)==Bytes({'A','B','A','B'}));
    io.sequence("LOOP",{{{'X'},5000}},0);
    assert(r.wait("data").tx && !r.wait("data").tx);
    rejected([&]{ io.send("LOOP",{1}); });
    io.cancel("LOOP");
    assert(r.wait("job","cancelled").done==1);
    io.send("LOOP",{'Y'});
    assert(r.wait("data").tx && !r.wait("data").tx);
    assert(r.stream(true)==r.stream(false));
    r.seen.clear();
    Bytes raw(32770);
    for (size_t i=0;i<raw.size();++i) raw[i]=uint8_t(i);
    TemporaryFile file(raw);
    io.send_file("LOOP",file.path,"raw",0);
    assert(r.wait("job","done").done==raw.size());
    assert(r.stream(true)==raw && r.stream(false)==raw);
    r.seen.clear();
    Bytes lines{'A','\r','\n',0,255,'\n','B'};
    TemporaryFile lineFile(lines);
    io.send_file("LOOP",lineFile.path,"lines",20);
    r.wait("job","done");
    std::vector<int64_t> stamps;
    for (const auto& e : r.seen) if (e.tx) stamps.push_back(e.ms);
    assert(stamps.size()==3 && stamps[0]>1000000000000LL && stamps.back()-stamps[0]>=25);
    assert(r.stream(true)==lines);
    io.send_file("LOOP",file.path,"xmodem",0);
    r.wait("job","running");
    io.cancel("LOOP");
    r.wait("job","cancelled");
    io.close("LOOP");
    io.open("LOOP",SerialConfig{115200,7});
    rejected([&]{ io.send_file("LOOP",file.path,"xmodem",0); });
    io.shutdown();
    rejected([&]{ io.open("LOOP"); });
}

std::string expectedLog(const Recorder& r) {
    std::string text;
    for (const auto& e : r.seen) {
        if (e.type!="data") continue;
        std::time_t t=e.ms/1000;
        std::tm local{};
        assert(localtime_s(&local,&t)==0);
        char stamp[32];
        assert(std::strftime(stamp,sizeof stamp,"%Y-%m-%d %H:%M:%S.",&local));
        text+=stamp;
        text+=std::to_string(1000+e.ms%1000).substr(1);
        text+=e.tx?"\tTX\t":"\tRX\t";
        text+=hex(e.bytes,"")+"\r\n";
    }
    return text;
}

void captureBoundaries() {
    TemporaryFile log({0xEE}),other({}),empty({});
    Recorder r;
    auto& io=r.io;
    io.open("LOOP");
    // An empty file job can be submitted only after the preceding send has
    // enqueued both TX and RX. It adds no data, so the UI queue stays untouched.
    auto queuePair=[&](Bytes packet){
        io.send("LOOP",std::move(packet));
        auto until=std::chrono::steady_clock::now()+4s;
        for (;;) {
            try { io.send_file("LOOP",empty.path,"raw",0); return; }
            catch (const std::runtime_error&) {
                if (std::chrono::steady_clock::now()>=until) throw;
                std::this_thread::sleep_for(1ms);
            }
        }
    };
    queuePair({0xAA});
    io.capture("LOOP",log.path);
    io.capture("COM908",other.path); // tab without a device; no open/enumeration
    r.wait("job","done");
    assert(r.stream(true)==Bytes{0xAA});
    r.seen.clear();
    rejected([&]{io.capture("LOOP",std::wstring(log.path)+L"\\bad.log");});
    queuePair({0,13,10,0xFF});
    io.capture("LOOP",L"");
    auto saved=log.contents(); // stopped, still no poll of either record
    r.wait("job","done");
    assert(saved==expectedLog(r));
    assert(saved.find("\tTX\t000D0AFF\r\n")!=std::string::npos);
    assert(saved.find("\tRX\t000D0AFF\r\n")!=std::string::npos);
    queuePair({0xBB});
    r.wait("job","done");
    assert(log.contents()==saved);
    r.seen.clear();
    io.capture("LOOP",log.path);
    queuePair({1});
    io.close("LOOP");
    r.wait("state","closed");
    io.open("LOOP");
    queuePair({2});
    io.shutdown();
    auto tail=log.contents();
    r.wait("state","closed");
    assert(r.stream(false)==Bytes({1,2}) && tail==expectedLog(r));
    assert(other.contents().empty());
    rejected([&]{io.capture("LOOP",log.path);});
}

void captureFailure() {
    TemporaryFile log({});
    Recorder r;
    auto& io=r.io;
    io.capture("LOOP",log.path);
    // An independent byte-range lock makes WriteFile fail without modifying
    // disk permissions, filling a drive, or faking the production log writer.
    HANDLE h=CreateFileW(log.path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
                         nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    assert(h!=INVALID_HANDLE_VALUE);
    OVERLAPPED ov{};
    assert(LockFileEx(h,LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&ov));
    io.open("LOOP");
    io.send("LOOP",{1});
    auto error=r.wait("logError","","LOOP");
    assert(!error.message.empty());
    CloseHandle(h);
    HANDLE exclusive=CreateFileW(log.path,GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
    assert(exclusive!=INVALID_HANDLE_VALUE); // error closed the writer without a UI call
    CloseHandle(exclusive);
    io.capture("LOOP",log.path);
    io.send("LOOP",{2});
    while (r.stream(false).size()<2) r.wait("data");
    io.capture("LOOP",L"");
    assert(log.contents().find("\tRX\t02\r\n")!=std::string::npos);
    int errors=0;
    for (const auto& e:r.seen) if(e.type=="logError") ++errors;
    assert(errors==1);
}
}

#ifdef PORTSCOPE_SERIAL_TEST
namespace serial_backend {
std::atomic<bool> same{true}, unplug{false}, shortWrite{false};
std::atomic<int> opens{0};
std::mutex mutex;
std::vector<Bytes> writes;
Bytes replies;
SerialConfig reopened;
void inject(uint8_t b) { std::lock_guard g(mutex);replies.push_back(b); }
struct Sim : Wire {
    bool rts=false,dtr=false;
    Bytes read() override {
        std::this_thread::sleep_for(2ms);
        if(unplug)throw std::runtime_error("unplugged");
        std::lock_guard g(mutex);
        return std::exchange(replies,{});
    }
    unsigned pins() override {
        std::lock_guard g(mutex);
        return (rts?MS_CTS_ON:0)|(dtr?MS_DSR_ON:0);
    }
    void setLine(bool r,bool high) override {
        std::lock_guard g(mutex);
        (r?rts:dtr)=high;
    }
    size_t write(const uint8_t* p,size_t n,const std::atomic<bool>&) override {
        std::lock_guard g(mutex);
        writes.emplace_back(p,p+n);
        if(n==132||n==133||*p==4)
            replies.push_back(writes.size()==1||writes.size()==4?21:6);
        return shortWrite?2:n;
    }
};
std::vector<PortInfo> enumerate() {
    return {{"COM13","USB",same?"A":"B"},{"COM2","test",""}};
}
std::unique_ptr<Wire> attach(const PortInfo&,const SerialConfig& cfg) {
    std::lock_guard g(mutex);
    reopened=cfg;
    ++opens;
    return std::make_unique<Sim>();
}
}
namespace {
void hardwareSimulation() {
    using namespace serial_backend;
    auto ports=SerialTransport::ports();
    assert(ports[0].id=="COM2" && ports[1].id=="COM13" && ports[2].id=="LOOP");
    Recorder r;
    auto& io=r.io;
    SerialConfig cfg;
    cfg.reconnect=true;
    cfg.flow="hardware";
    io.open("COM2",cfg);
    rejected([&]{io.lines("COM2",true,false);});
    unplug=true;
    assert(r.wait("state","closed").message.find("手动重连")!=std::string::npos);
    unplug=false;
    cfg.flow="none";
    io.open("COM13",cfg);
    io.lines("COM13",true,true);
    auto pins=r.wait("pins","","COM13");
    if(!pins.cts)pins=r.wait("pins","","COM13");
    assert(pins.cts && pins.dsr && !pins.dcd);
    io.sequence("COM13",{{{'A'},3000},{{'B'},30}},0);
    assert(r.wait("data").bytes==Bytes{'A'});
    same=false;
    unplug=true;
    r.wait("state","waiting");
    rejected([&]{io.send("COM13",{1});});
    std::this_thread::sleep_for(1200ms);
    assert(opens==2);
    unplug=false;
    same=true;
    r.wait("state","open");
    assert(opens==3 && reopened.rts && reopened.dtr);
    assert(writes.size()==1);
    shortWrite=true;
    io.send("COM13",{'F','a','i','l'});
    assert(r.wait("data").bytes==Bytes({'F','a'}));
    r.wait("error");
    shortWrite=false;
    Bytes input(130);
    for(int i=0;i<130;++i)input[i]=uint8_t(i);
    TemporaryFile file(input);
    for(int handshake : {67,21}){
        {std::lock_guard g(mutex);writes.clear();}
        io.send_file("COM13",file.path,"xmodem",0);
        inject(uint8_t(handshake));
        auto e=r.wait("job","done");
        assert(e.total==130 && e.done==130);
        std::lock_guard g(mutex);
        assert(writes.size()==5 && writes[0]==writes[1] && writes[3]==Bytes{4} && writes[4]==Bytes{4});
        for (int seq=1;seq<=2;++seq) {
            auto& block=writes[seq];
            assert(block[0]==1 && block[1]==seq && block[2]==255-seq);
            for(int j=0;j<128;++j){
                int pos=(seq-1)*128+j;
                assert(block[j+3]==(pos<130?pos:0x1a));
            }
            auto trailer=hex(Bytes(block.begin()+131,block.end()),"");
            assert(trailer==(handshake==67?(seq==1?"E80A":"52B7"):(seq==1?"C0":"CD")));
        }
    }
    io.send_file("COM13",file.path,"xmodem",0);
    inject(24);
    r.wait("job","error");
    unplug=true;
    r.wait("state","waiting");
    io.close("COM13");
    r.wait("state","closed");
}
}
#endif

int main() {
    codecs();
    loopAndJobs();
    puts("Codec, LOOP, sequences, raw/line transfer and cancellation passed.");
    captureBoundaries();
    captureFailure();
    puts("Capture boundaries, exact log bytes, shutdown drain and file-error recovery passed.");
#ifdef PORTSCOPE_SERIAL_TEST
    hardwareSimulation();
    puts("Mock unplug/reconnect, pins, short-write and XMODEM retry/CRC/checksum/EOT passed.");
#endif
}
