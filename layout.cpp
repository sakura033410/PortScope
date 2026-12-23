#include "app.hpp"
#include "placement.hpp"

void App::pin(bool state){
    if(!testing&&!SetWindowPos(hwnd,state?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER))
        throw runtime_error("无法切换置顶状态");
    pinned=state;changed();
}
void App::restoreLayout(){
    if(!testing)resetWindow(hwnd);
    sideWidth=sendHeight=sideScroll=0;ratio=.65f;collapsed=dense=false;revealTab=true;
    open(Dialog::None);changed();toast("已恢复默认布局");
}
bool App::grip(R r,Grip kind,float& value,float current,float low,float high,float def,bool vertical,float unit){
    if(high<low)return false;
    bool hover=over(r);
    if(hover||drag==kind){
        cursor=vertical?IDC_SIZENS:IDC_SIZEWE;
        tooltip("拖动调整，双击恢复默认");
    }
    if(hover&&dbl){value=def;focusGrip=drag=Grip::None;changed();}
    else if(hover&&pressed&&drag==Grip::None){focusGrip=drag=kind;dragBase=current;dragX=mx;dragY=my;}
    if(focusGrip==kind&&nudge){
        value=clamp(current+(vertical?-nudge:nudge)/unit,low,high);
        changed();
    }
    if(drag==kind&&(down||released)){
        float dist=vertical?dragY-my:mx-dragX;
        if(dist){value=clamp(dragBase+dist/unit,low,high);changed();}
    }
    return hover||drag==kind||focusGrip==kind;
}
void App::scrollBar(R r,float& pos,float extent,Grip kind,bool wheelEnabled){
    float range=max(0.f,extent-r.h);
    if(!range){pos=0;return;}
    if(wheelEnabled&&wheel&&over(r)){pos-=wheel*65;wheel=0;redraw();}
    pos=clamp(pos,0.f,range);
    float size=max(20.f,r.h*r.h/extent),travel=r.h-size;
    R track{r.right()-9,r.y,9,r.h};
    if(over(track)&&pressed&&travel>0){
        float t=my-r.y-pos*travel/range;
        if(t<0||t>size)pos=clamp((my-r.y-size/2)*range/travel,0.f,range);
        drag=kind;dragBase=pos;dragY=my;
    }
    if(drag==kind&&travel>0)pos=clamp(dragBase+(my-dragY)*range/travel,0.f,range);
    fill({r.right()-7,r.y+pos*travel/range,5,size},over(track)||drag==kind?c.mute:dark?0x42516a:0xc5d0e1,3);
}
void App::drawBody(){
    const float gutter=W<=1020?7:10,barH=H<=740?41:47,statusH=H<=740?30:W>=1140?35:33;
    const float maxSide=min(.45f*W,W-3*gutter-632);
    float sw=clamp(sideWidth?sideWidth:(W<=950?196.f:clamp(.211f*W,208.f,260.f)),196.f,maxSide);
    float bh=H-barH-statusH-2;
    R left{gutter+1,barH+1,sw,bh};
    sideGrip={left.right(),left.y,gutter,bh};
    if(!collapsed){
        fill(left,c.bg,13);stroke(left,c.edge,13);
        bool hover=grip(sideGrip,Grip::Side,sideWidth,sw,196,maxSide,0,false);
        fill({left.right()+gutter/2-1.5f,left.y+bh/2-17,3,34},hover?c.action:dark?0x455873:0xb9c5d9,1.5f);
        float oldX=mx;
        if(my<left.y||my>=left.bottom())mx=-10000;
        sidebar(left);
        mx=oldX;
    }
    float x=collapsed?gutter+1:sideGrip.right();
    R r{x,left.y,W-gutter-1-x,bh};
    fill(r,c.bg,13);stroke(r,c.edge,13);
    mainPanel(r);
    bar();bottom();stroke({0,0,W,H},c.edge,IsZoomed(hwnd)?0:14);
}
void App::bar(){
    const float h=H<=740?41:47,y=(h-28)/2,x0=W<=950?13:19;
    brand={6,0,145,h};
    fill({x0,y,28,28},0x3d61e9,8);
    auto arrow=[&](float x,float sy,int k){
        circle(x,sy,1.9f,0xffffff);line(x,sy,x+16*k,sy,0xffffff,2);
        line(x+16*k,sy,x+13*k,sy-3*k,0xffffff,2);
    };
    arrow(x0+6,y+9,1);arrow(x0+22,y+19,-1);
    text({x0+37,0,120,h},"PortScope",c.text,17.5,true);
    float end=W-234;
    if(tool({end,(h-29)/2,29,29},"pin",pinned?"取消置顶":"窗口置顶",true,pinned))pin(!pinned);
    if(tool({end+34,(h-29)/2,29,29},dark?"sun":"moon",dark?"切换至浅色主题":"切换至深色主题")){palette(!dark);changed();}
    if(tool({end+68,(h-29)/2,29,29},"settings","显示设置"))open(Dialog::Settings);
    line(W-125,15,W-125,h-14,c.edge);
    if(tool({W-121,1,40,h-2},"minus","最小化"))PostMessage(hwnd,WM_SYSCOMMAND,SC_MINIMIZE,0);
    bool maxed=IsZoomed(hwnd);
    if(tool({W-81,1,40,h-2},maxed?"copy":"square",maxed?"还原":"最大化",true,false,14))
        PostMessage(hwnd,WM_SYSCOMMAND,maxed?SC_RESTORE:SC_MAXIMIZE,0);
    R quit{W-41,1,40,h-2};
    if(over(quit))fill(quit,0xd13d48);
    icon(quit,"x",over(quit)?0xffffff:c.sub,15);
    if(hot(quit,true,"退出"))PostMessage(hwnd,WM_CLOSE,0,0);
    float start=collapsed?min(.21f*W+18,278.f):sideGrip.right(),limit=end-61,span=limit-start;
    vector<float> widths;float full=0;
    for(auto& id:tabs){
        auto& s=sessions.at(id);
        float w=60+measure(id,13,true)+min(137.f,measure(s.running?"发送中":portLabel(ports,id),12))+(tabs.size()>1?21:0);
        if(revealTab&&active==id){if(full<tabsOffset)tabsOffset=full;if(full+w>tabsOffset+span)tabsOffset=full+w-span;}
        widths.push_back(w);full+=w+4;
    }
    revealTab=false;
    R strip{start,0,span,h};
    if(over(strip)&&wheel)tabsOffset-=wheel*85;
    tabsOffset=clamp(tabsOffset,0.f,max(0.f,full-span));
    float x=start-tabsOffset;
    string select,remove;
    clip(strip);
    for(size_t i=0;i<tabs.size();i++){
        auto& id=tabs[i];auto& s=sessions.at(id);float w=widths[i];bool chosen=active==id;
        R b{x,(h-37)/2,w,37},close{b.right()-28,b.y+5,24,26};
        if(chosen){fill(b,c.bg,10);stroke(b,c.edge,10);}else if(over(b))fill(b,c.soft,9);
        circle(x+16,h/2,3.8f,s.state=="open"?0x16bf87:s.state=="waiting"?0xe99533:c.mute);
        float tw=measure(id,13,true)+7;
        text({x+26,0,tw,h},id,c.text,13,true);
        text({x+28+tw,0,w-39-tw-(tabs.size()>1?21:0),h},s.running?"发送中":portLabel(ports,id),c.mute,12);
        if(tabs.size()>1){
            if(over(strip)&&over(close))fill(close,c.soft,5);
            icon(close,"x",c.mute,13);
            if(over(strip)&&hot(close,true,"关闭标签"))remove=id;
        }
        if(over(strip)&&hot(b,true,id+" · "+portLabel(ports,id)))select=id;
        x+=w+4;
    }
    unclip();
    if(!select.empty())switchTo(select);
    if(!remove.empty()){
        auto& s=sessions.at(remove);
        if(s.state=="closed"&&s.log.empty()&&!s.capture)removeTab(remove);
        else{closingId=remove;open(Dialog::Close);}
    }
    float plus=min(limit,x)+5;
    if(tool({plus,(h-30)/2,30,30},"plus","添加串口")){refresh();open(Dialog::Ports);}
    caption={plus+31,0,end-plus-32,h};
}
void App::bottom(){
    auto& s=tab();float h=H<=740?30:W>=1140?35:33,y=H-h;
    float x=18;
    for(int tx=0;tx<2;tx++){
        text({x,y,22,h},tx?"TX":"RX",tx?c.action:c.green,12.5,true,0,true);
        string n=to_string(tx?s.tx:s.rx)+" B";float w=measure(n,12.5,false,true)+4;
        text({x+24,y,w,h},n,c.sub,12.5,false,0,true);x+=w+40;
    }
    if(tool({x,y+2,28,h-4},"rotate-ccw","计数清零",true,false,14)){s.rx=s.tx=0;redraw();}
    x+=45;line(x,y+9,x,H-9,c.edge);
    text({x+17,y,W-x-397,h},s.summary(),c.sub,12.5,false,0,true);
    bool vals[]={s.cfg.dtr,s.cfg.rts,s.pins.cts,s.pins.dsr,s.pins.dcd,s.pins.ri};
    const char* names[]={"DTR","RTS","CTS","DSR","DCD","RI"};
    for(int i=0;i<6;i++){
        x=W-354+i*58;circle(x,y+h/2,3,s.state=="open"&&vals[i]?0x16bf87:c.mute);
        text({x+9,y,40,h},names[i],c.mute,12);
    }
}
void App::sidebar(R box){
    bool compact=H<=740,small=box.w<220,large=W>=1140;
    float pad=small?13:large?21:17,head=compact?39:46,hh=compact?29:large?34:32;
    float step=hh+(compact?29:38),cmdHeight=compact?30:large?40:36;
    float gap=compact?8:13;
    float divider=head+4*step+(compact?98:128);
    scrollBar(box,sideScroll,divider+head+commands.size()*cmdHeight+16,Grip::SidebarScroll);
    R panel{box.x+1,box.y+1,box.w-2,box.h-2};
    clip(panel);
    float x=panel.x+pad,y=panel.y-sideScroll,w=panel.w-2*pad;
    auto& s=tab();auto& f=s.cfg;
    bool locked=s.state!="closed";
    auto title=[&](string pic,string title){
        icon({x,y,17,head},pic,c.action,17);text({x+24,y,70,head},title,c.text,15,true);
    };
    title("cable","串口配置");
    if(tool({x+w-27,y+(head-28)/2,28,28},"refresh-cw","刷新串口"))refresh(true);
    y+=head;
    auto field=[&](float xx,float width,string title,const vector<string>& values,int& choice,bool enabled){
        text({xx,y,width,19},title,c.sub,13);
        return combo({xx,y+(compact?21.f:24.f),width,hh},values,choice,enabled);
    };
    vector<string> ids,labels;for(auto& p:ports){ids.push_back(p.id);labels.push_back(p.id+" · "+portLabel(ports,p.id));}
    if(std::find(ids.begin(),ids.end(),s.id)==ids.end()){ids.push_back(s.id);labels.push_back(s.id+" · 未插入");}
    int i=indexOf(ids,s.id);
    if(field(x,w,"端口",labels,i,true))switchTo(ids[i]);
    y+=step;
    vector<string> bauds={"1200","2400","4800","9600","19200","38400","57600","115200","230400","460800","921600"};
    if(std::find(bauds.begin(),bauds.end(),to_string(f.baud))==bauds.end())bauds.push_back(to_string(f.baud));
    i=indexOf(bauds,to_string(f.baud));bauds.push_back("自定义…");
    if(field(x,w,"波特率",bauds,i,!locked)){
        if(i==int(bauds.size()-1)){number=to_string(f.baud);open(Dialog::Baud);focusNext="baud";}
        else{f.baud=std::stoi(bauds[i]);changed();}
    }
    y+=step;
    float half=(w-9)/2;
    i=clamp(f.bits-5,0,3);
    if(field(x,half,"数据位",{"5","6","7","8"},i,!locked)){f.bits=i+5;changed();}
    i=f.stop==1?0:f.stop==2?2:1;
    if(field(x+half+9,half,"停止位",{"1","1.5","2"},i,!locked)){f.stop=1+i*.5;changed();}
    y+=step;
    string parities="NOEMS";i=max(0,int(parities.find(f.parity)));
    if(field(x,half,"校验位",{"无","奇校验","偶校验","标记","空格"},i,!locked)){f.parity=parities.substr(i,1);changed();}
    vector<string> flows={"none","hardware","software"};i=indexOf(flows,f.flow);
    if(field(x+half+9,half,"流控",{"无","硬件","软件"},i,!locked)){f.flow=flows[i];if(i==1)f.rts=false;changed();}
    y+=step;
    auto toggle=[&](float xx,bool& value,string name,bool enabled){
        R r{xx,y,72,25};
        fill({xx,y+4,28,16},value?0x4567e8:dark?0x46566d:0xc2cddd,8);
        circle(xx+(value?19:9),y+12,5.5,0xffffff);
        text({xx+34,y,38,25},name,enabled?c.sub:c.mute,13);
        if(hot(r,enabled)){
            if(s.state=="open")io.lines(s.id,name=="RTS"?!f.rts:f.rts,name=="DTR"?!f.dtr:f.dtr);
            value=!value;changed();
        }
    };
    toggle(x,f.dtr,"DTR",s.state!="waiting");toggle(x+min(87.f,half+4),f.rts,"RTS",f.flow!="hardware"&&s.state!="waiting");
    y+=compact?26:32;
    if(check({x,y,w,23},"断线自动重连",f.reconnect,!locked))changed();
    y+=compact?30:37;
    R p{x,y,w,compact?35.f:38.f};
    bool enabled=locked||portLabel(ports,s.id)!="未插入";
    button(p,"",locked?0:1,false);fill(p.inset(1),!locked?(enabled?(over(p)?0x284bd9:0x395fea):0x97aaf3):over(p)?c.low:c.bg,7);
    auto col=locked?(over(p)?c.red:c.sub):0xffffff;
    icon({x+w/2-40,y,16,p.h},locked?"unplug":"plug",col);
    text({x+w/2-19,y,64,p.h},s.state=="waiting"?"停止重连":locked?"关闭串口":"打开串口",col,14,!locked);
    if(hot(p,enabled))power();
    y=panel.y-sideScroll+divider;
    line(panel.x,y,panel.right(),y,c.edge);
    title("zap","快捷指令");
    fill({x+90,y+head/2-10,34,20},c.selected,6);
    text({x+90,y+head/2-10,34,20},"共享",c.action,11.5,false,1);
    if(tool({x+w-27,y+(head-28)/2,28,28},"plus","添加快捷指令"))commandDialog(-1,{});
    y+=head;
    for(size_t k=0;k<commands.size()&&y<box.bottom();k++,y+=cmdHeight){
        if(y+cmdHeight<=box.y)continue;
        const auto& d=commands[k];R a{x-4,y,w+8,cmdHeight};
        if(over(a))fill(a,c.low,7);
        R key{x,y+cmdHeight/2-10,24,20};
        fill(key,c.low,4);stroke(key,c.edge,4);text(key,(k<12?"F":"")+to_string(k+1),c.mute,11.5,false,1,true);
        text({x+31,y,w-74,cmdHeight},d.name.empty()?d.text:d.name,c.sub,13,false,0,true);
        if(hot({x,y,w-43,cmdHeight},true,d.text.substr(0,140)))setDraft(d);
        if(tool({x+w-42,y+(cmdHeight-24)/2,22,24},"pencil","编辑指令",true,false,14))commandDialog(int(k),d);
        if(tool({x+w-19,y+(cmdHeight-24)/2,22,24},"send","发送此指令",s.canSend(),false,14))send(d);
    }
    if(commands.empty())text({x,y,w,30},"点 + 新建快捷指令",c.mute,12);
    unclip();
}
void App::mainPanel(R box){
    auto& s=tab();float h=H<=740?42:W>=1140?52:48,px0=box.w<760?9:15;
    float x=box.x+px0,y=box.y;
    if(tool({x,y+(h-30)/2,29,30},"panel-left",collapsed?"展开左栏":"收起左栏")){
        collapsed=!collapsed;revealTab=true;changed();
    }
    x+=box.w<760?36:47;
    string names[]={"收发监视","数据波形","协议解析","工具箱"},pics[]={"square-terminal","activity","blocks","wrench"};
    for(int i=0;i<4;i++){
        float w=i==3?74:88;R r{x,y,w,h};bool sel=s.page==i;
        Color col=sel?c.action:c.sub;
        if(over(r))fill({x,y+6,w,h-11},c.low,6);
        icon({x+3,y,17,h},pics[i],col);
        text({x+26,y,w-26,h},names[i],col,14,sel);
        if(sel)fill({x,y+h-3,w,2.5},col,1.25f);
        if(hot(r))page(i);
        x+=w+(box.w<760?10:clamp(W*.015f,12.f,24.f));
    }
    bool live=s.state=="open";float end=box.right()-17;
    if(live&&box.w>=760){
        int64_t sec=max<int64_t>(0,(nowMs()-s.started)/1000);
        char t[40];snprintf(t,40,"%02lld:%02lld:%02lld",sec/3600,sec/60%60,sec%60);
        text({end-78,y,78,h},t,c.mute,12.5,false,2,true);end-=70;
    }
    string status=live?(s.id=="LOOP"?"虚拟回环":"已连接"):s.state=="waiting"?"等待重连":"未连接";
    text({end-62,y,62,h},status,live?c.green:c.mute,12.5,false,2);
    circle(end-measure(status,12.5f)-10,y+h/2,3.6,live?0x16bf87:c.mute);
    float inset0=box.w<760?9:13;
    R r{box.x+inset0,y+h+5,box.w-inset0*2,box.h-h-6};
    if(s.running){
        r.h-=44;
        R job{r.x,r.bottom()+5,r.w,34};fill(job,c.selected,7);
        string name=s.jobType=="file"?"文件发送":s.jobType=="timer"?"定时发送":"多条发送";
        text({job.x+10,job.y,job.w-124,job.h},name+"     "+to_string(s.job.done)+(s.job.total?" / "+to_string(s.job.total):"")+
            (s.jobType=="file"?" B    ":" 条    ")+s.job.message,c.sub,12);
        if(button({job.right()-90,job.y+2,86,30},"停止发送",3))io.cancel(active);
    }
    if(!s.page){
        float compact=H<=740;
        float base=compact?150:clamp(130+H*.068f,176.f,210.f);
        float low=compact?141:160;
        float high=max(low,r.h-(compact?114:128)-(s.find?37:0)-clamp(H*.14f,64.f,150.f));
        float sh=clamp(sendHeight?sendHeight:base,low,high);
        txGrip={r.x,r.bottom()-sh,r.w,10};
        bool held=grip(txGrip,Grip::Send,sendHeight,sh,low,high,0,true);
        fill({r.x+r.w/2-18,txGrip.y+3.5f,36,3},held?c.action:dark?0x455873:0xb9c5d9,1.5f);
        monitor({r.x,r.y,r.w,r.h-sh-1});
        sender({r.x,r.bottom()-sh+10,r.w,sh-10});
    }else{
        r.h-=12;clip(r);
        if(s.page==1)s.plot->draw(*this,r);
        else if(s.page==2)s.protocol->draw(*this,r);
        else drawTools(r);
        unclip();stroke(r,c.edge,9);
    }
}
