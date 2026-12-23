#include "canvas.hpp"
#include <commdlg.h>
#include <commctrl.h>
#include <uxtheme.h>

bool Canvas::combo(R r,const vector<string>& items,int& index,bool enabled){
    fill(r,enabled?c.bg:c.low,7);stroke(r,enabled&&over(r)?c.action:c.edge,7);
    if(index>=0&&size_t(index)<items.size())text({r.x+9,r.y,r.w-28,r.h},items[index],enabled?c.text:c.mute,12.5);
    icon({r.right()-23,r.y,20,r.h},"chevron-down",c.mute,13);
    if(enabled&&pendingChoice>=0&&fabsf(pendingRect.x-r.x)<.5f&&fabsf(pendingRect.y-r.y)<.5f){
        int next=std::exchange(pendingChoice,-1);
        if(next<int(items.size())&&next!=index){index=next;return true;}
    }
    if(hot(r,enabled)&&!items.empty()){
        menu.anchor=r;menu.items=items;menu.active=true;menu.selected=index;
        int rows=min(int(items.size()),min(12,int((H-20)/30)));
        float width=max(90.f,r.w);for(auto& s:items)width=max(width,measure(s)+39);
        width=min(width,W-16);
        float y=r.bottom()+4,h=rows*30+8;
        if(y+h>H-8)y=max(8.f,r.y-h-4);
        menu.rect={min(r.x,W-8-width),y,width,h};menu.offset=clamp(index-rows+1,0,int(items.size())-rows);redraw();
    }
    return false;
}
void Canvas::menuInput(){
    R r=menu.rect;
    if(esc||(pressed&&!over(r))){menu.active=false;redraw();return;}
    int count=px((r.h-8)/30);
    menu.offset=clamp(menu.offset-wheel*3,0,int(menu.items.size())-count);
    if(clicked&&over(r)){
        int row=int((my-r.y-4)/30);
        if(row>=0&&row<count){pendingRect=menu.anchor;pendingChoice=menu.offset+row;}
        menu.active=false;redraw();
    }
}
void Canvas::toast(const string& message,bool error){notice=message;noticeError=error;noticeUntil=GetTickCount64()+(error?5000:2300);redraw();}
void Canvas::overlay(){
    auto now=GetTickCount64();
    if(menu.active){
        auto r=menu.rect;fill({r.x+1,r.y+3,r.w,r.h},0x071837,9,.15f);fill(r,c.bg,8);stroke(r,c.edge,8);
        int count=px((r.h-8)/30);
        for(int j=0;j<count;j++){
            int i=j+menu.offset;R a{r.x+4,r.y+4+j*30,r.w-8,30};
            if(over(a)){hand();fill(a,c.low,5);}
            if(i==menu.selected){fill(a,c.selected,5);icon({a.right()-24,a.y,22,a.h},"check",c.action,14);}
            text({a.x+6,a.y,a.w-26,a.h},menu.items[i],i==menu.selected?c.action:c.text);
        }
        if(count<int(menu.items.size()))fill({r.right()-4,r.y+4+menu.offset*(r.h-8)/menu.items.size(),3,count*(r.h-8)/menu.items.size()},c.mute,2);
    }
    if(now<noticeUntil&&!notice.empty()){
        float w=min(W-32,measure(notice)+36);
        R r{(W-w)/2,H-86,w,36};fill(r,noticeError?(dark?0x4a2430:0xfff1f2):c.selected,7);stroke(r,noticeError?c.red:c.edge,7);
        text(inset(r,8,0),notice,noticeError?c.red:c.text,13,false,1);
    }
    if(lastTip!=tip){tipSince=now;lastTip=tip;}
    if(!tip.empty()&&!menu.active&&now-tipSince>=500){
        float w=min(W-12,measure(tip,12)+18);
        R r{clamp(mx+8,5.f,W-w-5),min(my+20,H-32),w,27};fill(r,c.text,6);text(r,tip,c.bg,12,false,1);
    }
    pendingChoice=-1;
}
void Canvas::blur(){
    if(!field)return;
    HWND prev=std::exchange(field,nullptr);
    if(GetFocus()==prev)SetFocus(hwnd);
    DestroyWindow(prev);fieldId.clear();editing=false;
}
void Canvas::startEdit(R r,const string& id,const string& value,bool multi,bool mono){
    blur();fieldId=id;
    DWORD style=WS_CHILD|WS_VISIBLE|WS_TABSTOP|(multi?ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL:ES_AUTOHSCROLL);
    wstring s=wide(value);
    if(multi){wstring out;for(auto ch:s){if(ch=='\n'&&(out.empty()||out.back()!='\r'))out+=L'\r';out+=ch;}s=std::move(out);}
    field=CreateWindowExW(0,L"EDIT",s.c_str(),style,px(r.x*scale),px(r.y*scale),px(r.w*scale),px(r.h*scale),hwnd,nullptr,GetModuleHandle(nullptr),nullptr);
    if(!field){toast("无法打开编辑框",true);return;}
    if(dark)SetWindowTheme(field,L"DarkMode_Explorer",nullptr);
    if(font)DeleteObject(font);
    font=CreateFontW(-px((mono?15:13)*scale),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,mono?L"Consolas":L"Microsoft YaHei UI");
    SendMessage(field,WM_SETFONT,(WPARAM)font,TRUE);SendMessage(field,EM_SETLIMITTEXT,multi?1048576:131072,0);
    SetFocus(field);
    if(multi){
        LRESULT loc=SendMessage(field,EM_CHARFROMPOS,0,MAKELPARAM(px((mx-r.x)*scale),px((my-r.y)*scale)));
        int pos=over(r)?LOWORD(loc):int(s.size());SendMessage(field,EM_SETSEL,pos,pos);
    }else SendMessage(field,EM_SETSEL,0,-1);
    editing=false;
}
bool Canvas::edit(R r,const string& id,string& value,const string& placeholder,bool multi,bool mono){
    editOrder.push_back(id);
    bool active=field&&fieldId==id;
    R box=inset(r,8,multi?7.f:max(1.f,(r.h-21)/2));
    if(id=="message"&&box.w>280)box.w-=125;
    if(id=="period")box.w-=19;
    if(over(r))cursor=IDC_IBEAM;
    if(hit(r)||focusNext==id){
        focusNext.clear();startEdit(box,id,value,multi,mono);active=field!=nullptr;
    }
    fill(r,c.bg,7);stroke(r,active?c.action:c.edge,7);
    if(active){
        fieldSeen=true;
        RECT current;GetWindowRect(field,&current);MapWindowPoints(nullptr,hwnd,(POINT*)&current,2);
        if(current.left!=px(box.x*scale)||current.top!=px(box.y*scale)||current.right-current.left!=px(box.w*scale)||current.bottom-current.top!=px(box.h*scale))
            MoveWindow(field,px(box.x*scale),px(box.y*scale),px(box.w*scale),px(box.h*scale),TRUE);
        if(!editing)return false;
        editing=false;
        wstring s(GetWindowTextLengthW(field)+1,0);s.resize(GetWindowTextW(field,s.data(),int(s.size())));
        string out=utf(s);
        if(multi){size_t k=0;for(size_t i=0;i<out.size();i++)if(out[i]!='\r'||i+1==out.size()||out[i+1]!='\n')out[k++]=out[i];out.resize(k);}
        if(id=="message"&&out.size()>131072&&wide(out).size()>131072){
            blur();toast("发送内容超过 131072 个字符，已保留原草稿，请使用文件发送",true);
            return false;
        }
        if(out!=value){value=std::move(out);return true;}
        return false;
    }
    if(multi)block(box,value.empty()?placeholder:value.substr(0,12000),value.empty()?c.mute:c.text,mono?15:13,mono&&!value.empty());
    else text(box,value.empty()?placeholder:value,value.empty()?c.mute:c.text,13,false,0,mono);
    return false;
}
void Canvas::copy(const string& text){
    if(testing){writeFile(home+L"\\clipboard.txt",text);return;}
    if(!OpenClipboard(hwnd))throw runtime_error("剪贴板被占用");
    auto w=wide(text);auto n=(w.size()+1)*sizeof(wchar_t);
    HGLOBAL mem=GlobalAlloc(GMEM_MOVEABLE,n);
    if(mem){
        if(auto p=GlobalLock(mem)){memcpy(p,w.c_str(),n);GlobalUnlock(mem);EmptyClipboard();if(SetClipboardData(CF_UNICODETEXT,mem))mem=nullptr;}
        if(mem)GlobalFree(mem);else toast("已复制");
    }
    CloseClipboard();
}
wstring Canvas::pick(const string& name,bool output){
    if(testing)return home+L"\\"+wide(name);
    vector<wchar_t> path(32768,0);auto n=wide(name);
    if(output)std::copy(n.begin(),n.end(),path.begin());
    wstring ext=n.substr(n.find_last_of(L'.')+1);
    OPENFILENAMEW of{sizeof(of)};of.hwndOwner=hwnd;of.lpstrFile=path.data();of.nMaxFile=DWORD(path.size());
    of.lpstrFilter=L"所有文件\0*.*\0\0";of.lpstrDefExt=output?ext.c_str():nullptr;
    of.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_EXPLORER|(output?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    busy=true;BOOL ok=output?GetSaveFileNameW(&of):GetOpenFileNameW(&of);busy=false;
    mx=my=-1;resetMouse();down=false;
    return ok?wstring(path.data()):wstring();
}
bool Canvas::save(const string& name,const string& data){
    auto path=pick(name,true);if(path.empty())return false;
    if(name.ends_with(".csv")&&!data.starts_with("\xef\xbb\xbf"))writeFile(path,"\xef\xbb\xbf"+data);
    else writeFile(path,data);
    toast("已保存 "+name);return true;
}
