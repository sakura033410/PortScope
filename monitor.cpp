#include "app.hpp"
#include <cstring>

static bool choose(App& a,R r,const vector<string>& choices,string& value,bool enabled=true){
    int i=indexOf(choices,value);
    if(!a.combo(r,choices,i,enabled))return false;
    value=choices[i];a.changed();return true;
}
static bool linkButton(App& a,R r,string pic,string label,bool enabled=true,bool trailing=false){
    auto col=enabled?a.c.sub:a.c.mute;
    if(a.over(r)&&enabled)a.fill(r,a.c.soft,5);
    a.icon({r.x+2,r.y,17,r.h},pic,col,15);
    a.text({r.x+24,r.y,r.w-24,r.h},label,col,12.5);
    if(trailing)a.icon({r.right()-16,r.y,16,r.h},"chevron-right",col,14);
    if(!enabled)a.fill(r,a.c.bg,4,.42f);
    return a.hot(r,enabled);
}
void App::monitor(R r){
    auto& s=tab();bool small=r.w<746,compact=H<=740,wideMode=W>=1140&&r.w>=746;
    bool narrow=r.w<670;
    float toolsH=compact?48:56,x=r.x+(small?10:15),y=r.y+(toolsH-32)/2,bw=narrow?36:small?42:50;
    fill(r,c.term,11);stroke(r,c.rule,11);
    R seg{x,y,3*bw+8,32};fill(seg,c.top,7);stroke(seg,c.rule,7);
    const char* labels[]={"文本","HEX","对照"};
    for(int i=0;i<3;i++){
        R b{x+4+i*bw,y+4,bw,24};
        if(s.view==i)fill(b,dark?0x344d71:0xdde7ff,5);else if(over(b))fill(b,c.hover,5);
        text(b,labels[i],s.view==i?(dark?0xffffff:0x304daa):c.faded,12.5,s.view==i,1);
        if(hot(b)){s.view=i;changed();}
    }
    x=seg.right()+6;
    if(choose(*this,{x,y+1,narrow?83.f:90.f,30},codes,s.decoder))s.recode();
    x+=narrow?88:small?99:106;line(x,y+7,x,y+25,c.edge);x+=narrow?5:small?8:14;
    if(check({x,y,64,32},"时间戳",s.time))changed();
    x+=small?68:78;
    if(check({x,y,78,32},"自动滚动",s.follow)){if(s.follow)s.pause(false);changed();}
    float dx=small?30:35;
    x+=narrow?81:small?88:94;
    if(r.w>=808){
        text({x,y,32,32},"接收",c.faded,12.5);
        x+=34;
    }
    static const auto choices=[]{
        vector<string> items;
        for(auto& rule:rxRules)items.push_back(rule.label);
        return items;
    }();
    rxSelector={x,y+1,min(114.f,r.right()-dx*4-26-x),30};
    if(combo(rxSelector,choices,s.rxMode)){
        s.recode();changed();
        if(s.paused)toast("已更新接收分行，继续显示后生效");
    }
    if(over(rxSelector)){
        switch(rxRules[s.rxMode].kind){
        case Split::Auto:tooltip("接收分行：合并间隔小于 30 ms 的片段，文本遇 CR、LF 或 CRLF 分行");break;
        case Split::Lines:tooltip("接收分行：仅按 CR、LF 或 CRLF 分行，适合有行尾的慢速文本");break;
        case Split::Idle:tooltip("接收分行：仅按相邻接收块的时间间隔分行，适合二进制数据");break;
        case Split::Raw:tooltip("接收分行：每次串口读取单独显示，不合并也不拆分");break;
        }
    }
    x=r.right()-dx*4-21;
    if(tool({x,y+2,28,28},"search","搜索  Ctrl + F",true,s.find)){
        s.find=!s.find;s.query.clear();s.filter();if(s.find)focusNext="search";redraw();
    }
    if(tool({x+dx,y+2,28,28},s.paused?"play":"pause",s.paused?"继续显示":"暂停显示，接收不中断",true,s.paused)){
        s.pause(!s.paused);redraw();
    }
    x+=2*dx+10;line(x-9,y+7,x-9,y+25,c.rule);
    if(tool({x,y+2,28,28},"download","保存日志",true,bool(s.capture)))open(Dialog::Logs);
    if(tool({x+dx,y+2,28,28},"trash-2","清空收发记录"))open(Dialog::Clear);
    y=r.y+toolsH;
    if(s.find){
        if(edit({r.x+14,y,r.w-84,30},"search",s.query,"搜索原始字节、文本或时间")){s.filter();redraw();}
        if(button({r.right()-66,y,53,30},"取消",2)){s.find=false;s.query.clear();s.filter();redraw();}
        y+=37;
    }
    float pad=small?13:wideMode?24:21,g=small?4:6;
    float tw=s.time?(small?98:wideMode?144:122):0;
    float dw=small?53:wideMode?79:65,len=small?45:wideMode?58:51;
    float a=r.x+1+pad,b=a+tw+(s.time?g:0),v=b+dw+g,e=r.right()-10-pad-len;
    float space=e-v-g-(s.view==2?g:0);
    float hw=s.view==0?0:s.view==1?space:clamp(ratio*space,110.f,space-110);
    float tx=v+hw+(s.view==2?g:0);
    fill({r.x+1,y,r.w-2,32},c.top);line(r.x+1,y,r.right()-1,y,c.rule);line(r.x+1,y+32,r.right()-1,y+32,c.rule);
    if(s.time)text({a,y,tw,32},"时间",c.faded,12);
    R dir{b,y,dw,32};text(dir,s.dir==0?"方向":s.dir==1?"RX":"TX",c.faded,12);
    icon({b+26,y,14,32},"chevron-down",c.faded,12);
    if(hot(dir,true,"切换全部 / 仅 RX / 仅 TX")){s.dir=(s.dir+1)%3;s.filter();redraw();}
    if(s.view)text({v,y,hw-12,32},"十六进制 · HEX",c.faded,12);
    if(s.view!=1)text({tx,y,e-tx-3,32},"文本 · "+s.decoder,c.faded,12);
    text({e,y,len,32},"长度",c.faded,12,false,2);
    int strip=compact?32:37;
    readArea={r.x+1,y+33,r.w-2,r.bottom()-strip-y-34};
    splitGrip={v+hw-13,y,18,32};
    bool on=false;
    if(s.view==2){
        on=grip(splitGrip,Grip::Split,ratio,hw/space,110/space,1-110/space,.65,false,space);
        float mx=splitGrip.x+7;
        for(int i:{0,4})line(mx+i,y+9,mx+i,y+23,on?c.action:c.mute);
    }
    rows(readArea,a,b,v,tx,e);
    if(s.view==2&&drag==Grip::Split)line(splitGrip.x+9,y+32,splitGrip.x+9,readArea.bottom(),c.action);
    y=readArea.bottom();line(r.x+1,y,r.right()-1,y,c.rule);
    x=a;
    string desc=s.paused?"已暂停显示":s.selected?"已选 "+to_string(s.selected->bytes.size())+" 字节":"未选择";
    float tw2=measure(desc,12.5)+17;
    text({x,y,tw2,float(strip)},desc,c.faded,12.5);x+=tw2;
    line(x,y+10,x,y+strip-10,c.edge);x+=16;
    if(linkButton(*this,{x,y+3,90,float(strip-6)},"copy","复制 HEX",bool(s.selected)))copy(hex(s.selected->bytes));
    if(linkButton(*this,{x+101,y+3,103,float(strip-6)},"corner-down-left","填入发送区",bool(s.selected)))fillBytes(s.selected->bytes);
    if(linkButton(*this,{r.right()-131,y+3,114,float(strip-6)},"binary","字节查看器",bool(s.selected),true))openTool(0);
}

// Iterate decoded UTF-8 with fixed-width cells; CJK and control badges occupy two or more cells.
static int span(const string& t,size_t i){
    unsigned char b=t[i];return b<128?1:b<224?2:b<240?3:4;
}
static int cells(const string& t,size_t i){
    return t[i]=='\r'||t[i]=='\n'?3:span(t,i)>=3&&t.compare(i,3,"\xef\xbf\xbd")?2:1;
}
static int linesIn(const string& t,int n){
    int count=1,x=0;
    for(size_t i=0;i<t.size();i+=span(t,i)){int w=cells(t,i);if(x+w>n){x=0;count++;}x+=w;}
    return count;
}
void App::rows(R r,float a,float b,float x,float t,float end){
    auto& s=tab();auto& items=s.paused?s.held:s.log;
    bool small=r.w<746,large=W>=1140&&!small;
    float fontSize=large?15:small?13:14,meta=large?14:small?12:13;
    float lh=fontSize*1.45f,cw=measure("0",fontSize,false,true);
    float pitch=cw*3+(large?2:small?0:1);
    float rowMin=dense?26.f:H<=740?30.f:large?36.f:33.f;
    int nh=s.view==0?0:max(1,int(((s.view==2?t:end)-x-(s.view==2?14:6))/pitch));
    int nt=s.view==1?0:max(1,int((end-t-14)/cw));
    int key=(nh*10000+nt)*100+px(fontSize)*5+(dense?1:H<=740?2:0);
    float extent=0;
    for(auto& p:items)if(p->match){
        if(p->key!=key){
            int n=max(nh?int((p->bytes.size()+nh-1)/nh):1,nt?linesIn(p->decoded,nt):1);
            p->height=max(rowMin,n*lh+(dense?5:10));p->key=key;
        }
        extent+=p->height;
    }
    if((over(r)&&wheel>0&&extent>r.h)||(over({r.right()-9,r.y,9,r.h})&&pressed)){
        s.follow=false;changed();
    }
    if(s.follow&&!s.paused)s.scroll=max(0.f,extent-r.h);
    scrollBar(r,s.scroll,extent,Grip::LogScroll);
    if(!extent){
        string title=s.find&&!s.query.empty()||s.dir?"没有匹配的记录":s.paused?"显示已暂停":s.state=="open"?"正在监听 "+s.id:s.state=="waiting"?"等待设备重新连接":"串口未打开";
        string info=s.dir||!s.query.empty()?"可切换方向或修改搜索条件":s.id=="LOOP"?"LOOP 是虚拟回环端口，发送的数据将原样返回。":s.state=="open"?"等待接收数据":"选择端口和通信参数后，点击「打开串口」。";
        float y=r.y+r.h/2+(r.h>144?19:-8);
        if(r.h>144)icon({r.x,y-63,r.w,41},"square-terminal",c.faded,38);
        text({r.x,y-10,r.w,24},title,c.data,15,true,1);text({r.x,y+18,r.w,23},info,c.faded,13,false,1);
        return;
    }
    clip({r.x,r.y,r.w-9,r.h});
    float y=r.y-s.scroll;
    for(auto& p:items){
        if(!p->match)continue;
        float h=p->height;
        if(y+h<=r.y){y+=h;continue;}
        if(y>=r.bottom())break;
        R row{r.x,y,r.w-10,h};
        if(over(r)&&over(row)){
            cursor=IDC_IBEAM;
            if(hit(row)||dbl){s.selected=p;redraw();if(dbl)openTool(0);}
        }
        if(s.selected==p){fill(row,c.highlight);fill({r.x,y,3,h},0x6894ff);}
        else if(over(r)&&over(row))fill(row,c.hover);
        float top=y+(dense?2.5f:5.f);
        float my0=max(top,r.y+3);
        if(h<=rowMin)top=my0=y+(h-lh)/2;
        if(s.time)text({a,my0,b-a-2,lh},p->time,c.faded,meta,false,0,true);
        Color color=p->tx?c.tx:c.rx;
        icon({b,my0,15,lh},p->tx?"arrow-up-right":"arrow-down-left",color,15);
        text({b+19,my0,29,lh},p->tx?"TX":"RX",color,meta,true);
        text({end-8,my0,r.right()-end-(small?14.f:large?26.f:22.f),lh},to_string(p->bytes.size())+" B",c.faded,meta,false,2,true);
        if(nh){
            static constexpr char digits[]="0123456789ABCDEF";
            int first=max(0,int((r.y-top)/lh)),last=int((r.bottom()-top)/lh);
            for(int i=first*nh;i<int(p->bytes.size())&&i<(last+1)*nh;i++){
                unsigned v=p->bytes[i];
                char pair[]={digits[v/16],digits[v%16],0};
                text({x+i%nh*pitch,top+i/nh*lh,cw*2+2,lh},pair,(v==13||v==10)?c.cr:c.data,fontSize,false,0,true);
            }
        }
        if(nt){
            auto& raw=p->decoded;
            float yy=top;int col=0;
            for(size_t i=0;i<raw.size()&&yy<r.bottom();){
                int n=span(raw,i),count=cells(raw,i);
                if(col+count>nt){col=0;yy+=lh;}
                if(yy+lh>r.y&&yy<r.bottom()){
                    R charRect{t+cw*col,yy,cw*count+1,lh};
                    unsigned char ch=raw[i];
                    if(ch==10||ch==13){
                        R badge{charRect.x+2,yy+(lh-15)/2,cw*3-4,15};
                        fill(badge,c.cr,3,.13f);text(badge,ch==10?"LF":"CR",c.cr,10.5,true,1,true);
                    }else if(ch<32||ch==127||!raw.compare(i,3,"\xef\xbf\xbd"))text(charRect,"·",c.binary,fontSize,false,0,true);
                    else {
                        size_t j=i+n;
                        while(j<raw.size()&&col+count<nt&&(unsigned char)raw[j]>=32&&(unsigned char)raw[j]<127){count++;j++;}
                        n=int(j-i);charRect.w=cw*count+2;
                        text(charRect,raw.substr(i,n),c.data,fontSize,false,0,true);
                    }
                }
                i+=n;col+=count;
            }
        }
        y+=h;
    }
    unclip();
}
void App::sender(R r){
    auto& s=tab();auto& d=s.draft;
    bool compact=H<=740,small=r.w<745;
    float x=r.x,y=r.y,h=compact?31:37,top=y+h;
    line(x,top,r.right(),top,c.soft);
    for(int i=0;i<3;i++){
        R item{x+i*(small?71.f:78.f),y,61,h};
        text(item,vector<string>{"单条发送","多条发送","文件发送"}[i],i?c.sub:c.action,13.5,!i);
        if(!i)fill({x,top-2,57,2.5},c.action,1);
        if(hot(item)){if(!i)focusNext="message";else open(i==1?Dialog::Multi:Dialog::File);}
    }
    if(linkButton(*this,{r.right()-194,y,91,h},"history","发送历史"))open(Dialog::History);
    if(linkButton(*this,{r.right()-90,y,90,h},"bookmark-plus","存为指令"))commandDialog(-1,d);
    float foot=r.bottom()-(compact?37:41),bx=r.right()-(small?98:W>=1140?125:109);
    entry={x,top+(compact?6:10),bx-x-11,foot-(compact?7:12)-top-(compact?6:10)};
    if(edit(entry,"message",d.text,"输入要发送的内容",true,true))changed();
    Bytes payload,tail;cmdError.clear();
    if(!d.text.empty())try{payload=d.pack(&tail);}catch(const std::exception& e){cmdError=e.what();}
    string len=cmdError.empty()?(tail.empty()?"":"+"+hex(tail)+" · ")+to_string(payload.size())+" B":"格式错误";
    float size=measure(len,12,false,true)+7;
    R indicator{entry.right()-size-5,entry.bottom()-24,size,19};
    fill(indicator,c.bg,3);text(indicator,len,cmdError.empty()?c.mute:c.red,12,false,1,true);
    if(over(indicator))tooltip(cmdError.empty()?"包含行尾与校验的实际字节数":cmdError);
    bool allowed=s.canSend()&&!payload.empty();
    R go{bx,entry.y,r.right()-bx,entry.h};
    fill(go,allowed?(over(go)?0x284cdb:0x395fea):(dark?0x283f86:0x96abf4),10);
    float mid=go.y+go.h/2;
    icon({go.x+go.w/2-27,mid-19,18,20},"send",0xffffff,17);
    text({go.x+go.w/2-4,mid-19,39,20},"发送",0xffffff,15,true);
    text({go.x,mid+3,go.w,17},"Ctrl + Enter",0xe3eaff,11,false,1);
    if(hot(go,allowed,cmdError))send(d);
    int form=d.form;float gap=small?7:12;
    if(combo({x,foot,76,29},forms,form)){
        if(!d.text.empty()){
            if(form){
                string out=hex(encode(d.text,d.code));if(out.size()>131072)throw runtime_error("内容太长，无法在编辑框转换");
                d.text=std::move(out);
            }else{
                auto bytes=parseHex(d.text);auto plain=decode(bytes,d.code);
                if(plain.find('\r')!=string::npos||plain.find('\0')!=string::npos||encode(plain,d.code)!=bytes)throw runtime_error("数据不能无损转换，请保持 HEX 模式");
                d.text=std::move(plain);
            }
        }
        d.form=form;d.eol=0;changed();
    }
    x+=76+gap;
    if(!d.form){choose(*this,{x,foot,89,29},codes,d.code);x+=89+gap;}
    if(combo({x,foot,small?78.f:84.f,29},eols,d.eol))changed();
    x+=(small?78:84)+gap;
    if(!small){line(x,foot+5,x,foot+24,c.edge);x+=gap;}
    text({x,foot,31,29},"校验",c.sub,12.5);
    choose(*this,{x+32,foot,83,29},checks,d.check);
    float right=r.right();
    bool running=s.running&&s.jobType=="timer";
    R period{right-88,foot,88,29};
    if(running){
        fill(period,c.low,7);stroke(period,c.edge,7);
        text({period.x+8,foot,54,29},s.period,c.mute,12);
        if(over(period))tooltip("停止定时发送后可修改间隔");
    }else if(edit(period,"period",s.period,"1000"))changed();
    text({right-30,foot,24,29},"ms",c.mute,12);
    bool valid=true;try{integer(s.period,1);}catch(...){valid=false;stroke({right-88,foot,88,29},c.red,6);}
    if(check({right-177,foot,82,29},"定时发送",running,running||(allowed&&valid)))timer(running);
}
