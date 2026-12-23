// From the project root: g++ -std=c++20 -DNOMINMAX -DUNICODE -D_UNICODE -Os -static
// plot.cpp tests/plot_test.cpp -lcomdlg32 -o plot_test.exe
#include "../plot.hpp"
#include <cassert>
#include <cstdio>
#include <map>
using std::string;
using std::vector;

struct TestUI : UI {
    vector<string> texts;
    std::map<string,string> edits;
    std::map<string,int> choices;
    string saved;
    int changes=0;
    void fill(R,Color,float,float) override {}
    void stroke(R,Color,float,float) override {}
    void line(float x,float y,float a,float b,Color,float) override {
        assert(std::isfinite(x+y+a+b));
    }
    void circle(float x,float y,float,Color) override { assert(std::isfinite(x+y)); }
    void text(R,const string& v,Color,float,bool,int,bool) override {texts.push_back(v);}
    float measure(const string& s,float,bool,bool) override {return s.size()*7.f;}
    void icon(R,const string&,Color,float) override {}
    void clip(R) override {}
    void unclip() override {}
    bool button(R r,const string&,int,bool enabled,const string&) override {return enabled&&hit(r);}
    bool check(R r,const string&,bool& v,bool enabled) override {
        if (enabled && hit(r)) {v=!v;return true;}return false;
    }
    bool combo(R,const vector<string>& items,int& n,bool) override {
        auto it=choices.find(items.front());
        if(it==choices.end()) return false;
        n=it->second;choices.erase(it);return true;
    }
    bool edit(R,const string& name,string& v,const string&,bool,bool) override {
        auto it=edits.find(name);
        if(it==edits.end()) return false;
        v=it->second;edits.erase(it);return true;
    }
    void tooltip(const string&) override {}
    void toast(const string&,bool) override {}
    void changed() override {changes++;}
    void redraw() override {}
    void copy(const string&) override {}
    bool save(const string&,const string& data) override {saved=data;return true;}
    void fillBytes(const Bytes&) override {}
    void hand() override {}
    bool has(const string& s)const{return std::find(texts.begin(),texts.end(),s)!=texts.end();}
    void draw(Plot& p,float x=-1,float y=-1,bool click=false) {
        texts.clear();mx=x;my=y;clicked=click;p.draw(*this,{0,0,940,550});clicked=false;
    }
};
int main(){
    TestUI u;
    Plot p;
    auto put=[&](const string& s,bool tx=false,int64_t ms=1357041600000LL){
        p.push({ms,tx,Bytes(s.begin(),s.end())});
    };
    put("1.5,2\r"); put("\n3."); put("5,-8e1\n5.5,7.7\r\nnot data\n");put("6.7,1\n",true);
    assert(p.channelCount()==2&&p.sampleCount()==3);
    u.draw(p);
    assert(u.has("3.5")&&u.has("-80")&&u.has("忽略 1 帧"));
    u.draw(p,720,25,true);put("900,2\n");u.draw(p,800,25,true);
    assert(u.saved.find("1357041600000,3.5,-80")!=string::npos&&u.saved.find("900")==string::npos);
    u.draw(p,720,25,true);assert(p.csv().find("900,2")!=string::npos);
    p.clear();put("other:3,1\n");put("da");put("ta:-42,6\n");
    u.draw(p,60,25,true);
    u.choices["分隔符文本"]=1;
    u.draw(p);u.edits["plot-prefix"]="data";u.draw(p,700,390,true);
    assert(p.settings()["source"]["prefix"]=="data" && p.sampleCount()==1);
    assert(p.csv().find(",-42,6")!=string::npos);
    p.init({{"source",{{"format","fire"},{"line","cr"},{"prefix","通道"}}}});
    put("通道:2,3\r通道:4,5\r");assert(p.sampleCount()==2);
    p.init({{"source",{{"format","float"}}}});
    float vals[]{1.5f,-44.f,INFINITY,8.25f,4.75f,INFINITY};
    const auto* bytes=reinterpret_cast<const uint8_t*>(vals);
    p.push({1,false,Bytes(bytes,bytes+10)});p.push({1,false,Bytes(bytes+10,bytes+20)});
    p.push({1,false,Bytes(bytes+20,bytes+24)});
    assert(p.csv().find("1,1,1.5,-44\r\n2,1,8.25,4.75")!=string::npos);
    J source={{"format","binary"},{"length",7},{"head","AA 55"},{"tail","0D"},
              {"fields",J::array({{{"type","Int16"},{"at",2},{"factor",.25}},{{"type","Uint16"},{"at",4},{"le",false}}})}};
    p.init({{"source",source}});
    p.push({0,false,{0,0,170}}); p.push({1,false,{85,8,0,2}});
    p.push({2,false,{1,13,170,85,0,0,0,0,7,170,85,252,255,0,12,13}});
    assert(p.csv().find("1,2,2,513\r\n2,2,-1,12")!=string::npos);
    u.draw(p);assert(u.has("忽略 1 帧"));
    auto saved=p.settings();p.init(saved);assert(saved==p.settings());
    u.draw(p,50,25,true);
    u.edits["plot-length"]="2";
    u.draw(p,700,452,true);u.draw(p);
    assert(u.has("帧长需包含帧头和帧尾")&&saved==p.settings());
    u.edits["plot-length"]="8";u.draw(p,700,452,true);
    assert(p.settings()["source"]["length"]==8);

    p.init({{"source",{{"tx",true},{"line","lf"}}},{"range","-100"}});
    put("9\n");put("  +1e2  ; .05 | -1. \t2\n",true);
    assert(p.csv().find(",100,0.05,-1,2")!=string::npos);
    put("1,,2\n1,+-2\nnan\n1,2,\n"+string(4096,'1')+"\n6,5\n",true);
    u.draw(p);assert(p.sampleCount()==2&&u.has("忽略 5 帧"));
    for(int i=0;i<700;i++) put(std::to_string(i)+",1,2\n",true,1357041600000LL+17*i);
    u.draw(p,310,150,true);
    assert(u.has("649.5"));
    u.draw(p);
    assert(std::any_of(u.texts.begin(),u.texts.end(),[](const auto& t){return t.starts_with("锁定 #");}));
    u.wheel=1;u.draw(p,350,140);u.draw(p);assert(u.has("已暂停 · 702 点"));
    u.draw(p,720,25,true);
    u.edits["plot-channel-0-name"]="A";u.edits["plot-channel-0-unit"]="V";
    u.draw(p,90,457,true);u.draw(p,225,457,true);
    assert(p.csv().find("A (V)")!=string::npos);
    u.draw(p,22,457,true);assert(p.settings()["channels"][0]["visible"]==false);
    u.dark=true;u.draw(p);assert(p.settings()["channels"][0]["color"]=="#5edcba");
    p.init(J{});string rows;
    for(int i=0;i<20005;++i) rows+="42\n";
    put(rows);assert(p.sampleCount()==20000);
    auto csv=p.csv();assert(std::count(csv.begin(),csv.end(),'\n')==20001);
    assert(csv.find("\r\n6,1357041600000,42\r\n")!=string::npos);
    p.clear();assert(p.csv().empty());
    std::puts("Plot: 4 formats, framing/replay, pause, statistics, CSV, cursor, zoom, appearance, 20k cap OK");
}
