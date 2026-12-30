#include "app.hpp"
#include "tools.hpp"

static const vector<string> toolNames={"字节查看器","校验计算器","文本与 HEX 转换","指令管理","日志管理","显示设置"};
static string csvValue(string raw){
    auto i=raw.find_first_not_of(" \t\r\n");
    if(i!=string::npos&&string("=+@-").find(raw[i])!=string::npos)raw.insert(0,"'");
    string out="\"";for(char ch:raw){if(ch=='"')out+='"';out+=ch;}return out+"\"";
}
void App::exportLog(){
    auto& s=tab();string content;int n=0;
    if(logFormat==1)content="时间,方向,长度,HEX,文本\r\n";
    if(logFormat==2){
        for(auto& b:s.blocks){
            if(logDir&&logDir!=(b.tx?2:1))continue;
            content.append((const char*)b.bytes.data(),b.bytes.size());++n;
        }
    }else for(auto& p:s.log){
        if(logDir&&logDir!=(p->tx?2:1))continue;
        ++n;
        string plain;
        for(char ch:p->decoded){
            if(ch=='\n')plain+="\\n";else if(ch=='\r')plain+="\\r";else plain+=ch;
        }
        string row[]={stamp(p->ms,1),p->tx?"TX":"RX",to_string(p->bytes.size()),hex(p->bytes),std::move(plain)};
        for(int i=0;i<5;i++){
            if(i)content+=logFormat?',':'\t';
            content+=logFormat?csvValue(row[i]):row[i];
        }
        content+="\r\n";
    }
    if(!n)throw runtime_error("没有符合条件的记录");
    if(save(s.id+"-"+stamp(nowMs(),2)+vector<string>{".txt",".csv",".bin"}[logFormat],content)){
        open(Dialog::None);toast("已导出 "+(logFormat==2?to_string(content.size())+" 字节":to_string(n)+" 条记录"));
    }
}
void App::capture(){
    auto& s=tab();
    if(s.capture){io.capture(s.id,L"");s.capture=false;toast("已停止记录");}
    else{
        auto path=pick(s.id+"-"+stamp(nowMs(),2)+".log",true);if(path.empty())return;
        io.capture(s.id,path);s.capture=true;
        toast("连续记录已启动");
    }
    open(Dialog::None);
}
void App::open(Dialog d){
    blur();menu.active=false;focusNext.clear();modal=d;dialogScroll=0;focusGrip=drag=Grip::None;
    if(d==Dialog::Multi)gapFields.clear();
    if(d==Dialog::Logs)logFormat=logDir=0;
    redraw();
}
void App::openTool(int id){
    if(id>=3){open(id==3?Dialog::Multi:id==4?Dialog::Logs:Dialog::Settings);return;}
    auto& s=tab();toolId=id;
    if(!tools)tools=std::make_shared<Tools>();
    tools->init(id,s.selected?s.selected->bytes:Bytes{},s.decoder);
    open(Dialog::Tool);
}
void App::drawTools(R r){
    static const string icons[]={"binary","calculator","arrow-left-right","list-ordered","file-down","settings"};
    static const string notes[]={"偏移、大小端、整数和浮点数","SUM8、XOR、LRC、CRC16/Modbus","UTF-8、ASCII、GBK、UTF-16LE","编辑、排序、导入与导出指令组","导出缓存或开启连续记录","主题、行距与侧栏"};
    fill(r,c.low,10);
    text({r.x+20,r.y+17,190,25},"常用工具",c.text,15,true);
    int cols=r.w>=740?3:2;float w=(r.w-40-12*(cols-1))/cols;
    float h=min(96.f,(r.h-74-12*(6/cols-1))/(6/cols));
    for(int i=0;i<6;i++){
        R a{r.x+20+i%cols*(w+12),r.y+54+i/cols*(h+12),w,h};
        fill(a,over(a)?c.selected:c.bg,10);stroke(a,c.edge,10);
        icon({a.x+15,a.y,30,h},icons[i],c.action,24);
        text({a.x+55,a.y+h/2-23,w-63,22},toolNames[i],c.text,14,true);
        text({a.x+55,a.y+h/2+2,w-63,21},notes[i],c.sub,12);
        if(hot(a,true,notes[i]))openTool(i);
    }
}
void App::drawSettings(R r){
    float x=r.x,y=r.y,w=r.w;
    fill({x,y,w,44},c.low,9);stroke({x,y,w,44},c.edge,9);
    for(int i=0;i<2;i++){
        R b{x+4+i*(w-8)/2,y+4,(w-8)/2,36};
        bool sel=dark==bool(i);auto col=sel?c.action:c.sub;
        if(sel||over(b))fill(b,sel?c.bg:c.soft,7);
        icon({b.x+b.w/2-27,b.y,17,b.h},i?"moon":"sun",col);
        text({b.x+b.w/2-4,b.y,35,b.h},i?"深色":"浅色",col,13,sel);
        if(hot(b)){palette(i);changed();}
    }
    if(check({x,y+55,150,23},"紧凑行距",dense))changed();
    if(check({x,y+86,170,23},"收起串口配置栏",collapsed))changed();
    text({x,y+118,w-84,22},"PortScope 2.0.1   ·   Windows x64",c.mute,12);
    if(button({r.right()-82,y+115,82,28},"开源许可",2))open(Dialog::Licenses);
    if(button({x,r.bottom()-35,129,35},"恢复默认布局",0,true,"还原窗口大小和位置、侧栏、发送区、列宽与行距"))restoreLayout();
    icon({x+6,r.bottom()-35,17,35},"rotate-ccw",c.sub,14);
    if(button({r.right()-66,r.bottom()-35,66,35},"完成",1))open(Dialog::None);
}
void App::drawDialog(){
    if(modal==Dialog::None)return;
    float w=455,h=200;
    auto& s=tab();
    string title;
    switch(modal){
        case Dialog::Ports:title="选择端口";h=min(365.f,68+ports.size()*46.f);break;
        case Dialog::Edit:title=editIndex<0?"新增快捷指令":"编辑快捷指令";w=480;h=358;break;
        case Dialog::Multi:title="多条发送 · "+active;w=770;h=min(484.f,H-124);break;
        case Dialog::Settings:title="显示设置";h=190;break;
        case Dialog::Tool:title=toolNames[toolId];w=490;h=374;break;
        case Dialog::History:title="发送历史 · "+active;w=600;h=min(414.f,H-135);break;
        case Dialog::Logs:title="保存日志 · "+active;h=315;break;
        case Dialog::File:title="文件发送 · "+active;h=252;break;
        case Dialog::Clear:title="清空收发记录？";h=104;break;
        case Dialog::Close:title="关闭 "+closingId+" 标签？";h=104;break;
        case Dialog::Baud:title="自定义波特率";h=110;break;
        case Dialog::Licenses:title="开源许可";h=min(500.f,H-118);w=685;break;
        default:return;
    }
    fill({0,0,W,H},0x0c142b,0,.34f);
    R outer{(W-w-42)/2,(H-h-84)/2,w+42,h+84};
    fill({outer.x+1,outer.y+5,outer.w,outer.h},0x0c1530,15,.15f);
    fill(outer,c.bg,15);stroke(outer,c.edge,15);
    R r{outer.x+21,outer.y+63,w,h};float x=r.x,y=r.y;
    text({x,outer.y+16,w-40,30},title,c.text,15,true);
    if(tool({r.right()-26,outer.y+15,28,28},"x","关闭")||esc||(clicked&&!over(outer))){
        clicked=false;open(modal==Dialog::Edit&&returnMulti?Dialog::Multi:Dialog::None);return;
    }
    auto cancel=[&]{return button({r.right()-185,r.bottom()-35,74,35},"取消",2);};
    auto ok=[&](string name,bool enabled=true){return button({r.right()-100,r.bottom()-35,100,35},name,1,enabled);};
    switch(modal){
    case Dialog::Settings:drawSettings(r);break;
    case Dialog::Edit:drawCommandEditor(r);break;
    case Dialog::Multi:drawCommands(r);break;
    case Dialog::Tool:if(tools&&tools->draw(*this,r))open(Dialog::None);break;
    case Dialog::Ports:
    case Dialog::History:{
        bool history=modal==Dialog::History;
        R list{x,y,w,h-47};int n=int(history?s.history.size():ports.size());
        scrollBar(list,dialogScroll,n*46.f,Grip::DialogScroll);
        clip(list);
        if(!n)text(list,"暂无历史记录",c.mute,13,false,1);
        for(int i=int(dialogScroll/46);i<n&&y+i*46<list.bottom()+dialogScroll;i++){
            R b{x,y+i*46-dialogScroll,w-10,40};fill(b,over(b)?c.low:c.bg,7);stroke(b,c.edge,7);
            string a,b1,d;
            if(history){
                auto& cmd=s.history[i];a=cmd.form?"HEX":cmd.code;b1=cmd.text;d=eols[cmd.eol]+" · "+cmd.check;
            }else{auto& p=ports[i];a=p.id;b1=p.label;d=sessions.count(p.id)?"切换":"新标签";}
            text({x+10,b.y,80,b.h},a,c.text,13,true);
            text({x+93,b.y,w-240,b.h},b1,c.sub,13,false,0,history);
            text({r.right()-145,b.y,123,b.h},d,c.mute,12,false,2);
            if(over(list)&&hot(b,true,b1.substr(0,140))){
                if(history){setDraft(s.history[i]);open(Dialog::None);}else switchTo(ports[i].id);
                break;
            }
        }
        unclip();
        text({x,r.bottom()-34,w-105,34},history?"选择后只填入，不直接发送。":"LOOP 在本机回送发出的字节，无需连接硬件。",c.mute,12);
        if(history&&button({r.right()-100,r.bottom()-34,100,34},"清空历史",2)){s.history.clear();changed();open(Dialog::None);}
        break;
    }
    case Dialog::Clear:case Dialog::Close:{
        bool clear=modal==Dialog::Clear;
        block({x,y,w,52},clear?"仅清空 "+active+" 缓存、波形和解析记录，已保存的文件不受影响。":"将停止此端口的通信，并清除尚未导出的收发记录。",c.sub);
        if(cancel())open(Dialog::None);
        else if(ok(clear?"清空":"关闭标签")){if(clear)s.clear();else removeTab(closingId);open(Dialog::None);}
        break;
    }
    case Dialog::Baud:
        edit({x,y,w,36},"baud",number,"1 至 100000000");
        if(cancel())open(Dialog::None);
        else if(ok("确定")){s.cfg.baud=integer(number,1,100000000);changed();open(Dialog::None);}
        break;
    case Dialog::File:{
        if(button({x,y,100,34},"选择文件…")){
            auto p=pick("test-input.bin",false);if(!p.empty())s.path=p;
        }
        WIN32_FILE_ATTRIBUTE_DATA data{};
        bool available=!s.path.empty()&&GetFileAttributesExW(s.path.c_str(),GetFileExInfoStandard,&data);
        uint64_t n=uint64_t(data.nFileSizeHigh)<<32|data.nFileSizeLow;
        text({x+112,y,w-112,34},available?utf(s.path.substr(s.path.find_last_of(L"\\/")+1))+" · "+to_string(n)+" B":"尚未选择文件",c.sub);
        text({x,y+49,95,34},"发送方式",c.sub);
        combo({x+100,y+49,w-100,34},{"原始字节","按行发送","XMODEM"},s.transfer);
        if(s.transfer==1){
            text({x,y+95,95,34},"行间隔 (ms)",c.sub);edit({x+100,y+95,110,34},"lineGap",s.lineGap);
        }
        block({x,y+142,w,55},vector<string>{"按文件原始字节发送，不追加行尾或校验。","遇到 LF 后等待指定间隔，保留文件原始行尾。","等待接收方先发 C 或 NAK；128 字节块，支持 CRC 和校验和。LOOP 不提供 XMODEM 接收端。"}[s.transfer],c.mute,12);
        if(!s.canSend())text({x,r.bottom()-35,300,35},"请先打开串口或停止当前任务",c.mute,12);
        if(ok("开始发送",available&&n&&s.canSend())){
            io.send_file(active,s.path,vector<string>{"raw","lines","xmodem"}[s.transfer],s.transfer==1?integer(s.lineGap):0);
            s.job={};s.jobType="file";s.running=true;open(Dialog::None);
        }
        break;
    }
    case Dialog::Logs:{
        text({x,y,w,22},"当前缓存  "+to_string(s.log.size())+" 行 · "+to_string(s.total)+" B",c.text,13,true);
        block({x,y+31,w,46},"TXT、CSV 按监视区分行，BIN 导出原始字节。导出不受搜索和暂停影响。"+string(s.dropped?"早期数据已移出缓存。":"缓存上限为 20,000 块或 8 MiB。"),c.mute,12);
        text({x,y+79,89,35},"格式",c.sub);
        combo({x+96,y+79,w-96,35},{"TXT · 时间和方向、HEX、文本","CSV · 可用表格软件打开","BIN · 原始字节流"},logFormat);
        text({x,y+125,89,35},"方向",c.sub);
        combo({x+96,y+125,w-96,35},{"全部","仅接收 RX","仅发送 TX"},logDir);
        if(button({x,y+174,w,35},"导出缓存",1))exportLog();
        line(x,y+227,x+w,y+227,c.edge);
        block({x,y+238,w,38},"连续记录按时间、方向、原始 HEX 写入文件，不受缓存上限影响。",c.mute,12);
        if(button({x,r.bottom()-35,w,35},s.capture?"停止连续记录":"开始连续记录…"))capture();
        break;
    }
    case Dialog::Licenses:{
        static string license=[]{
            string all;
            for(int id:{201,202}){
                auto res=FindResourceW(nullptr,MAKEINTRESOURCE(id),RT_RCDATA);
                if(res)all+=string((char*)LockResource(LoadResource(nullptr,res)),SizeofResource(nullptr,res))+"\n\n";
            }return all;
        }();
        wstring wtxt=wide(license);IDWriteTextLayout* layout=nullptr;
        if(SUCCEEDED(writer->CreateTextLayout(wtxt.data(),wtxt.size(),fmt(12,false,false,true),w-15,20000,&layout))){
            DWRITE_TEXT_METRICS m{};layout->GetMetrics(&m);scrollBar(r,dialogScroll,m.height+10,Grip::DialogScroll);
            clip(r);brush->SetColor(D2D1::ColorF(c.sub));rt->DrawTextLayout({x,y-dialogScroll},layout,brush);unclip();layout->Release();
        }
        break;
    }
    default:break;
    }
}
