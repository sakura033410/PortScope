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
    for(size_t i=0;i<std::size(rxRules);++i)
        if(j.contains("rxGrouping")&&j.at("rxGrouping")==rxRules[i].id)rxMode=int(i);
    period=to_string(j.value("every",1000));
    if(j.contains("draft")&&j.at("draft").is_object())draft=Command::from(j.at("draft"));
    if(j.contains("history"))history=list(j.at("history"));
}
void Tab::persist(J& j){
    if(!j.is_object())j=J::object();
    j["config"].update({{"baud",cfg.baud},{"bits",cfg.bits},{"stop",cfg.stop},{"parity",cfg.parity},{"flow",cfg.flow},{"dtr",cfg.dtr},{"rts",cfg.rts},{"auto",cfg.reconnect}});
    j["mode"]=view;j["time"]=time;j["follow"]=follow;j["decode"]=decoder;
    j["rxGrouping"]=rxRules[rxMode].id;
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
        auto p=std::make_unique<Plot>();p->init(saved["plot"]);for(auto& block:s.blocks)p->push(block);s.plot=std::move(p);
    }else if(n==2&&!s.protocol){
        auto p=std::make_unique<Protocol>();p->init(saved["protocol"]);for(auto& block:s.blocks)p->push(block);s.protocol=std::move(p);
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
void Tab::restoreSelection(){
    if(!selected||paused)return;
    auto at=selected->offset;
    selected.reset();
    for(auto& row:log)if(row->offset<=at&&at-row->offset<row->bytes.size()){selected=row;break;}
}
void Tab::pause(bool on){
    paused=on;
    if(on)held=log;
    else{held.clear();restoreSelection();}
}
void Tab::append(SerialEvent& e){
    if(e.bytes.empty())return;
    blocks.push_back({{e.ms,e.tx,std::move(e.bytes)},std::exchange(streamStart,false)});
    const auto& b=blocks.back();
    (b.tx?tx:rx)+=b.bytes.size();
    display(b,blocks.size()>1?&blocks[blocks.size()-2]:nullptr,baseOffset+total);
    total+=b.bytes.size();
    if(blocks.size()>20000||total>8388608){
        // Bound the original reads independently of the display rule. Only
        // eviction, never a change of grouping, may discard captured bytes.
        while(blocks.size()>1&&(blocks.size()>19000||total>7969177)){
            total-=blocks.front().bytes.size();baseOffset+=blocks.front().bytes.size();
            blocks.pop_front();++dropped;
        }
        while(!log.empty()&&log.front()->offset<baseOffset){
            auto& first=log.front();
            auto cut=baseOffset-first->offset;
            if(cut<first->bytes.size()){
                if(paused)first=std::make_shared<Row>(*first);
                first->bytes.erase(first->bytes.begin(),first->bytes.begin()+cut);
                first->offset=baseOffset;first->ms=blocks.front().ms;first->time=stamp(first->ms);
                Bytes pending;
                first->decoded=decodeChunk(first->bytes,decoder,pending);
                first->key=-1;match(*first,dir,query);
                break;
            }
            if(!paused&&!follow&&first->match)scroll=max(0.f,scroll-first->height);
            log.pop_front();
        }
    }
    if(plot)plot->push(b);
    if(protocol)protocol->push(b);
}
// Treat control bytes and malformed text as binary. A partial character at
// the end of a read is not an error: inspect it with a copy of the decoder.
static bool looksBinary(const Bytes& data,const string& code,Bytes pending){
    if(code=="ASCII"&&std::any_of(data.begin(),data.end(),[](uint8_t b){return b>=128;}))return true;
    auto text=decodeChunk(data,code,pending);
    if(text.find("\xef\xbf\xbd")!=string::npos)return true;
    for(unsigned char ch:text)if((ch<32&&ch!='\r'&&ch!='\n'&&ch!='\t')||ch==127)return true;
    return false;
}
void Tab::display(const ReadBlock& b,const ReadBlock* previous,uint64_t offset){
    const auto& rule=rxRules[rxMode];
    if(b.streamStart)for(auto& c:carry)c.clear();
    // Compare adjacent arrivals, not the timestamp of the first fragment or
    // the UI timer. An intervening TX must remain in its original position.
    bool join=!b.streamStart&&!b.tx&&previous&&!previous->tx&&rule.kind!=Split::Raw;
    if(join&&rule.gapMs){
        auto gap=b.ms-previous->ms;
        join=gap>=0&&gap<rule.gapMs;
    }
    bool binary=!b.tx&&rule.kind==Split::Auto&&
                ((join&&log.back()->binary)||looksBinary(b.bytes,decoder,carry[0]));
    bool lineMode=!b.tx&&(rule.kind==Split::Lines||(rule.kind==Split::Auto&&!binary));
    int last=join&&!log.back()->decoded.empty()?log.back()->decoded.back():-1;
    if(binary&&join&&!log.back()->binary&&(last=='\n'||last=='\r'))join=false;
    auto writableTail=[&]{
        if(paused&&!held.empty()&&held.back()==log.back())log.back()=std::make_shared<Row>(*log.back());
    };
    // After CR, a trailing 0A may start LF (0A 00) or another character
    // such as 上 (0A 4E). Reconsider that byte once its high byte arrives.
    Bytes aligned;
    if(lineMode&&join&&decoder=="UTF-16LE"&&last=='\r'&&carry[0].size()==1){
        writableTail();
        auto& r=*log.back();
        aligned.swap(carry[0]);aligned.insert(aligned.end(),b.bytes.begin(),b.bytes.end());
        r.bytes.pop_back();--offset;r.key=-1;match(r,dir,query);
    }
    const auto& bytes=aligned.empty()?b.bytes:aligned;

    // Show incomplete data immediately. Later reads extend only the live
    // tail, never a frozen snapshot, and never change its first timestamp.
    size_t begin=0;
    auto emit=[&](size_t end){
        if(end==begin)return;
        Bytes part(bytes.begin()+begin,bytes.begin()+end);
        if(!join||log.back()->bytes.size()+part.size()>32768){
            auto r=std::make_shared<Row>();
            r->ms=begin==0&&!aligned.empty()?previous->ms:b.ms;
            r->tx=b.tx;r->time=stamp(r->ms);r->offset=offset+begin;
            log.push_back(std::move(r));
            if(log.size()>20000){
                if(!paused&&!follow&&log.front()->match)scroll=max(0.f,scroll-log.front()->height);
                log.pop_front();
            }
        }else writableTail();
        auto& r=*log.back();
        r.binary=binary;r.key=-1;
        r.decoded+=decodeChunk(part,decoder,carry[b.tx]);
        if(r.bytes.empty())r.bytes=std::move(part);
        else r.bytes.insert(r.bytes.end(),part.begin(),part.end());
        match(r,dir,query);
        begin=end;
    };
    if(lineMode){
        // Split *before* the next unit so CR LF is one terminator even if
        // the driver separates CR from LF or splits a UTF-16LE code unit.
        size_t step=decoder=="UTF-16LE"?2:1,i=0;
        if(step==2&&carry[0].size()%2){
            last=bytes[0]?-1:carry[0].back();
            i=1;
        }
        for(;i<bytes.size();i+=step){
            int ch=step==2&&i+1<bytes.size()&&bytes[i+1]?-1:bytes[i];
            if(last=='\n'||(last=='\r'&&ch!='\n')){
                emit(i);join=false;
            }
            last=ch;
        }
    }
    emit(bytes.size());
}
void Tab::recode(){
    for(auto& a:carry)a.clear();
    log.clear();scroll=0;
    uint64_t offset=baseOffset;
    const ReadBlock* previous=nullptr;
    for(const auto& b:blocks){
        display(b,previous,offset);previous=&b;offset+=b.bytes.size();
    }
    restoreSelection();
}
void Tab::clear(){
    blocks.clear();baseOffset=0;streamStart=true;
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
                s.state=e.state;s.streamStart=true;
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
