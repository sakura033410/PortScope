#pragma once
#include "ui.hpp"
#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwrite.h>
#include <string_view>
#include <map>
#include <memory>
#include <functional>
#include <utility>
#include <chrono>
#include <stdexcept>
#include <cstdio>

using std::vector;
using std::string;
using std::wstring;
using std::to_string;
using std::min;
using std::max;
using std::clamp;
using std::runtime_error;
wstring wide(const string& s);
string utf(const wstring& s);
string readFile(const wstring& path,size_t limit=32*1024*1024);
void writeFile(const wstring& path,const string& contents);
string stamp(int64_t ms,int format=0);
inline int64_t nowMs(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
inline int indexOf(const vector<string>& names,const string& value){
    auto i=std::find(names.begin(),names.end(),value);return i==names.end()?0:int(i-names.begin());
}
inline R inset(R r,float x,float y){return {r.x+x,r.y+y,r.w-2*x,r.h-2*y};}
inline int px(float f){return int(std::lround(f));}
inline COLORREF rgb(Color c){return RGB(c>>16,(c>>8)&255,c&255);}
struct Canvas: UI {
    HWND hwnd=nullptr,field=nullptr;
    float scale=1;
    float startX=0,startY=0;
    int wheelDelta=0;
    bool testing=false,busy=false,inFrame=false,again=false,editing=false,fieldSeen=false;
    wstring home;
    string fieldId,focusNext,notice,tip,lastTip;
    vector<string> editOrder;
    bool noticeError=false;
    uint64_t noticeUntil=0,tipSince=0,saveAt=0;
    LPCWSTR cursor=IDC_ARROW;
    HBRUSH bgBrush=nullptr;
    HFONT font=nullptr;
    struct Menu{
        R anchor{};
        vector<string> items;
        int selected=0,offset=0;
        R rect{};
        bool active=false;
    } menu;
    R pendingRect{};
    int pendingChoice=-1;
    ID2D1Factory* factory=nullptr;
    IDWriteFactory* writer=nullptr;
    ID2D1RenderTarget* rt=nullptr;
    ID2D1SolidColorBrush* brush=nullptr;
    ID2D1StrokeStyle* roundStroke=nullptr;
    IDWriteInlineObject* ellipsis=nullptr;
    std::map<int,IDWriteTextFormat*> formats;
    std::map<string,ID2D1PathGeometry*> paths;
    int clipCount=0;
    HDC dc=nullptr;
    HBITMAP bitmap=nullptr;
    void* pixels=nullptr;
    int bitmapW=0,bitmapH=0;
    void initGraphics();
    void discard();
    void startFrame();
    void endFrame();
    void screenshot(string);
    ~Canvas();
    void palette(bool);
    IDWriteTextFormat* fmt(float,bool,bool,bool=false);
    void block(R,const string&,Color,float size=13,bool mono=false);
    void fill(R,Color,float radius=0,float opacity=1) override;
    void stroke(R,Color,float radius=0,float thickness=1) override;
    void line(float,float,float,float,Color,float thickness=1) override;
    void circle(float,float,float,Color) override;
    void text(R,const string&,Color,float size=13,bool bold=false,int align=0,bool mono=false) override;
    void label(R,const wstring&,Color,float size=13,bool bold=false,int align=0,bool mono=false,bool wrap=false);
    float measure(const string&,float size=13,bool bold=false,bool mono=false) override;
    void icon(R,const string&,Color,float size=16) override;
    void clip(R) override;
    void unclip() override;
    bool button(R,const string&,int style=0,bool enabled=true,const string& tip="") override;
    bool check(R,const string&,bool&,bool enabled=true) override;
    bool combo(R,const vector<string>&,int&,bool enabled=true) override;
    bool edit(R,const string&,string&,const string& placeholder="",bool multiline=false,bool mono=false) override;
    bool tool(R,const string&,const string&,bool enabled=true,bool active=false,float size=16);
    bool hot(R,bool enabled=true,const string& tip="");
    void hand()override{cursor=IDC_HAND;}
    void tooltip(const string& msg)override{tip=msg;}
    void toast(const string&,bool error=false) override;
    void changed()override{saveAt=GetTickCount64()+480;redraw();}
    void redraw()override{again=true;}
    void copy(const string&) override;
    bool save(const string&,const string&) override;
    wstring pick(const string& name,bool output);
    void overlay();
    void menuInput();
    void blur();
    void startEdit(R,const string&,const string&,bool,bool);
    void resetMouse();
};
