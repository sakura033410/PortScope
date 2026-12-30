#include "app.hpp"
#include "placement.hpp"

// Used only by the hidden, isolated --self-test window. Drive the same widgets,
// event queue and transport as the installed application, without a second app.
int App::selfTest(){
    if(!testing||home.empty()||!hwnd)return 2;
    vector<string> tests;
    string error;
    auto check=[&](bool ok,const string& name){
        if(!ok)throw runtime_error(name+(noticeError?" : "+notice:""));
        tests.push_back(name);
    };
    auto wait=[&](auto ready,const char* name){
        auto until=GetTickCount64()+6000;
        do{
            poll();
            if(ready())return;
            Sleep(6);
        }while(GetTickCount64()<until);
        throw runtime_error(string("Timeout: ")+name+" : "+notice);
    };
    auto snapshot=[&](const string& name){
        mx=my=-1;notice.clear();noticeUntil=0;noticeError=false;
        render();screenshot(name);
    };
    auto resize=[&](int w,int h){
        RECT window,client;
        GetWindowRect(hwnd,&window);GetClientRect(hwnd,&client);
        SetWindowPos(hwnd,nullptr,0,0,w+window.right-window.left-client.right,h+window.bottom-window.top-client.bottom,
                     SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOMOVE);
        render();
    };
    auto click=[&](float x,float y){
        mx=x;my=y;clicked=true;render();mx=my=-1;
    };
    auto input=[&](const string& id,const string& value){
        focusNext=id;render();
        if(!field||fieldId!=id)throw runtime_error("Edit control unavailable: "+id);
        SetWindowTextW(field,wide(value).c_str());editing=true;render();blur();
    };
    auto dialog=[&](float w,float h){return R{(W-w)/2,(H-h)/2+21,w,h};};
    auto lastFile=[&](const wstring& pattern){
        WIN32_FIND_DATAW info{};
        auto handle=FindFirstFileW((home+L"\\"+pattern).c_str(),&info);
        if(handle==INVALID_HANDLE_VALUE)throw runtime_error("Missing export: "+utf(pattern));
        FindClose(handle);
        return readFile(home+L"\\"+info.cFileName);
    };
    auto persisted=[&]{persist();return J::parse(readFile(home+L"\\sessions.json"));};

    try{
        switchTo("LOOP");
        auto& s=tab();
        check(s.state=="closed"&&s.log.empty()&&!s.canSend(),"Cold start, no automatic writes");
        snapshot("empty");
        resize(900,550);snapshot("compact");
        check(px(W)==900&&px(H)==550&&readArea.w>500&&readArea.h>0&&entry.h>24&&entry.right()<W,"Compact layout");
        resize(1220,832);
        check(px(W)==1220&&px(H)==832,"Normal size restored");
        storeWindow(hwnd,home+L"\\placement-test.json");
        auto placement=J::parse(readFile(home+L"\\placement-test.json"));
        check(placement.at("normal").size()==4&&!placement.at("maximized").get<bool>(),"Window placement saved");
        switchTo("COM999");tab().cfg.baud=9600;switchTo("LOOP");removeTab("COM999");
        check(active=="LOOP"&&s.cfg.baud==115200&&s.log.empty(),"Port settings isolated");
        power();wait([&]{return s.canSend();},"LOOP open");

        // LOOP pairs TX and RX, so it cannot by itself simulate a driver
        // returning one incoming message over several ReadFile completions.
        auto inject=[](Tab& port,int64_t ms,Bytes bytes,bool tx=false){
            SerialEvent e;e.type="data";e.port=port.id;e.ms=ms;e.tx=tx;e.bytes=std::move(bytes);
            port.append(e);
        };
        auto rx=[&](int64_t ms,const string& text){inject(s,ms,Bytes(text.begin(),text.end()));};
        auto base=nowMs()-2000;
        string reply="温度: 23.5 ℃\r\n";
        rx(base,reply.substr(0,2));rx(base+12,reply.substr(2,6));
        rx(base+24,reply.substr(8,reply.size()-9));rx(base+36,"\n");
        check(s.log.size()==1&&s.log.front()->decoded==reply&&s.log.front()->ms==base&&
              s.log.front()->bytes==Bytes(reply.begin(),reply.end())&&s.rx==reply.size(),
              "Four RX fragments, split UTF-8 and CRLF, one display row");
        string more="OK\r\nNEXT\n";
        rx(base+38,more);
        check(s.log.size()==3&&s.log[1]->decoded=="OK\r\n"&&s.log[2]->decoded=="NEXT\n",
              "Two messages in a single RX read stay separate");
        snapshot("rx-joined");
        auto selectGrouping=[&](const string& id){
            click(rxSelector.x+16,rxSelector.y+15);
            if(!menu.active||menu.items.size()!=std::size(rxRules))throw runtime_error("Receive selector");
            if(id=="raw")snapshot("rx-menu");
            for(size_t i=0;i<std::size(rxRules);++i)if(id==rxRules[i].id){
                click(menu.rect.x+20,menu.rect.y+19+30*i);render();
                if(!menu.active&&s.rxMode==int(i))return;
                break;
            }
            throw runtime_error("Selecting receive mode: "+id);
        };
        selectGrouping("raw");
        auto saved=persisted();Tab reloaded;reloaded.init("LOOP",saved.at("sessions").at("LOOP"));
        check(s.log.size()==5&&reloaded.rxMode==s.rxMode,"Original reads available and grouping persisted");
        selectGrouping("auto");
        check(s.log.size()==3&&s.total==s.rx&&s.rx==reply.size()+more.size(),"Regroup without recounting");
        open(Dialog::Logs);logFormat=2;logDir=1;exportLog();
        check(lastFile(L"LOOP-*.bin")==reply+more,"RX binary export preserves original bytes");
        page(2);
        check(s.protocol->frameCount()==5,"Protocol replays original reads, not monitor rows");
        page(0);s.clear();s.rx=0;

        capture();
        auto echo=[&](string text,int form=0,int eol=3,string code="UTF-8",string sum="无"){
            auto n=s.log.size();
            setDraft({std::move(text),form,eol,std::move(code),std::move(sum),""});
            if(!n){
                render();click(entry.right()+50,entry.y+entry.h/2);
            }else send(s.draft);
            wait([&]{return s.log.size()>=n+2;},"LOOP echo");
            if(!s.log[n]->tx||s.log[n+1]->tx||s.log[n]->bytes!=s.log[n+1]->bytes)
                throw runtime_error("Directional byte mismatch");
            return s.log[n+1];
        };
        auto a=echo("串口测试");
        check(a->decoded=="串口测试\r\n"&&a->bytes.size()==14,"UTF-8 + CRLF");
        s.decoder="GBK";s.recode();
        auto gb=echo("编码",0,0,"GBK");
        check(gb->decoded=="编码"&&gb->bytes.size()==4,"GBK RX/TX");
        s.decoder="UTF-8";s.recode();
        auto crc=echo("01 03 00 00 00 02",1,0,"UTF-8","CRC16");
        const string request="01 03 00 00 00 02 C4 0B";
        check(hex(crc->bytes)==request,"HEX + Modbus CRC16");
        render();
        float last=readArea.y-s.scroll;
        for(auto& row:s.log)last+=row->height;
        click(readArea.x+20,last-8);
        check(s.selected==crc,"Select RX row");
        click(readArea.x+255,readArea.bottom()+17);
        check(s.draft.form==1&&s.draft.text==request&&s.draft.check=="无","Reuse exact bytes without double checksum");
        openTool(0);snapshot("bytes");open(Dialog::None);
        s.find=true;input("search","01 03");
        auto matches=[&]{return std::count_if(s.log.begin(),s.log.end(),[](const auto& row){return row->match;});};
        check(matches()==2,"Monitor HEX search");
        s.dir=1;s.filter();check(matches()==1,"RX-only filter");
        s.dir=0;s.query.clear();s.find=false;s.filter();
        s.pause(true);echo("PAUSE");
        check(s.held.size()==6&&s.log.size()==8,"Pause keeps incoming bytes");
        s.pause(false);
        open(Dialog::Logs);logFormat=1;exportLog();
        string csv=lastFile(L"LOOP-*.csv");
        check(csv.starts_with("\xef\xbb\xbf")&&csv.find(request)!=string::npos&&csv.find("PAUSE")!=string::npos,"CSV monitor export");
        s.clear();
        for(int i=0;i<12;++i)echo(to_string(i)+","+to_string(i*2)+","+to_string(100-i));
        page(1);snapshot("wave");
        check(s.plot->channelCount()==3&&s.plot->sampleCount()==12&&!s.plot->csv().empty(),"Three-channel waveform replay and export");

        page(2);render();
        // Resolve the parser dropdown through its actual anchor, not an injected configuration.
        const float left=readArea.x-1,top=readArea.y-89;
        click(left+120,top+26);
        if(!menu.active||menu.items.size()!=4)throw runtime_error("Protocol selector");
        pendingRect=menu.anchor;pendingChoice=2;menu.active=false;render();
        check(s.protocol->settings().at("mode")=="modbus","Protocol mode selector");
        float splitWidth=clamp(measure("RTU 自动 · 主站")+37,90.f,163.f);
        auto before=s.log.size();
        click(left+14+59+133+splitWidth+7+48,top+26);
        input("p.count","2");
        snapshot("query");
        click(left+readArea.w/2+150,H/2+200);
        check(s.page==0&&s.draft.text==request&&s.log.size()==before,"Query builder fills but never auto-sends");
        s.clear();
        echo(request,1,0);
        echo("01 03 04 00 01 01 02",1,0,"UTF-8","CRC16");
        page(2);snapshot("protocol");
        check(s.protocol->frameCount()==4&&s.protocol->csv().find(request)!=string::npos,"Modbus RTU decoding and export");
        page(3);snapshot("tools");
        auto toolBox=dialog(490,374);
        openTool(1);input("tool.checksum","01 03 00 00 00 02");snapshot("checksum");
        click(toolBox.right()-72,toolBox.bottom()-16);
        check(s.page==0&&s.draft.text==request&&s.log.size()==4,"Checksum tool appends low byte first");
        page(3);openTool(2);input("tool.plain","Hi");
        click(toolBox.x+74,toolBox.y+176);
        click(toolBox.right()-68,toolBox.bottom()-15);
        check(s.page==0&&s.draft.text=="48 69"&&s.log.size()==4,"Text conversion tool");

        auto editor=dialog(480,358);
        commandDialog(-1,{});input("cmd-text","EXAMPLE");snapshot("command");
        click(editor.right()-37,editor.bottom()-15);
        check(modal==Dialog::None&&commands.size()==5&&commands.back().text=="EXAMPLE","Add shortcut");
        auto draft=s.draft.text;auto history=s.history.size();
        switchTo("COM998");commandDialog(4,commands.back());input("cmd-name","示例");
        click(editor.right()-37,editor.bottom()-15);
        switchTo("COM999");
        check(tab().cfg.baud==9600&&commands.at(4).name=="示例","Reopened port shares shortcuts but not baud rate");
        key(VK_F5);
        check(tab().draft.text=="EXAMPLE"&&tab().history.empty()&&tab().log.empty(),"Shortcut key fills only current draft");
        switchTo("LOOP");removeTab("COM998");removeTab("COM999");
        check(s.draft.text==draft&&s.history.size()==history,"Draft and history isolated");
        auto state=persisted();
        bool shared=state.at("shortcuts").at(4).at("name")=="示例";
        for(auto& session:state.at("sessions"))shared&=!session.contains("shortcuts");
        check(shared&&state.at("sessions").at("LOOP").at("protocol").at("mode")=="modbus","Shared command list and per-port protocol persisted");
        auto group=dialog(770,484);
        open(Dialog::Multi);snapshot("multi");
        click(group.x+240,group.y+16);click(group.x+130,group.y+16);
        check(commands.size()==10&&commands.at(9).name=="示例","Command JSON round trip");
        for(auto& d:commands)d.gap=5;
        gapFields.clear();input("seq-gap-0","8");
        before=s.log.size();
        click(group.right()-50,group.bottom()-17);
        wait([&]{return !s.running&&s.log.size()>=before+20;},"Sequence");
        check(commands[0].gap==8&&s.log.size()==before+20&&s.job.done==10&&s.job.state=="done","10 commands + 10 replies");
        for(size_t i=0;i<10;++i)if(s.log.at(before+2*i)->bytes!=commands[i].pack())throw runtime_error("Command order");
        commands.resize(4);for(auto& d:commands)d.gap=500;
        auto previous=s.draft;
        input("message",string(131073,'z'));
        check(s.draft.same(previous)&&noticeError,"Oversized paste preserves the last valid draft");
        bool tooLong=false;
        try{fillBytes(Bytes(43692,0xAA));}catch(const runtime_error&){tooLong=true;}
        check(tooLong&&s.draft.same(previous),"Oversized HEX fill rejected before replacing draft");
        input("period","0");
        bool rejected=false;
        try{timer(true);}catch(const runtime_error&){rejected=true;}
        check(rejected&&!s.running,"Reject zero timer interval");
        input("period","80");timer(true);
        wait([&]{return s.job.done>=3&&s.running;},"Timer progress");
        focusNext="period";render();focusNext.clear();
        check(!field&&s.period=="80","Running timer interval locked");
        timer(false);wait([&]{return !s.running;},"Timer cancel");
        before=s.log.size();Sleep(190);poll();
        check(s.log.size()==before&&s.job.state=="cancelled","Timer stops without extra output");

        string binary;
        for(int i=0;i<256;++i)binary+=char(i);
        writeFile(home+L"\\test-input.bin",binary);
        auto file=dialog(455,252);
        auto sendFile=[&](int mode){
            open(Dialog::File);click(file.x+50,file.y+17);s.transfer=mode;
            click(file.right()-50,file.bottom()-16);
            if(modal!=Dialog::None)throw runtime_error("File send unavailable");
        };
        sendFile(2);wait([&]{return s.job.state=="running";},"XMODEM handshake");
        io.cancel("LOOP");wait([&]{return !s.running;},"XMODEM cancel");
        check(s.log.size()==before&&s.job.state=="cancelled","Cancel XMODEM before handshake");
        sendFile(0);wait([&]{return !s.running;},"Raw file send");
        check(s.log.size()==before+2&&s.log.back()->bytes==Bytes(binary.begin(),binary.end()),"File round trip 00–FF");
        capture();
        auto log=lastFile(L"LOOP-*.log");
        check(log.find("\tTX\t010300000002C40B")!=string::npos&&log.find("FAFBFCFDFEFF")!=string::npos,"Continuous logging spans clear and transfer");

        s.clear();string payload;
        for(int i=0;i<36;++i)payload+="0123456789ABCDEF";
        payload+="-END";
        auto row=echo(payload,0,0);
        for(int mode=0;mode<3;++mode){
            s.view=mode;render();
            check(row->height>40&&row->decoded==payload&&row->bytes==Bytes(payload.begin(),payload.end()),"Long row wraps in mode "+to_string(mode));
        }
        auto slide=[&](R r,float dx,float dy){
            mx=r.x+r.w/2;my=r.y+r.h/2;pressed=down=true;render();
            mx+=dx;my+=dy;render();down=false;released=true;render();
            drag=Grip::None;mx=my=-1;render();
        };
        auto reset=[&](R r){
            mx=r.x+r.w/2;my=r.y+r.h/2;dbl=true;render();mx=my=-1;render();
        };
        float start=splitGrip.x;
        slide(splitGrip,-45,0);
        auto adjusted=ratio;
        check(splitGrip.x<start-40&&ratio<.65f,"Drag HEX and text divider");
        float dragged=splitGrip.x;
        key(VK_RIGHT);render();
        check(std::abs(splitGrip.x-dragged-12)<1,"Keyboard divider adjustment");
        key(VK_LEFT);render();adjusted=ratio;
        s.time=false;s.view=1;render();s.view=2;s.time=true;render();
        check(ratio==adjusted,"Divider retained across view changes");
        reset(splitGrip);check(ratio==.65f,"Double-click resets divider");
        s.clear();s.rx=s.tx=0;
        echo("Hello, world!");echo("STATUS: UART=115200, MODE=8N1, RX=READY, TX=READY");
        snapshot("wrap");
        float side=sideGrip.x,height=entry.h;
        slide(sideGrip,60,0);slide(txGrip,0,-84);
        snapshot("layout");
        state=persisted();
        check(std::abs(sideGrip.x-side-60)<1&&std::abs(entry.h-height-84)<1&&
            state.at("sidebarWidth")==sideWidth&&state.at("sendHeight")==sendHeight,"Resize and persist sidebar and sender");
        switchTo("COM999");render();
        check(std::abs(sideGrip.x-side-60)<1&&std::abs(entry.h-height-84)<1,"Shared layout across tabs");
        switchTo("LOOP");removeTab("COM999");render();
        reset(sideGrip);check(!sideWidth&&sendHeight,"Reset sidebar independently");
        reset(txGrip);state=persisted();
        check(!state.contains("sidebarWidth")&&!state.contains("sendHeight"),"Reset sender independently");

        s.clear();s.rx=s.tx=0;
        echo("PING");echo("串口测试");echo("Hello, world!");
        echo("00 01 02 03 FC FD FE FF",1,0);s.selected=echo("AA 55 04 00 54 45 53 54",1,0);
        setDraft(commands.front());snapshot("monitor");
        auto light=c;
        click(W-220,23);click(W-186,23);snapshot("dark");
        check(pinned&&dark&&c.bg!=light.bg&&c.top!=light.top&&c.term!=light.term,"Pin and full dark palette");
        click(W-151,23);snapshot("settings");
        check(modal==Dialog::Settings,"Settings dialog");
        auto settings=dialog(455,190);
        click(settings.x+24,settings.y+66);click(settings.x+24,settings.y+98);
        click(settings.x+64,settings.bottom()-17);
        state=persisted();
        check(modal==Dialog::None&&!dense&&!collapsed&&dark&&pinned&&s.canSend()&&
              state.at("alwaysOnTop")==true&&state.at("dark")==true&&state.at("shortcuts").size()==4,
              "Layout reset preserves connection, theme, pin and shortcuts");
        click(W-220,23);open(Dialog::Settings);click(settings.x+50,settings.y+22);open(Dialog::None);
        state=persisted();
        check(!pinned&&!dark&&c.term==light.term&&state.at("dark")==false&&!state.contains("light"),"Restore light theme and unpin");
        power();wait([&]{return s.state=="closed";},"Close LOOP");
        check(!s.canSend(),"Closed port send interlock");

        // Exercise the saved maximized flag without ever showing or maximizing
        // the test window. Validate the restored normal rectangle in DIPs.
        RECT original{};
        GetWindowRect(hwnd,&original);
        auto path=home+L"\\restore-test.json";
        placement["normal"]={0,0,900,550};placement["maximized"]=true;
        writeFile(path,placement.dump());
        bool maximize=restoreWindow(hwnd,path);
        storeWindow(hwnd,path);
        SetWindowPos(hwnd,nullptr,original.left,original.top,original.right-original.left,original.bottom-original.top,
                     SWP_NOACTIVATE|SWP_NOZORDER);
        auto restored=J::parse(readFile(path));
        check(maximize&&!restored.at("maximized").get<bool>()&&restored.at("normal")==placement.at("normal"),
              "Window normal rectangle and maximized restore flag");
    }catch(const std::exception& e){error=e.what();}
    if(!error.empty())io.close("LOOP");
    J result={{"ok",error.empty()},{"tests",tests}};
    if(!error.empty())result["error"]=error;
    writeFile(home+L"\\result.json",result.dump(2,' ',false,J::error_handler_t::replace));
    return error.empty()?0:1;
}
