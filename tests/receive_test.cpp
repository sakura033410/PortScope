// PowerShell, after .\build.ps1 (the test TU must be compiled without -DNDEBUG):
// $obj = Get-ChildItem build/*.o | Where-Object Name -notin main.o,selftest.o | ForEach-Object { "build/" + $_.Name }
// g++ -std=c++20 -Os -static -DUNICODE -D_UNICODE -DNOMINMAX -D_WIN32_WINNT=0x0A00 tests/receive_test.cpp $obj -ld2d1 -ldwrite -ldwmapi -luxtheme -lcomctl32 -lcomdlg32 -lsetupapi -ladvapi32 -lshcore -lgdi32 -lole32 -luuid -lshell32 -o build/receive_test.exe
// .\build\receive_test.exe
#include "../app.hpp"
#include <cassert>

#ifdef NDEBUG
#error Enable assertions in this test
#endif

namespace {
// Synthetic reads only. No serial device, application window or settings file.
int mode(const string& name){
    for(size_t i=0;i<std::size(rxRules);++i)if(name==rxRules[i].id)return int(i);
    throw runtime_error("Unknown mode: "+name);
}
void feed(Tab& t,int64_t ms,Bytes b,bool tx=false){
    SerialEvent e;e.type="data";e.port=t.id;e.ms=ms;e.tx=tx;e.bytes=std::move(b);t.append(e);
}
void text(Tab& t,int64_t ms,const string& s,bool tx=false){
    feed(t,ms,encode(s,t.decoder),tx);
}
void regroup(Tab& t,const string& id){t.rxMode=mode(id);t.recode();}
Bytes joined(const Tab& t){
    Bytes all;
    for(auto& row:t.log)all.insert(all.end(),row->bytes.begin(),row->bytes.end());
    return all;
}

void settings(){
    for(const auto& rule:rxRules){
        Tab a;a.init("COM91",J{{"rxGrouping",rule.id},{"decode","GBK"}});
        assert(a.rxMode==mode(rule.id));
        J j={{"unknown",19}};a.persist(j);
        assert(j.at("unknown")==19&&j.at("rxGrouping")==rule.id);
        Tab b;b.init("COM91",j);
        assert(b.rxMode==a.rxMode&&b.decoder=="GBK"&&b.log.empty());
    }
    Tab old,bad;old.init("LOOP",J::object());bad.init("COM92",J{{"rxGrouping","obsolete"}});
    assert(old.rxMode==mode("auto")&&bad.rxMode==old.rxMode);
}

void splitText(const string& code,const string& policy,const vector<string>& lines){
    string whole;for(auto& s:lines)whole+=s;
    auto bytes=encode(whole,code);
    // One read, split at each possible byte, and all single-byte reads.
    for(size_t cut=0;cut<=bytes.size();++cut){
        Tab t;t.decoder=code;t.rxMode=mode(policy);
        auto gap=policy=="lines"?200:2;
        if(cut==0){
            for(size_t i=0;i<bytes.size();i++)feed(t,1000+i*gap,{bytes[i]});
        }else{
            feed(t,1000,Bytes(bytes.begin(),bytes.begin()+cut));
            feed(t,1000+gap,Bytes(bytes.begin()+cut,bytes.end()));
        }
        bool correct=t.log.size()==lines.size();
        for(size_t i=0;correct&&i<lines.size();++i)
            correct=t.log[i]->bytes==encode(lines[i],code)&&t.log[i]->decoded==lines[i];
        if(!correct){
            string got;
            for(auto& row:t.log)got+=" ["+hex(row->bytes)+"]";
            throw runtime_error(code+" "+policy+", "+(cut?"split at "+to_string(cut):"byte by byte")+
                                ": expected "+to_string(lines.size())+" rows, got"+got);
        }
        assert(t.rx==bytes.size()&&t.total==t.rx&&t.carry[0].empty());
        regroup(t,"raw");assert(joined(t)==bytes&&t.log.size()==t.blocks.size());
        regroup(t,policy);assert(t.log.size()==lines.size()&&t.rx==bytes.size()&&joined(t)==bytes);
    }
}

void boundaries(){
    for(int gap:{5,20,30,50,100}){
        Tab t;t.rxMode=mode(gap==30?"auto":"gap"+to_string(gap));
        text(t,100,"A");text(t,100+gap-1,"B");text(t,100+2*gap-2,"C");
        text(t,100+3*gap-2,"D");
        assert(t.log.size()==2&&t.log[0]->decoded=="ABC"&&t.log[0]->ms==100);
        assert(t.log[1]->decoded=="D"&&t.log[1]->ms==100+3*gap-2);
    }
    for(string policy:{"auto","lines","gap100"}){
        Tab t;t.rxMode=mode(policy);
        text(t,100,"x");text(t,100,"1\n2",true);text(t,100,"3",true);text(t,101,"y");
        t.streamStart=true;text(t,102,"z");t.recode();
        assert(t.log.size()==5&&t.rx==3&&t.tx==4);
        assert(t.log[1]->tx&&t.log[1]->decoded=="1\n2"&&t.log[2]->tx);
        assert(t.log[3]->decoded=="y"&&t.log[4]->decoded=="z");
    }
    Tab t;feed(t,100,{0xe4,0xb8});t.streamStart=true;text(t,101,"Next");t.recode();
    assert(t.log.size()==2&&t.log.back()->decoded=="Next");
    feed(t,102,{0xe4});t.clear();
    assert(t.blocks.empty()&&t.log.empty()&&!t.total&&t.carry[0].empty());
    text(t,103,"OK");assert(t.log.front()->decoded=="OK");
}

void binary(){
    Bytes data(256);for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i);
    for(string policy:{"auto","gap5","gap20","gap50","gap100"}){
        Tab t;t.rxMode=mode(policy);
        feed(t,900,{1,3,2,13,10,25,79});
        assert(t.log.size()==1&&t.log.front()->bytes.size()==7);
        t.clear();
        for(size_t i=0;i<data.size();++i)feed(t,1000+i,{data[i]});
        assert(t.log.size()==1&&t.log.front()->bytes==data);
        regroup(t,"raw");assert(t.log.size()==256);
        regroup(t,"lines");assert(t.log.size()==3&&joined(t)==data);
        regroup(t,policy);assert(t.log.size()==1&&t.log.front()->bytes==data&&t.rx==263);
    }
}

void pauseAndSearch(){
    Tab t;t.query="left-right";text(t,100,"left");
    t.selected=t.log.back();t.selected->key=42;t.pause(true);text(t,108,"-right");
    assert(t.held.size()==1&&t.held.front()==t.selected&&!t.selected->match);
    assert(t.selected->decoded=="left"&&t.selected->key==42);
    assert(t.log.back()->decoded=="left-right"&&t.log.back()->match&&t.log.back()->key==-1);
    t.pause(false);assert(t.held.empty()&&t.selected==t.log.back());
    regroup(t,"raw");t.selected=t.log.back();t.pause(true);regroup(t,"auto");
    assert(t.held.size()==2&&t.selected->decoded=="-right"&&t.log.size()==1);
    t.pause(false);assert(t.selected==t.log.front()&&t.selected->decoded=="left-right");
    t.query="74 2D 72";t.filter();assert(t.selected->match);
}

void replay(){
    Tab t;t.plot=std::make_unique<Plot>();t.protocol=std::make_unique<Protocol>();
    t.protocol->init(J{{"mode","raw"}});
    text(t,1000,"1,");text(t,1005,"2\r");text(t,1008,"\n3,4\n");text(t,1011,"x",true);
    assert(t.log.size()==3&&t.plot->sampleCount()==2&&t.protocol->frameCount()==4);
    auto wave=t.plot->csv(),frames=t.protocol->csv();
    for(auto& rule:rxRules)regroup(t,rule.id);
    Plot p;Protocol q;q.init(J{{"mode","raw"}});
    for(auto& b:t.blocks){p.push(b);q.push(b);}
    assert(wave==t.plot->csv()&&wave==p.csv()&&frames==t.protocol->csv()&&frames==q.csv());
}

void pressure(){
    // Force raw block eviction in the middle of a grouped line.
    Tab t;for(int i=0;i<21000;++i)feed(t,i,{uint8_t('A'+i%26)});
    assert(t.rx==21000&&t.blocks.size()<=20000&&t.blocks.size()==t.total);
    assert(t.baseOffset+t.total==t.rx&&t.dropped>0);
    Bytes expected;for(size_t i=t.baseOffset;i<t.rx;++i)expected.push_back(uint8_t('A'+i%26));
    assert(joined(t)==expected);regroup(t,"raw");assert(joined(t)==expected);
    regroup(t,"auto");assert(joined(t)==expected&&t.log.front()->ms==int64_t(t.baseOffset));
    // One driver read can contain more lines than the monitor can retain.
    Tab many;Bytes data(21000,'\n');feed(many,1,data);
    assert(many.log.size()<=20000&&many.total==data.size());
    regroup(many,"raw");assert(many.log.size()==1&&many.log.front()->bytes==data);

    // Reach the byte limit first; dropping old reads must not affect the RX counter.
    Tab large;large.rxMode=mode("raw");
    for(int i=0;i<260;++i)feed(large,i,Bytes(32768,uint8_t(i)));
    assert(large.total<=8388608&&large.rx==260*32768&&large.baseOffset+large.total==large.rx);
    assert(large.log.size()==large.blocks.size()&&large.dropped==260-large.log.size());
    for(auto& r:large.log)assert(r->bytes.size()==32768&&r->bytes.front()==uint8_t(r->ms));
}
}

int main(){
    try{
        settings();boundaries();binary();pauseAndSearch();replay();pressure();
        for(string policy:{"auto","lines"})
            for(string code:{"UTF-8","GBK","UTF-16LE"})
                splitText(code,policy,{"温度=25\r\n","上限\n","\r\n","OK\r","末尾"});
        // U+4E0A starts with 0A in UTF-16LE; after a CR its first byte alone is ambiguous.
        for(string policy:{"auto","lines"})
            splitText("UTF-16LE",policy,{"A\r","上限\r\n","😀\n"});
        std::puts("Receive grouping, codecs, timestamps, pause, replay and retention passed.");
    }catch(const std::exception& e){
        std::fprintf(stderr,"Failure: %s\n",e.what());return 1;
    }
}
