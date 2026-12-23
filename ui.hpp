#pragma once
#include "serial.hpp"
#include "vendor/json.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <vector>

using J = nlohmann::json;
using Color = uint32_t; // 0xRRGGBB
struct R {
    float x=0,y=0,w=0,h=0;
    float right()const{return x+w;}
    float bottom()const{return y+h;}
    bool has(float px,float py)const{return px>=x&&py>=y&&px<right()&&py<bottom();}
    R inset(float d)const{return {x+d,y+d,w-d*2,h-d*2};}
};
struct Packet { int64_t ms=0; bool tx=false; Bytes bytes; };
struct Palette {
    Color bg,nav,low,text,sub,mute,edge,soft,action,selected,green,red;
    Color term,top,data,faded,rule,hover,highlight,rx,tx,cr,binary;
};
struct UI {
    Palette c{};
    bool dark=false;
    float W=0,H=0,mx=-1,my=-1; // DIPs
    bool down=false,pressed=false,released=false,clicked=false,dbl=false;
    bool shift=false,ctrl=false,esc=false;
    int wheel=0; // positive = up, number of notches
    bool over(R r)const{return r.has(mx,my);}
    bool hit(R r){if(clicked&&over(r)){clicked=false;return true;}return false;}
    virtual void fill(R,Color,float radius=0,float opacity=1)=0;
    virtual void stroke(R,Color,float radius=0,float thickness=1)=0;
    virtual void line(float x1,float y1,float x2,float y2,Color,float thickness=1)=0;
    virtual void circle(float x,float y,float radius,Color)=0;
    // Single line, vertically centered, ellipsized. align: 0 left, 1 center, 2 right.
    virtual void text(R,const std::string&,Color,float size=13,bool bold=false,int align=0,bool mono=false)=0;
    virtual float measure(const std::string&,float size=13,bool bold=false,bool mono=false)=0;
    virtual void icon(R,const std::string& lucide,Color,float size=16)=0;
    virtual void clip(R)=0;
    virtual void unclip()=0;
    // style: 0 bordered, 1 primary, 2 ghost, 3 active, 4 danger
    virtual bool button(R,const std::string&,int style=0,bool enabled=true,const std::string& tip="")=0;
    virtual bool check(R,const std::string&,bool& value,bool enabled=true)=0;
    virtual bool combo(R,const std::vector<std::string>&,int& index,bool enabled=true)=0;
    virtual bool edit(R,const std::string& id,std::string& value,const std::string& placeholder="",bool multiline=false,bool mono=false)=0;
    virtual void tooltip(const std::string&)=0;
    virtual void toast(const std::string&,bool error=false)=0;
    virtual void changed()=0; // queue config save
    virtual void redraw()=0;
    virtual void copy(const std::string&)=0;
    virtual bool save(const std::string& filename,const std::string& data)=0; // UTF-8 or raw bytes
    virtual void fillBytes(const Bytes&)=0;
    virtual void hand()=0;
};
