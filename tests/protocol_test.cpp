// From the project root: g++ -std=c++20 -Os -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00
// -static tests/protocol_test.cpp serial.cpp -lsetupapi -ladvapi32 -o protocol_test.exe
// Include the private decoder here so the app does not need a public test-only API.
#include "../protocol.cpp"
#include <cassert>
using namespace proto;

namespace {
struct Sample: Decoder {
    Sample(const string& mode,J split=J::object(),J fields={}){
        cfg=Config(J{{"mode",mode},{"byMode",{{mode,split}}},{"fields",fields}});
    }
    void send(const Bytes& b,bool tx=false,int64_t ms=1000){push({ms,tx,b});}
    const Frame& frame(size_t i)const{return output.rows.at(i);}
    Detail view(size_t i)const{return inspect(frame(i),cfg);}
};
Bytes bytes(const string& s){return {s.begin(),s.end()};}
Bytes crcFrame(const string& s){
    auto b=parseHex(s);
    auto c=crc16(b);
    b.push_back(uint8_t(c));b.push_back(uint8_t(c>>8));
    return b;
}
template<class F> void rejects(F f){
    try{f();}catch(const std::exception&){return;}
    assert(false);
}
void framing(){
    Sample p("raw");p.send({0,1,252,255,10});p.send({99},true);
    assert(p.view(0).summary=="00 01 FC FF 0A"&&p.output.rows.size()==2&&p.frame(1).tx);
    assert(Config(J()).mode==Raw);
    Sample f("raw",{{"method","fixed"},{"length",3}});
    f.send({1});f.send({8,9},true,1001);f.send({2,3,4,5,6,7},false,1002);f.send({10},true,1003);
    assert(f.output.rows.size()==3&&f.waiting()==1);
    assert(!f.frame(0).tx&&f.frame(0).ms==1000&&f.frame(0).bytes==Bytes({1,2,3}));
    assert(!f.frame(1).tx&&f.frame(1).ms==1002&&f.frame(1).bytes==Bytes({4,5,6}));
    assert(f.frame(2).tx&&f.frame(2).ms==1001&&f.frame(2).bytes==Bytes({8,9,10}));
    Sample g("raw",{{"method","idle"},{"ms",20}});
    g.send({1});g.send({2},false,1019);g.send({3},false,1039);
    assert(g.output.rows.size()==1);g.idle(1058);assert(g.output.rows.size()==1);
    g.idle(1059);assert(g.frame(0).bytes==Bytes({1,2})&&g.frame(1).bytes==Bytes({3}));
    Sample m("raw",{{"method","marks"},{"header","AA 55"},{"tail","0D 0A"}});
    m.send({12,11,170});m.send({85,1,2,13});m.send({10,170,85,3,13,10,4,5,170});m.send({85,6,13,10});
    assert(m.output.rows.size()==3&&m.view(0).summary=="AA 55 01 02 0D 0A");
    assert(m.view(1).summary=="AA 55 03 0D 0A"&&m.view(2).summary=="AA 55 06 0D 0A");
}
void atCommands(){
    Sample d("at",{{"method","delimiter"},{"delimiter","0D 0A"}});
    d.send(bytes("AT+GMR\r"),true);d.send(bytes("OK\r\n+CME ERROR: 12\r\n+MODE: 1\r"));d.send({10});d.send({10},true);
    assert(d.view(0).ok=="成功"&&d.view(1).issue=="AT 错误");
    assert(d.view(2).fields.back()==std::make_pair(string("内容"),string("1")));
    assert(d.view(3).summary=="AT+GMR"&&!d.waiting());
    Sample a("at");a.send(bytes("AT\r"),true);a.send(bytes("OK\r"),false,1005);
    a.send(bytes("\nREADY\n> "),false,1010);a.idle(1070);
    assert(a.frame(0).bytes==bytes("OK\r\n")&&a.frame(1).bytes==bytes("READY\n"));
    assert(a.frame(2).bytes==bytes("AT\r")&&a.frame(3).bytes==bytes("> ")&&!a.waiting());
    Sample exportCase("at");exportCase.send(bytes("=1+1\r\n+DATA: \"a,b\"\r\n"));
    auto result=csv(exportCase);
    assert(result.find("\"'=1+1\"")!=string::npos&&result.find("\"\"a,b\"\"")!=string::npos);
}
void fields(){
    J spec=J::array({
        {{"name","A"},{"offset",0},{"type","INT16"},{"endian","BE"},{"scale",.5},{"bias",2},{"unit","mV"}},
        {{"name","B"},{"offset",2},{"type","FLOAT32"},{"endian","LE"},{"scale",1},{"bias",0},{"unit",""}}
    });
    Sample p("custom",{},spec);p.send({255,250,0,0,192,63});p.send({255,250});
    assert(p.view(0).summary=="A=-1 mV  B=1.5"&&p.view(1).issue=="字段越界");
    assert(p.cfg.json()["fields"]==spec);
    spec[0]["offset"]=-1;
    rejects([&]{Field::parse(spec.at(0),0);});
    rejects([]{Framing().read({{"method","fixed"},{"length",0},{"ms",20}},Raw);});
}
void modbus(){
    assert(Protocol::buildQuery(1,3,0,2)==parseHex("01 03 00 00 00 02 C4 0B"));
    assert(makeQuery(1,3,0,10)==parseHex("01030000000AC5CD")&&crc16(bytes("123456789"))==0x4B37);
    rejects([]{makeQuery(0,3,0,2);});rejects([]{makeQuery(248,3,0,2);});
    rejects([]{makeQuery(1,6,0,2);});rejects([]{makeQuery(1,3,0,126);});
    rejects([]{makeQuery(1,3,65535,2);});rejects([]{makeQuery(1,2,0,2001);});
    rejects([]{number("","start",0,65535);});
    assert(number("0x20","start",0,65535)==32&&makeQuery(247,1,32,2000).size()==8);
    Sample idle("modbus",{{"method","idle"}});
    idle.send(makeQuery(1,3,30,1),true);idle.send(crcFrame("0103021234"),false,1010);idle.idle(1100);
    assert(idle.frame(1).query&&idle.frame(1).query->start==30);
    Sample p("modbus");
    auto req=makeQuery(1,3,32,2),rsp=crcFrame("01 03 04 00 01 01 02"),bad=rsp;
    bad.back()^=1;
    p.send({req.begin(),req.begin()+4},true);p.send({req.begin()+4,req.end()},true,1002);
    p.send({rsp.begin(),rsp.begin()+5},false,1011);
    Bytes rest(rsp.begin()+5,rsp.end());
    rest.insert(rest.end(),bad.begin(),bad.end());rest.insert(rest.end(),rsp.begin(),rsp.end());
    p.send(rest,false,1012);
    assert(p.output.rows.size()==4&&p.view(1).issue.empty()&&p.frame(1).query->start==32);
    assert(p.view(1).fields.back()==std::make_pair(string("0x0021"),string("0x0102 · 258")));
    assert(p.view(2).issue=="CRC 错误"&&p.view(2).fields.back().second.find("应为")!=string::npos);
    assert(p.view(3).issue.empty()&&!p.frame(3).query);
    Sample slave("modbus",{{"slave",true}});
    slave.send(req);slave.send(crcFrame("01 83 02"),true);slave.send(req,true);
    assert(slave.view(1).issue=="异常应答"&&slave.frame(2).request);
    slave.send(crcFrame("01 03 03 00 01 02"),true);assert(slave.view(3).issue=="长度错误");
    slave.send({1,2});slave.idle(1200);assert(slave.view(4).issue=="帧过短");
    Sample bits("modbus");bits.send(makeQuery(1,1,0,5),true);bits.send(crcFrame("0101010D"));
    assert(bits.view(1).fields.back()==std::make_pair(string("0x0000"),string("1 0 1 1 0")));
}
void replay(){
    Sample p("raw");for(int i=0;i<4100;++i)p.send({uint8_t(i)},false,1000+i);
    assert(p.input.trimmed&&p.output.trimmed&&p.output.rows.size()==4096&&p.frame(0).ms==1004);
    p.cfg.methods[Raw].method=Fixed;p.replay();
    assert(p.output.rows.size()==512&&p.frame(0).bytes==Bytes({4,5,6,7,8,9,10,11}));
    Protocol api;api.init(p.cfg.json());assert(api.settings()==p.cfg.json());
    api.push({10,false,{1,2}});assert(api.waiting());api.push({20,false,{3,4,5,6,7,8,9}});
    assert(api.frameCount()==1&&api.csv().find("01 02 03 04 05 06 07 08")!=string::npos);
    api.clear();assert(!api.waiting()&&!api.frameCount());
}
}
int main(){
    framing();atCommands();fields();modbus();replay();
    std::puts("protocol: framing, AT, custom fields, Modbus, CSV, settings and replay passed.");
}
