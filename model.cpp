#include "app.hpp"
#include <charconv>
#include <set>
#include <cstring>

int integer(const string& s,int lo,int hi){
    int n=0;auto [p,e]=std::from_chars(s.data(),s.data()+s.size(),n);
    if(e!=std::errc{}||p!=s.data()+s.size()||n<lo||n>hi)throw runtime_error("请输入 "+to_string(lo)+" 至 "+to_string(hi)+" 之间的整数");
    return n;
}
static bool validId(const string& s){
    return s=="LOOP"||(s.size()>3&&s.starts_with("COM")&&s.find_first_not_of("0123456789",3)==string::npos);
}
static bool in(const vector<string>& v,const string& s){return std::find(v.begin(),v.end(),s)!=v.end();}
J Command::json()const{
    J out={{"text",text},{"form",form},{"eol",eol},{"code",code},{"check",check},{"name",name},{"gap",gap},{"enabled",enabled}};
    if(extra.is_object())out.update(extra);
    return out;
}
Command Command::from(const J& j){
    Command d;
    if(!j.is_object())throw runtime_error("无效的指令");
    d.text=j.at("text").get<string>();d.form=j.at("form");d.eol=j.at("eol");d.code=j.at("code");d.check=j.at("check");
    d.gap=j.value("gap",500);d.enabled=j.value("enabled",true);d.name=j.value("name","");
    if((d.form!=0&&d.form!=1)||d.eol<0||d.eol>3||!in(codes,d.code)||!in(checks,d.check)||d.gap<0||d.gap>86400000
        ||wide(d.text).size()>131072)throw runtime_error("无效的指令参数");
    for(auto& [key,value]:j.items()){
        if(key!="text"&&key!="form"&&key!="eol"&&key!="code"&&key!="check"&&key!="gap"&&key!="enabled"&&key!="name")d.extra[key]=value;
    }
    return d;
}
bool Command::same(const Command& b)const{return form==b.form&&text==b.text&&code==b.code&&eol==b.eol&&check==b.check;}
static vector<Command> list(const J& j){
    vector<Command> out;if(j.is_array())for(auto& item:j)out.push_back(Command::from(item));return out;
}
static J packList(const vector<Command>& v){J a=J::array();for(auto& d:v)a.push_back(d.json());return a;}
static vector<Command> restoreShortcuts(const J& prefs){
    if(prefs.contains("shortcuts")&&prefs.at("shortcuts").is_array())return list(prefs.at("shortcuts"));
    vector<Command> stock={{"Hello, world!",0,3},{"00 FF 55 AA",1},{"01 02 03 04",1},{"0D 0A",1}};
    if(!prefs.contains("sessions"))return stock;
    auto& sessions=prefs.at("sessions");
    vector<string> ids={prefs.value("active","")};
    if(prefs.contains("tabs"))for(auto& id:prefs.at("tabs"))if(id.is_string())ids.push_back(id);
    for(auto& [id,_]:sessions.items())ids.push_back(id);
    vector<vector<Command>> legacy;
    std::set<string> seen;
    for(auto& id:ids)if(seen.insert(id).second&&sessions.contains(id)&&sessions.at(id).contains("shortcuts"))
        legacy.push_back(list(sessions.at(id).at("shortcuts")));
    auto key=[](Command d){
        if(d.form){try{d.text=hex(parseHex(d.text));}catch(...){}d.code="UTF-8";}
        d.enabled=true;d.gap=500;d.extra=nullptr;return d.json().dump();
    };
    auto base=stock;bool chosen=false;
    for(auto& v:legacy){
        bool custom=v.size()!=stock.size(),modified=false;
        for(size_t i=0;i<v.size();i++){custom=custom||key(v[i])!=key(stock[i]);modified=modified||!v[i].enabled||v[i].gap!=500;}
        if(custom){base=v;break;}
        if(modified&&!chosen){base=v;chosen=true;}
    }
    seen.clear();for(auto& d:stock)seen.insert(key(d));for(auto& d:base)seen.insert(key(d));
    for(auto& v:legacy)for(auto& d:v)if(seen.insert(key(d)).second)base.push_back(d);
    return base;
}
void Tab::init(const string& port,const J& j){
    id=port;cfg.reconnect=true;
    if(!j.is_object())return;
    if(j.contains("config")&&j.at("config").is_object()){
        auto& v=j.at("config");
        cfg.baud=v.value("baud",115200);cfg.bits=v.value("bits",8);cfg.stop=v.value("stop",1.);
        cfg.parity=v.value("parity","N");cfg.flow=v.value("flow","none");cfg.rts=v.value("rts",false);cfg.dtr=v.value("dtr",false);
        cfg.reconnect=v.value("auto",true);
    }
    view=clamp(j.value("mode",2),0,2);time=j.value("time",true);follow=j.value("follow",true);
    decoder=j.value("decode","UTF-8");if(!in(codes,decoder))decoder="UTF-8";
    period=to_string(j.value("every",1000));
    if(j.contains("draft")&&j.at("draft").is_object())draft=Command::from(j.at("draft"));
    if(j.contains("history"))history=list(j.at("history"));
}
void Tab::persist(J& j){
    if(!j.is_object())j=J::object();
    j["config"].update({{"baud",cfg.baud},{"bits",cfg.bits},{"stop",cfg.stop},{"parity",cfg.parity},{"flow",cfg.flow},{"dtr",cfg.dtr},{"rts",cfg.rts},{"auto",cfg.reconnect}});
    j["mode"]=view;j["time"]=time;j["follow"]=follow;j["decode"]=decoder;
    try{j["every"]=integer(period,1);}catch(...){}
    j["draft"]=draft.json();j["history"]=packList(history);
    if(plot)j["plot"].update(plot->settings(),true);
    if(protocol)j["protocol"].update(protocol->settings(),true);
}
void App::load(){
    refresh();
    wstring file=home+L"\\sessions.json";
    try{
        if(GetFileAttributesW(file.c_str())!=INVALID_FILE_ATTRIBUTES){
            prefs=J::parse(readFile(file,128*1024*1024));
            if(!prefs.is_object()||(prefs.contains("sessions")&&!prefs.at("sessions").is_object())||
               (prefs.contains("tabs")&&!prefs.at("tabs").is_array())||
               (prefs.contains("shortcuts")&&!prefs.at("shortcuts").is_array()))throw runtime_error("格式错误");
            if(prefs.contains("sessions"))for(auto& s:prefs.at("sessions")){
                if(!s.is_object())throw runtime_error("无效的串口配置");
                for(auto key:{"config","draft","protocol","plot"})
                    if(s.contains(key)&&!s.at(key).is_null()&&!s.at(key).is_object())throw runtime_error("无效的串口配置");
                for(auto key:{"history","shortcuts"})
                    if(s.contains(key)&&!s.at(key).is_array())throw runtime_error("无效的指令列表");
            }
            if(!testing&&!CopyFileW(file.c_str(),(home+L"\\sessions.pre-native.json").c_str(),TRUE)&&GetLastError()!=ERROR_FILE_EXISTS)
                throw runtime_error("无法创建升级备份");
        }
        commands=restoreShortcuts(prefs);
        if(!prefs["sessions"].is_object())prefs["sessions"]=J::object();
        for(auto& v:prefs["sessions"])if(v.is_object())v.erase("shortcuts");
        if(prefs["tabs"].is_array())for(auto& j:prefs["tabs"])if(j.is_string()&&validId(j))switchTo(j);
        string id=prefs.value("active","");switchTo(validId(id)?id:tabs.empty()?ports.front().id:tabs.front());
        palette(prefs.value("dark",false));dense=prefs.value("dense",false);collapsed=prefs.value("collapsed",false);
        sideWidth=prefs.value("sidebarWidth",0.f);sendHeight=prefs.value("sendHeight",0.f);ratio=clamp(prefs.value("hexRatio",.65f),.01f,.99f);
        pin(prefs.value("alwaysOnTop",false));
    }catch(const std::exception&){
        readonly=true;tabs.clear();sessions.clear();prefs=J::object();commands=restoreShortcuts(prefs);
        switchTo("LOOP");palette(false);toast("配置读取失败，本次不覆盖原配置",true);
    }
}
void App::persist(){
    saveAt=0;if(readonly)return;
    prefs["tabs"]=tabs;prefs["active"]=active;prefs["shortcuts"]=packList(commands);
    for(auto& [id,s]:sessions)s.persist(prefs["sessions"][id]);
    prefs["dark"]=dark;prefs["dense"]=dense;prefs["collapsed"]=collapsed;prefs["alwaysOnTop"]=pinned;
    prefs["hexRatio"]=ratio;
    if(sideWidth>0)prefs["sidebarWidth"]=sideWidth;else prefs.erase("sidebarWidth");
    if(sendHeight>0)prefs["sendHeight"]=sendHeight;else prefs.erase("sendHeight");
    writeFile(home+L"\\sessions.json",prefs.dump(-1,' ',false,J::error_handler_t::replace));
}
string portLabel(const vector<PortInfo>& ports,const string& id){
    for(auto& p:ports)if(p.id==id){
        if(id=="LOOP")return "虚拟回环";
        for(string chip:{"CH340","CH341","CH343","CH9102","CH910","CP2102","CP210","FT232","FT23","PL2303"})if(p.label.find(chip)!=string::npos)return chip;
        return p.label;
    }
    return "未插入";
}
void App::refresh(bool notify){
    if(testing)ports={{"LOOP","虚拟回环","LOOP"}};
    else ports=SerialTransport::ports();
    if(notify)toast("检测到 "+to_string(ports.size()-1)+" 个串口，另有 LOOP 虚拟回环");
    nextScan=GetTickCount64()+4000;
}
void App::switchTo(const string& id){
    if(!validId(id))return;
    string port=id;
    blur();menu.active=false;modal=Dialog::None;focusGrip=Grip::None;
    if(!sessions.count(port)){
        Tab t;t.init(port,prefs["sessions"][port]);sessions.emplace(port,std::move(t));tabs.push_back(port);
    }
    active=port;revealTab=true;changed();
}
void App::removeTab(const string& id){
    if(tabs.size()<=1||!sessions.count(id))return;
    string port=id;
    io.close(port);io.capture(port,L"");poll(SIZE_MAX);
    sessions.at(port).persist(prefs["sessions"][port]);sessions.erase(port);
    tabs.erase(std::find(tabs.begin(),tabs.end(),port));
    switchTo(port==active?tabs.front():active);
}
void App::page(int n){
    auto& s=tab();auto& saved=prefs["sessions"][active];
    if(s.protocol)s.protocol->dismiss();
    blur();menu.active=false;focusGrip=Grip::None;
    if(n==1&&!s.plot){
        auto p=std::make_unique<Plot>();p->init(saved["plot"]);for(auto& row:s.log)p->push(*row);s.plot=std::move(p);
    }else if(n==2&&!s.protocol){
        auto p=std::make_unique<Protocol>();p->init(saved["protocol"]);for(auto& row:s.log)p->push(*row);s.protocol=std::move(p);
    }
    s.page=n;redraw();
}
string Tab::summary()const{
    return id+"   ·   "+to_string(cfg.baud)+"   ·   "+to_string(cfg.bits)+cfg.parity+(cfg.stop==1?"1":cfg.stop==2?"2":"1.5");
}
static string lower(string v){for(char& c:v)if(c>='A'&&c<='Z')c+=32;return v;}
static void match(Row& r,int dir,const string& search){
    r.match=!dir||dir==(r.tx?2:1);
    if(r.match&&!search.empty()){
        auto q=lower(search);r.match=r.time.find(q)!=string::npos||lower(r.decoded).find(q)!=string::npos;
        if(!r.match){std::erase_if(q,[](unsigned char c){return isspace(c);});r.match=lower(hex(r.bytes,"")).find(q)!=string::npos;}
    }
}
void Tab::filter(){for(auto& r:log)match(*r,dir,query);for(auto& r:held)match(*r,dir,query);scroll=0;}
void Tab::pause(bool on){paused=on;if(on)held=log;else held.clear();}
void Tab::append(SerialEvent& e){
    auto r=std::make_shared<Row>();r->tx=e.tx;r->ms=e.ms;r->bytes=std::move(e.bytes);r->time=stamp(r->ms);
    r->decoded=decodeChunk(r->bytes,decoder,carry[e.tx]);match(*r,dir,query);
    total+=r->bytes.size();(r->tx?tx:rx)+=r->bytes.size();log.push_back(r);
    if(log.size()>20000||total>8388608){
        while(log.size()>19000||total>7969177){
            total-=log.front()->bytes.size();if(!paused&&!follow)scroll=max(0.f,scroll-log.front()->height);log.pop_front();dropped++;
        }
    }
    if(plot)plot->push(*r);
    if(protocol)protocol->push(*r);
}
void Tab::recode(){
    for(auto& a:carry)a.clear();
    for(auto& r:log){r->decoded=decodeChunk(r->bytes,decoder,carry[r->tx]);r->key=-1;}
    filter();
}
void Tab::clear(){
    log.clear();held.clear();paused=false;selected.reset();total=dropped=0;scroll=0;
    for(auto& a:carry)a.clear();if(plot)plot->clear();if(protocol)protocol->clear();
}
void Tab::remember(const Command& d){
    std::erase_if(history,[&](auto& x){return d.same(x);});history.insert(history.begin(),d);
    size_t chars=0;
    for(size_t i=0;i<history.size();i++)if(i>=60||(chars+=history[i].text.size())>300000){history.resize(i);break;}
}
void App::power(){
    auto& s=tab();
    if(s.state=="closed"){
        if(testing&&s.id!="LOOP")throw runtime_error("测试仅允许 LOOP");
        io.open(s.id,s.cfg);s.state="opening";
    }else{
        io.close(s.id);s.state="closed";s.running=false;s.pins={};
    }
    poll();redraw();
}
void App::poll(size_t limit){
    for(auto& e:io.poll(limit)){
        auto it=sessions.find(e.port);if(it==sessions.end())continue;
        auto& s=it->second;
        try{
            if(e.type=="data")s.append(e);
            else if(e.type=="logError"){s.capture=false;toast(s.id+" · "+e.message,true);}
            else if(e.type=="pins")s.pins=e;
            else if(e.type=="state"){
                if(e.state=="waiting"||s.state=="waiting"||(e.state=="closed"&&s.state!="closed"))toast(s.id+" · "+e.message,e.state!="open");
                s.state=e.state;
                if(e.state=="open"){s.started=nowMs();for(auto& a:s.carry)a.clear();}
                else{s.running=false;s.jobType.clear();s.pins={};}
            }else if(e.type=="job"){
                s.job=e;s.running=e.state=="running";
                if(!s.running){s.jobType.clear();if(!e.message.empty())toast(e.port+" · "+e.message,e.state=="error");}
            }else toast(e.port+" · "+e.message,true);
        }catch(const std::exception& ex){toast(ex.what(),true);}
        if(e.port==active||e.type!="data")redraw();
    }
}
void App::setDraft(const Command& d){page(0);tab().draft=d;changed();}
void App::fillBytes(const Bytes& b){
    if(b.size()>43691)throw runtime_error("HEX 超过发送框的 131072 字符上限，请使用文件发送");
    open(Dialog::None);setDraft({hex(b),1});
}
void App::send(const Command& d){
    auto& s=tab();if(!s.canSend())throw runtime_error("请先打开串口或停止当前任务");
    io.send(active,d.pack());s.remember(d);changed();
}
void App::timer(bool start){
    auto& s=tab();
    if(!start){io.cancel(active);return;}
    if(!s.canSend())throw runtime_error("请先打开串口或停止当前任务");
    auto ms=integer(s.period,1);io.sequence(active,{{s.draft.pack(),ms}},0);
    s.job={};s.running=true;s.jobType="timer";s.remember(s.draft);changed();
}
