#include "canvas.hpp"
#include <commdlg.h>
#include <commctrl.h>
#include <cstring>
#include <ctime>

wstring wide(const string& s){
    if(s.empty())return {};
    wstring w(MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),nullptr,0),0);
    MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),w.data(),int(w.size()));return w;
}
string utf(const wstring& w){
    if(w.empty())return {};
    string s(WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr),0);
    WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),int(s.size()),nullptr,nullptr);return s;
}
string readFile(const wstring& path,size_t limit){
    auto f=std::unique_ptr<FILE,decltype(&fclose)>(_wfopen(path.c_str(),L"rb"),fclose);
    if(!f)throw runtime_error("无法读取文件");
    _fseeki64(f.get(),0,SEEK_END);auto n=_ftelli64(f.get());rewind(f.get());
    if(n<0||size_t(n)>limit)throw runtime_error("文件过大");
    string s(n,0);if(fread(s.data(),1,n,f.get())!=size_t(n))throw runtime_error("读取失败");return s;
}
void writeFile(const wstring& path,const string& contents){
    wstring tmp=path+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    FILE* f=_wfopen(tmp.c_str(),L"wb");
    if(!f)throw runtime_error("无法创建文件");
    const auto n=fwrite(contents.data(),1,contents.size(),f);
    if(fclose(f)||n!=contents.size()||!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
        DeleteFileW(tmp.c_str());throw runtime_error("文件写入失败，请检查文件是否被占用");
    }
}
string stamp(int64_t ms,int format){
    time_t t=ms/1000;tm a{};localtime_s(&a,&t);
    char b[48];strftime(b,sizeof(b),format==2?"%Y%m%d-%H%M%S":format?"%Y-%m-%d %H:%M:%S":"%H:%M:%S",&a);
    if(format!=2)snprintf(b+strlen(b),8,".%03d",int(ms%1000));
    return b;
}
template<class T> static void release(T*& p){if(p)p->Release();p=nullptr;}
static void checked(HRESULT r){if(FAILED(r))throw runtime_error("无法创建 Direct2D / DirectWrite 绘图资源");}
static const std::map<string,vector<short>> shapes={
#include "icons.inc"
};
static auto rect(R r){return D2D1::RectF(r.x,r.y,r.right(),r.bottom());}
void Canvas::palette(bool d){
    dark=d;
    c=d?Palette{0x192332,0x101826,0x202c3d,0xedf2fc,0xc3cfe2,0x9cafc8,0x344359,0x2c394d,0x95aeff,0x253958,0x59e1b5,0xff8f9a,
        0x0d1522,0x141f30,0xe1eaf8,0x9aaec8,0x2b3950,0x1b2a40,0x223755,0x5edcba,0x82b4ff,0xe8ba7d,0x8a9cb6}
      :Palette{0xffffff,0xeff2f7,0xf6f8fc,0x1c273b,0x455570,0x6b7b93,0xdce2ec,0xe9edf4,0x365be1,0xecf1ff,0x00815d,0xc73c4b,
        0xffffff,0xf6f8fc,0x1c2b41,0x576a86,0xdce4ef,0xf0f5fb,0xe7efff,0x007c61,0x285fcc,0x915307,0x657891};
    if(bgBrush)DeleteObject(bgBrush);
    bgBrush=CreateSolidBrush(rgb(c.bg));
}
void Canvas::initGraphics(){
    checked(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,&factory));
    checked(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),reinterpret_cast<IUnknown**>(&writer)));
    checked(factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND,D2D1_CAP_STYLE_ROUND,D2D1_CAP_STYLE_ROUND,D2D1_LINE_JOIN_ROUND),nullptr,0,&roundStroke));
    checked(writer->CreateEllipsisTrimmingSign(fmt(13,false,false),&ellipsis));
}
void Canvas::discard(){
    release(brush);release(rt);
    if(dc){DeleteDC(dc);DeleteObject(bitmap);dc=nullptr;bitmap=nullptr;}
}
Canvas::~Canvas(){
    discard();for(auto&[_,a]:formats)release(a);for(auto&[_,a]:paths)release(a);
    release(ellipsis);release(roundStroke);release(writer);release(factory);
    if(bgBrush)DeleteObject(bgBrush);if(font)DeleteObject(font);
}
void Canvas::startFrame(){
    RECT client;GetClientRect(hwnd,&client);
    int w=client.right,h=client.bottom;W=w/scale;H=h/scale;
    if(!rt){
        if(testing){
            ID2D1DCRenderTarget* p=nullptr;
            auto prop=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE));
            checked(factory->CreateDCRenderTarget(&prop,&p));rt=p;
        }else{
            ID2D1HwndRenderTarget* p=nullptr;
            checked(factory->CreateHwndRenderTarget(D2D1::RenderTargetProperties(),D2D1::HwndRenderTargetProperties(hwnd,D2D1::SizeU(w,h)),&p));rt=p;
        }
        checked(rt->CreateSolidColorBrush(D2D1::ColorF(0u),&brush));
    }
    if(testing){
        if(!dc||bitmapW!=w||bitmapH!=h){
            if(dc){DeleteDC(dc);DeleteObject(bitmap);}
            dc=CreateCompatibleDC(nullptr);
            BITMAPINFO info{};auto& b=info.bmiHeader;b.biSize=sizeof(b);b.biWidth=w;b.biHeight=-h;b.biPlanes=1;b.biBitCount=32;
            bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);SelectObject(dc,bitmap);
            bitmapW=w;bitmapH=h;
        }
        checked(static_cast<ID2D1DCRenderTarget*>(rt)->BindDC(dc,&client));
    }else{
        auto p=static_cast<ID2D1HwndRenderTarget*>(rt);
        if(p->GetPixelSize().width!=UINT(w)||p->GetPixelSize().height!=UINT(h))checked(p->Resize(D2D1::SizeU(w,h)));
    }
    rt->SetDpi(scale*96,scale*96);rt->BeginDraw();rt->Clear(D2D1::ColorF(c.nav));
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    cursor=IDC_ARROW;fieldSeen=false;tip.clear();again=false;
}
void Canvas::endFrame(){
    while(clipCount>0)unclip();
    auto hr=rt->EndDraw();if(hr==D2DERR_RECREATE_TARGET){discard();redraw();}else checked(hr);
    if(!fieldSeen&&field)blur();
    if(!testing&&mx>=0)SetCursor(LoadCursor(nullptr,cursor));
    resetMouse();
}
void Canvas::screenshot(string name){
    if(!testing||!dc)return;
    BITMAPFILEHEADER f{};BITMAPINFOHEADER b{};f.bfType=0x4d42;f.bfOffBits=sizeof(f)+sizeof(b);f.bfSize=f.bfOffBits+bitmapW*bitmapH*4;
    b.biSize=sizeof(b);b.biWidth=bitmapW;b.biHeight=-bitmapH;b.biPlanes=1;b.biBitCount=32;
    writeFile(home+L"\\"+wide(name)+L".bmp",string((char*)&f,sizeof(f))+string((char*)&b,sizeof(b))+string((char*)pixels,bitmapW*bitmapH*4));
}
void Canvas::resetMouse(){pressed=released=clicked=dbl=esc=false;wheel=0;}
void Canvas::fill(R r,Color col,float rad,float a){
    if(r.w<=0||r.h<=0)return;brush->SetColor(D2D1::ColorF(col,a));
    if(rad>0)rt->FillRoundedRectangle(D2D1::RoundedRect(rect(r),rad,rad),brush);
    else rt->FillRectangle(rect(r),brush);
}
void Canvas::stroke(R r,Color col,float rad,float s){
    if(r.w<=s||r.h<=s)return;brush->SetColor(D2D1::ColorF(col));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(rect(r.inset(s/2)),rad,rad),brush,s);
}
void Canvas::line(float a,float b,float x,float y,Color col,float s){
    brush->SetColor(D2D1::ColorF(col));
    if(s==1){if(a==x)a=x=(floorf(a*scale)+.5f)/scale;if(y==b)b=y=(floorf(b*scale)+.5f)/scale;}
    rt->DrawLine({a,b},{x,y},brush,s);
}
void Canvas::circle(float x,float y,float r,Color col){
    brush->SetColor(D2D1::ColorF(col));rt->FillEllipse(D2D1::Ellipse({x,y},r,r),brush);
}
void Canvas::clip(R r){rt->PushAxisAlignedClip(rect(r),D2D1_ANTIALIAS_MODE_ALIASED);clipCount++;}
void Canvas::unclip(){if(clipCount){rt->PopAxisAlignedClip();clipCount--;}}
IDWriteTextFormat* Canvas::fmt(float size,bool bold,bool mono,bool wrap){
    int key=px(size*10)*8+bold+2*mono+4*wrap;
    auto& f=formats[key];if(f)return f;
    checked(writer->CreateTextFormat(mono?L"Consolas":L"Microsoft YaHei UI",nullptr,bold?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,L"zh-cn",&f));
    f->SetWordWrapping(wrap?DWRITE_WORD_WRAPPING_WRAP:DWRITE_WORD_WRAPPING_NO_WRAP);
    return f;
}
void Canvas::label(R r,const wstring& w,Color col,float size,bool bold,int align,bool mono,bool wrap){
    if(w.empty()||r.w<=0||r.h<=0)return;
    IDWriteTextLayout* l=nullptr;
    if(FAILED(writer->CreateTextLayout(w.data(),UINT32(w.size()),fmt(size,bold,mono,wrap),r.w,r.h,&l)))return;
    if(!wrap){
        l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};l->SetTrimming(&trim,ellipsis);
    }
    if(align)l->SetTextAlignment(align==1?DWRITE_TEXT_ALIGNMENT_CENTER:DWRITE_TEXT_ALIGNMENT_TRAILING);
    brush->SetColor(D2D1::ColorF(col));
    rt->DrawTextLayout({r.x,r.y},l,brush,D2D1_DRAW_TEXT_OPTIONS_CLIP);l->Release();
}
void Canvas::text(R r,const string& s,Color col,float size,bool bold,int align,bool mono){
    label(r,wide(s.substr(0,2048)),col,size,bold,align,mono);
}
void Canvas::block(R r,const string& s,Color color,float size,bool mono){label(r,wide(s),color,size,false,0,mono,true);}
float Canvas::measure(const string& s,float size,bool bold,bool mono){
    auto w=wide(s);IDWriteTextLayout* l=nullptr;DWRITE_TEXT_METRICS m{};
    if(SUCCEEDED(writer->CreateTextLayout(w.data(),UINT32(w.size()),fmt(size,bold,mono),100000,1000,&l))){l->GetMetrics(&m);l->Release();}
    return m.widthIncludingTrailingWhitespace;
}
void Canvas::icon(R r,const string& name,Color color,float size){
    auto& geo=paths[name];
    if(!geo){
        auto it=shapes.find(name);if(it==shapes.end()){text(r,"·",color,size,true,1);return;}
        checked(factory->CreatePathGeometry(&geo));ID2D1GeometrySink* sink=nullptr;checked(geo->Open(&sink));
        bool first=true;
        auto& points=it->second;
        for(size_t i=0;i+1<points.size();i+=2){
            if(points[i]==-32000){if(!first)sink->EndFigure(D2D1_FIGURE_END_OPEN);first=true;continue;}
            D2D1_POINT_2F p{points[i]/64.f,points[i+1]/64.f};
            if(first)sink->BeginFigure(p,D2D1_FIGURE_BEGIN_HOLLOW);else sink->AddLine(p);
            first=false;
        }
        if(!first)sink->EndFigure(D2D1_FIGURE_END_OPEN);
        sink->Close();sink->Release();
    }
    brush->SetColor(D2D1::ColorF(color));auto mat=D2D1::Matrix3x2F::Scale(size/24,size/24)*D2D1::Matrix3x2F::Translation(r.x+(r.w-size)/2,r.y+(r.h-size)/2);
    rt->SetTransform(mat);rt->DrawGeometry(geo,brush,1.85f,roundStroke);rt->SetTransform(D2D1::Matrix3x2F::Identity());
}
bool Canvas::hot(R r,bool enabled,const string& help){
    if(!over(r))return false;
    if(!help.empty())tooltip(help);
    if(!enabled)return false;
    hand();return hit(r);
}
bool Canvas::tool(R r,const string& name,const string& help,bool enabled,bool active,float size){
    if(active||enabled&&over(r))fill(r,active?c.selected:c.soft,6);
    icon(r,name,!enabled?c.mute:active?c.action:c.sub,size);
    if(!enabled)fill(r,c.bg,5,.42f);
    return hot(r,enabled,help);
}
bool Canvas::button(R r,const string& title,int style,bool enabled,const string& help){
    bool hovered=enabled&&over(r);
    if(style==1)fill(r,enabled?(hovered?0x274edb:0x395fea):(dark?0x263f86:0x99acf4),7);
    else if(style==3||hovered)fill(r,style==3?c.selected:c.soft,6);
    else if(style==0||style==4){fill(r,c.bg,7);stroke(r,c.edge,7);}
    text(inset(r,2,0),title,style==1?0xffffff:!enabled?c.mute:style==4?c.red:style==3?c.action:c.sub,13,style==1||style==3,1);
    return hot(r,enabled,help);
}
bool Canvas::check(R r,const string& title,bool& value,bool enabled){
    R mark{r.x,r.y+r.h/2-7,14,14};
    fill(mark,value?(enabled?0x4266ed:c.mute):c.bg,3);
    if(value)icon(mark,"check",0xffffff,13);else stroke(mark,c.mute,3);
    text({r.x+20,r.y,r.w-20,r.h},title,enabled?c.sub:c.mute,12.5f);
    if(hot(r,enabled)){value=!value;return true;}return false;
}
