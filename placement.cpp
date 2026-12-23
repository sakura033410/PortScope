#include "placement.hpp"
#include <shellscalingapi.h>

namespace {
// QScreen::name() is the monitor's friendly name, not the adapter name
// (\\.\DISPLAY1). Retain the adapter name as a fallback for remote displays.
std::map<wstring,string> monitorNames() {
    std::map<wstring,string> names;
    UINT32 n=0,m=0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&n,&m)) return names;
    vector<DISPLAYCONFIG_PATH_INFO> paths(n);
    vector<DISPLAYCONFIG_MODE_INFO> modes(m);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&n,paths.data(),&m,modes.data(),nullptr)) return names;
    for (UINT32 k=0;k<n;++k) {
        const auto& path=paths[k];
        DISPLAYCONFIG_SOURCE_DEVICE_NAME from{};
        DISPLAYCONFIG_TARGET_DEVICE_NAME to{};
        from.header={DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME,sizeof(from),path.sourceInfo.adapterId,path.sourceInfo.id};
        to.header={DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME,sizeof(to),path.targetInfo.adapterId,path.targetInfo.id};
        if (!DisplayConfigGetDeviceInfo(&from.header) && !DisplayConfigGetDeviceInfo(&to.header)
            && to.monitorFriendlyDeviceName[0])
            names.emplace(from.viewGdiDeviceName,utf(to.monitorFriendlyDeviceName));
    }
    return names;
}

struct Screen {
    HMONITOR handle;
    MONITORINFOEXW info{};
    UINT dpi=96;
    string name;
    explicit Screen(HMONITOR h):handle(h) {
        info.cbSize=sizeof(info);
        if (!GetMonitorInfoW(h,&info)) throw runtime_error("无法读取显示器工作区");
        UINT y=0;
        if (FAILED(GetDpiForMonitor(h,MDT_EFFECTIVE_DPI,&dpi,&y))||!dpi) dpi=96;
    }
    int dip(int v) const {return MulDiv(v,96,dpi);}
    int pixels(int v) const {return MulDiv(v,dpi,96);}
    // Qt scales dimensions and insets but leaves the monitor origin in
    // native desktop coordinates, even on mixed-DPI desktops.
    J origin() const {
        return {info.rcMonitor.left+dip(info.rcWork.left-info.rcMonitor.left),
                info.rcMonitor.top+dip(info.rcWork.top-info.rcMonitor.top)};
    }
    void place(HWND hwnd,bool center=true,int x=0,int y=0,int w=0,int h=0) const {
        auto& area=info.rcWork;
        int aw=dip(area.right-area.left),ah=dip(area.bottom-area.top);
        w=max(900,min(aw,w?w:min(aw-30,1280)));
        h=max(550,min(ah,h?h:min(ah-40,855)));
        x=max(0,center?(aw-w)/2:min(x,aw-w));
        y=max(0,center?(ah-h)/2:min(y,ah-h));
        int left=area.left+pixels(x),top=area.top+pixels(y),width=pixels(w),height=pixels(h);
        // WM_DPICHANGED can apply a suggested size during a move between
        // monitors. Reapply the requested logical size on the new monitor.
        auto previous=MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST);
        auto apply=[&]{
            SetWindowPos(hwnd,nullptr,left,top,width,height,SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOACTIVATE);
        };
        apply();
        if (previous!=handle) apply();
    }
};

BOOL CALLBACK collect(HMONITOR h,HDC,LPRECT,LPARAM p) {
    reinterpret_cast<vector<HMONITOR>*>(p)->push_back(h);
    return TRUE;
}

vector<Screen> screens() {
    auto names=monitorNames();
    vector<HMONITOR> handles;
    EnumDisplayMonitors(nullptr,nullptr,collect,reinterpret_cast<LPARAM>(&handles));
    vector<Screen> result;
    for (auto h:handles) {
        auto& s=result.emplace_back(h);
        auto name=names.find(s.info.szDevice);
        s.name=(name!=names.end()?name->second:utf(s.info.szDevice));
        if (s.info.dwFlags&MONITORINFOF_PRIMARY) std::swap(s,result.front());
    }
    if (result.empty()) throw runtime_error("找不到可用显示器");
    return result;
}

bool hasNormalRect(const J& saved) {
    if (!saved.contains("normal")) return false;
    auto& a=saved["normal"];
    if (!a.is_array()||a.size()!=4) return false;
    for (const auto& n:a)
        if (!n.is_number_integer()||n.get<double>()<INT_MIN||n.get<double>()>INT_MAX) return false;
    return a[2]>0&&a[3]>0;
}
}

bool restoreWindow(HWND hwnd,const wstring& path) {
    auto all=screens();
    J saved;
    if (GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES) {
        try {saved=J::parse(readFile(path,65536),nullptr,false);}
        catch(const runtime_error&) {all.front().place(hwnd); throw;}
    }
    if (!hasNormalRect(saved)) {
        all.front().place(hwnd);
        return false;
    }
    const Screen* match=nullptr;
    for (auto& s:all) {
        if (saved["screen"]!=s.name && saved["screen"]!=utf(s.info.szDevice)) continue;
        if (!match) match=&s;
        if (saved["origin"]==s.origin()) {match=&s;break;}
    }
    auto& a=saved["normal"];
    (match?*match:all.front()).place(hwnd,!match,a[0],a[1],a[2],a[3]);
    return saved["maximized"]==true;
}

void storeWindow(HWND hwnd,const wstring& path) {
    WINDOWPLACEMENT wp{};
    wp.length=sizeof(wp);
    if (!GetWindowPlacement(hwnd,&wp)) return;
    bool minimized=IsIconic(hwnd),maximized=IsZoomed(hwnd)||(minimized&&(wp.flags&WPF_RESTORETOMAXIMIZED));
    RECT rect=wp.rcNormalPosition;
    bool normal=!maximized&&!minimized;
    if (normal&&!GetWindowRect(hwnd,&rect)) return;
    if (IsRectEmpty(&rect)) return;
    HMONITOR target=MonitorFromRect(&rect,MONITOR_DEFAULTTONEAREST);
    for (auto& s:screens()) {
        if (s.handle!=target) continue;
        // WINDOWPLACEMENT uses workspace coordinates for top-level windows.
        // GetWindowRect, in contrast, already includes any taskbar offset.
        if (!normal&&!(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_TOOLWINDOW))
            OffsetRect(&rect,s.info.rcWork.left-s.info.rcMonitor.left,s.info.rcWork.top-s.info.rcMonitor.top);
        J r={s.dip(rect.left-s.info.rcWork.left),s.dip(rect.top-s.info.rcWork.top),
             s.dip(rect.right-rect.left),s.dip(rect.bottom-rect.top)};
        J state={{"screen",s.name},{"origin",s.origin()},{"normal",r},{"maximized",maximized}};
        writeFile(path,state.dump(2));
        return;
    }
}

void resetWindow(HWND hwnd) {
    Screen target(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST));
    if (IsZoomed(hwnd)||IsIconic(hwnd)) ShowWindow(hwnd,SW_SHOWNORMAL);
    target.place(hwnd);
}
