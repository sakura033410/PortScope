#include "app.hpp"
#include "placement.hpp"
#include <commctrl.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <filesystem>

namespace {
struct Pointer {
    float x,y;
    bool down,pressed,released,clicked,dbl,esc;
    int wheel;
    explicit Pointer(const UI& u):x(u.mx),y(u.my),down(u.down),pressed(u.pressed),released(u.released),
        clicked(u.clicked),dbl(u.dbl),esc(u.esc),wheel(u.wheel){}
    void restore(UI& u)const{
        u.mx=x;u.my=y;u.down=down;u.pressed=pressed;u.released=released;
        u.clicked=clicked;u.dbl=dbl;u.esc=esc;u.wheel=wheel;
    }
};
float dpi(HWND w){return GetDpiForWindow(w)/96.f;}
void fail(const wstring& message){
    MessageBoxW(nullptr,message.c_str(),L"PortScope",MB_ICONERROR|MB_OK);
}
}

void App::render(){
    if(inFrame||busy||closing||!factory||active.empty()||IsIconic(hwnd))return;
    RECT area;GetClientRect(hwnd,&area);
    if(area.right<1||area.bottom<1)return;
    inFrame=true;
    Pointer pointer(*this);
    try{
        startFrame();
        const bool popup=menu.active,dialog=modal!=Dialog::None;
        if(popup)menuInput();
        if(popup||dialog){mx=my=-10000;down=false;resetMouse();}
        try{
            editOrder.clear();
            drawBody();
            if(dialog){
                if(!popup)pointer.restore(*this);
                editOrder.clear();
                drawDialog();
            }
        }catch(const std::exception& e){
            while(clipCount>0)unclip();
            toast(e.what(),true);
        }
        mx=pointer.x;my=pointer.y;down=pointer.down;
        overlay();
        endFrame();nudge=0;
    }catch(...){
        pointer.restore(*this);resetMouse();inFrame=false;discard();throw;
    }
    inFrame=false;
}

void App::tick(){
    if(closing||busy||inFrame)return;
    auto now=GetTickCount64();
    poll();
    if(saveAt&&now>=saveAt)persist();
    if(now>=nextScan&&!menu.active){refresh();redraw();}
    if(now>=nextTick){
        nextTick=now+500;
        if(tab().state=="open"||!lastTip.empty())redraw();
    }
    if(now>=nextTimer&&tab().page==2&&tab().protocol&&tab().protocol->waiting()){
        nextTimer=now+65;redraw();
    }
    if(noticeUntil&&now>=noticeUntil){noticeUntil=0;notice.clear();redraw();}
    if(again)render();
}
bool App::key(UINT vk){
    if(inFrame||busy||active.empty())return false;
    if(menu.active){
        if(vk==VK_ESCAPE)menu.active=false;
        else if(vk==VK_RETURN){
            pendingRect=menu.anchor;pendingChoice=menu.selected;menu.active=false;
        }else if(vk==VK_UP||vk==VK_DOWN){
            int rows=px((menu.rect.h-8)/30);
            menu.selected=clamp(menu.selected+(vk==VK_UP?-1:1),0,int(menu.items.size())-1);
            menu.offset=clamp(menu.offset,max(0,menu.selected-rows+1),menu.selected);
        }
        render();return true;
    }
    if(ctrl&&vk=='A'&&field){SendMessage(field,EM_SETSEL,0,-1);return true;}
    auto& s=tab();
    if(vk==VK_TAB){
        vector<Grip> handles;
        if(modal==Dialog::None){
            if(!collapsed)handles.push_back(Grip::Side);
            if(s.page==0){
                if(s.view==2)handles.push_back(Grip::Split);
                handles.push_back(Grip::Send);
            }
        }
        int n=int(handles.size()+editOrder.size());
        if(!n)return false;
        int i=shift?0:-1;
        for(int k=0;k<int(handles.size());k++)if(handles[k]==focusGrip)i=k;
        for(int k=0;k<int(editOrder.size());k++)if(editOrder[k]==fieldId)i=int(handles.size())+k;
        i=(i+n+(shift?-1:1))%n;blur();
        focusGrip=i<int(handles.size())?handles[i]:Grip::None;
        if(focusGrip==Grip::None)focusNext=editOrder[i-handles.size()];
        render();return true;
    }
    if(vk==VK_ESCAPE){
        if(modal==Dialog::None&&s.page==0&&s.find){
            blur();s.query.clear();s.find=false;s.filter();
        }else{esc=true;blur();focusGrip=Grip::None;}
        render();return true;
    }
    if(modal!=Dialog::None){
        if(modal==Dialog::Baud&&vk==VK_RETURN){
            tab().cfg.baud=integer(number,1,100000000);open(Dialog::None);changed();render();return true;
        }
        return false;
    }
    if(!field&&focusGrip!=Grip::None){
        const bool vertical=focusGrip==Grip::Send;
        if(vk==(vertical?VK_UP:VK_LEFT)||vk==(vertical?VK_DOWN:VK_RIGHT)){
            nudge=(vk==VK_UP||vk==VK_LEFT)?-12:12;
            render();return true;
        }
    }
    if(vk>=VK_F1&&vk<=VK_F12){
        if(vk-VK_F1<commands.size()){setDraft(commands[vk-VK_F1]);render();}
        return true;
    }
    if(ctrl&&vk=='F'){
        page(0);s.find=true;focusNext="search";render();return true;
    }
    if(ctrl&&vk=='C'&&!field&&s.page==0&&s.selected){copy(hex(s.selected->bytes));return true;}
    if(ctrl&&vk==VK_RETURN&&s.page==0){
        if(s.canSend())send(s.draft);
        return true;
    }
    return false;
}

void App::closeApp(){
    if(closing||busy||inFrame)return;
    closing=true;
    KillTimer(hwnd,1);
    if(!testing){
        try{
            persist();
            if(!readonly)storeWindow(hwnd,home+L"\\window.json");
        }catch(const std::exception& e){fail(L"无法保存设置："+wide(e.what()));}
    }
    io.shutdown();poll(SIZE_MAX);blur();
    DestroyWindow(hwnd);
}
LRESULT App::message(UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_NCCALCSIZE:return 0;
    case WM_GETMINMAXINFO:{
        MONITORINFO m{sizeof(m)};
        auto mm=(MINMAXINFO*)lp;
        float d=testing?1:dpi(hwnd);
        mm->ptMinTrackSize={px(900*d),px(550*d)};
        if(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&m)){
            mm->ptMaxPosition={m.rcWork.left-m.rcMonitor.left,m.rcWork.top-m.rcMonitor.top};
            mm->ptMaxSize={m.rcWork.right-m.rcWork.left,m.rcWork.bottom-m.rcWork.top};
        }
        return 0;
    }
    case WM_NCHITTEST:{
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(hwnd,&p);
        if(!IsZoomed(hwnd)){
            RECT b;GetClientRect(hwnd,&b);int gap=px(5*scale);
            bool l=p.x<gap,r=p.x>=b.right-gap,t=p.y<gap,bottom=p.y>=b.bottom-gap;
            if(t)return l?HTTOPLEFT:r?HTTOPRIGHT:HTTOP;
            if(bottom)return l?HTBOTTOMLEFT:r?HTBOTTOMRIGHT:HTBOTTOM;
            if(l||r)return l?HTLEFT:HTRIGHT;
        }
        if(modal==Dialog::None&&!menu.active&&(caption.has(p.x/scale,p.y/scale)||brand.has(p.x/scale,p.y/scale)))return HTCAPTION;
        return HTCLIENT;
    }
    case WM_DPICHANGED:
        if(!testing){
            blur();menu.active=false;
            scale=HIWORD(wp)/96.f;
            RECT& r=*reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
            redraw();
        }
        return 0;
    case WM_SIZE:
        if(!testing){menu.active=false;revealTab=true;InvalidateRect(hwnd,nullptr,FALSE);}
        return 0;
    case WM_SETCURSOR:
        if(LOWORD(lp)==HTCLIENT){SetCursor(LoadCursor(nullptr,cursor));return TRUE;}
        break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{
        PAINTSTRUCT ps;BeginPaint(hwnd,&ps);EndPaint(hwnd,&ps);
        if(!testing)render();return 0;
    }
    case WM_COMMAND:
        if(field&&HWND(lp)==field&&HIWORD(wp)==EN_CHANGE){
            editing=true;
            if(!testing)render();
        }
        return 0;
    case WM_CTLCOLOREDIT:
        SetTextColor(HDC(wp),rgb(c.text));SetBkColor(HDC(wp),rgb(c.bg));return LRESULT(bgBrush);
    case WM_DEVICECHANGE:nextScan=GetTickCount64()+200;return TRUE;
    case WM_TIMER:if(wp==1)tick();return 0;
    case WM_CAPTURECHANGED:
        down=false;drag=Grip::None;blocked=false;return 0;
    case WM_MOUSELEAVE:
        if(!down){mx=my=-1;redraw();}
        return 0;
    case WM_MOUSEMOVE:case WM_LBUTTONDOWN:case WM_LBUTTONUP:case WM_LBUTTONDBLCLK:case WM_MOUSEWHEEL:{
        if(busy||inFrame||closing||active.empty())return 0;
        POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(msg==WM_MOUSEWHEEL)ScreenToClient(hwnd,&p);
        mx=p.x/scale;my=p.y/scale;
        shift=wp&MK_SHIFT;ctrl=wp&MK_CONTROL;
        bool up=msg==WM_LBUTTONUP;
        if(msg==WM_MOUSEMOVE){
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,hwnd,0};TrackMouseEvent(&track);
            if(down&&(fabsf(mx-startX)>5||fabsf(my-startY)>5))blocked=true;
            redraw();return 0;
        }else if(msg==WM_MOUSEWHEEL){
            wheelDelta+=GET_WHEEL_DELTA_WPARAM(wp);
            wheel=wheelDelta/WHEEL_DELTA;wheelDelta%=WHEEL_DELTA;
        }else if(up){
            released=down;clicked=down&&!blocked&&drag==Grip::None;down=false;
        }else{
            blur();focusGrip=Grip::None;SetCapture(hwnd);
            startX=mx;startY=my;
            blocked=menu.active&&!over(menu.rect);
            pressed=down=true;dbl=msg==WM_LBUTTONDBLCLK;
        }
        auto before=modal;
        render();
        if(msg==WM_LBUTTONDBLCLK&&modal!=before)blocked=true;
        if(up)redraw();
        if(up){drag=Grip::None;if(GetCapture()==hwnd)ReleaseCapture();}
        return 0;
    }
    case WM_CLOSE:closeApp();return 0;
    case WM_QUERYENDSESSION:
        if(!testing&&!active.empty()){persist();if(!readonly)storeWindow(hwnd,home+L"\\window.json");}
        return TRUE;
    case WM_DESTROY:PostQuitMessage(exitStatus);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    App* app=(App*)GetWindowLongPtrW(w,GWLP_USERDATA);
    if(msg==WM_NCCREATE){
        app=static_cast<App*>(((CREATESTRUCTW*)lp)->lpCreateParams);app->hwnd=w;
        SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(app));
    }
    if(!app)return DefWindowProcW(w,msg,wp,lp);
    try{return app->message(msg,wp,lp);}
    catch(const std::exception& e){app->toast(e.what(),true);return 0;}
}
static int run(HINSTANCE inst,App& app){
    if(!app.testing){
        wchar_t path[MAX_PATH];
        if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,path)))throw runtime_error("无法定位配置目录");
        app.home=wstring(path)+L"\\PortScope";
        if(!CreateDirectoryW(app.home.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)throw runtime_error("无法创建配置目录");
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSEXW cls{sizeof(cls)};
    cls.style=CS_DBLCLKS;cls.lpfnWndProc=proc;cls.hInstance=inst;
    cls.hIcon=LoadIconW(inst,MAKEINTRESOURCEW(101));cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.lpszClassName=L"PortScope.Native.2";
    if(!RegisterClassExW(&cls))throw runtime_error("窗口注册失败");
    DWORD style=WS_POPUP|WS_THICKFRAME|WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX|WS_CLIPCHILDREN;
    HWND w=CreateWindowExW(0,cls.lpszClassName,L"PortScope 串口调试工具",style,0,0,1220,832,nullptr,nullptr,inst,&app);
    if(!w)throw runtime_error("无法创建主窗口");
    DWORD round=2;
    DwmSetWindowAttribute(w,33,&round,sizeof(round));
    app.initGraphics();
    if(!app.testing)app.scale=dpi(w);
    app.load();
    if(app.testing){
        int ret=app.selfTest();
        app.closeApp();return ret;
    }
    bool maximize=restoreWindow(w,app.home+L"\\window.json");
    app.scale=dpi(w);
    ShowWindow(w,SW_SHOWNORMAL);if(maximize)ShowWindow(w,SW_MAXIMIZE);
    UpdateWindow(w);SetTimer(w,1,25,nullptr);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){
        if(msg.message==WM_KEYDOWN&&(msg.hwnd==w||msg.hwnd==app.field)){
            app.ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
            app.shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
            try{
                if((msg.lParam&(1LL<<30))&&(msg.wParam==VK_RETURN&&app.ctrl||msg.wParam>=VK_F1&&msg.wParam<=VK_F12))continue;
                if(app.key(UINT(msg.wParam)))continue;
            }catch(const std::exception& e){app.toast(e.what(),true);continue;}
        }
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    int n=0;
    LPWSTR* args=CommandLineToArgvW(GetCommandLineW(),&n);
    bool testing=n>=2&&wcscmp(args[1],L"--self-test")==0;
    wstring home=testing&&n==3?args[2]:L"";
    LocalFree(args);
    int ret=1;
    HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try{
        if(testing){
            namespace fs=std::filesystem;
            if(!fs::path(home).is_absolute())return 2;
            fs::create_directories(home);
            if(!fs::is_empty(home))return 2;
        }
        App app;app.testing=testing;app.home=home;
        ret=run(instance,app);
    }catch(const std::exception& ex){
        if(!testing)fail(wide(ex.what()));
        else try{writeFile(home+L"\\failed.txt",ex.what());}catch(...){}
    }
    if(SUCCEEDED(com))CoUninitialize();
    return ret;
}
