#pragma once
#include "layout.hpp"
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <exdisp.h>
#include <wrl/client.h>
#include <memory>
#include <map>
#include <set>
#include <stdexcept>
#include <cwctype>

using Microsoft::WRL::ComPtr;
using std::wstring;
using std::vector;
struct Error { wstring message; HRESULT code=S_OK; };
inline void check(HRESULT hr, const wchar_t* action) {
    if (FAILED(hr)) {
        wchar_t code[20]; swprintf_s(code,L" (0x%08X)",static_cast<unsigned>(hr));
        throw Error{wstring(action)+code,hr};
    }
}
struct Appearance {
    int border,background,transparency,width;
    static Appearance from(const layout::Group& g){return {g.border,g.background,g.transparency,g.borderWidth};}
    void apply(layout::Group& g)const{g.border=border;g.background=background;g.transparency=transparency;g.borderWidth=width;}
};
struct Settings {
    bool automatic=false, active=false;
    vector<layout::Group> groups;
    std::map<wstring,int> assigned; // Explicit zero keeps an item out of automatic groups.
    std::optional<Appearance> commonStyle;
    void styleAll(Appearance style){
        commonStyle=style;for(auto& g:groups)style.apply(g);
    }
};
inline void groupPalette(layout::Group& g,int index) {
    constexpr int rim[]={RGB(139,176,226),RGB(168,151,209),RGB(129,182,175),RGB(204,165,137)};
    constexpr int fill[]={RGB(32,50,77),RGB(50,42,75),RGB(28,60,63),RGB(65,49,44)};
    g.border=rim[index%4];g.background=fill[index%4];
}
inline Settings defaults() {
    Settings s;
    const wchar_t* names[]={L"办公",L"开发",L"游戏",L"影音与设计",L"网络与通讯",L"其他应用",L"文件夹",L"文档与文件",L"系统"};
    for(int i=0;i<9;++i){
        s.groups.push_back({i+1,names[i],L"",500+(i%3)*3300,500+(i/3)*3300,3});
        groupPalette(s.groups.back(),i);
    }
    return s;
}
inline wstring lower(wstring s) {
    std::transform(s.begin(),s.end(),s.begin(),[](wchar_t c){return static_cast<wchar_t>(std::towlower(c));});
    return s;
}
inline bool containsAny(const wstring& s,std::initializer_list<const wchar_t*> terms) {
    for(auto t:terms) if(s.find(t)!=wstring::npos) return true;
    return false;
}
inline int classify(const wstring& path,const wstring& name,SFGAOF attrs) {
    if (!(attrs & SFGAO_FILESYSTEM)) return 9;
    if (attrs & SFGAO_FOLDER) return 7;
    auto ext=lower(PathFindExtensionW(path.c_str()));
    bool shortcut=ext==L".lnk", url=ext==L".url";
    if (!shortcut && !url && ext!=L".exe" && ext!=L".appref-ms") return 8;
    wstring evidence=name+L" "+PathFindFileNameW(path.c_str());
    if (shortcut) {
        ComPtr<IShellLinkW> link;
        ComPtr<IPersistFile> file;
        if(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)))
            && SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Load(path.c_str(),STGM_READ))) {
            wchar_t target[MAX_PATH]{},args[2048]{};
            WIN32_FIND_DATAW metadata{};
            link->GetPath(target,MAX_PATH,&metadata,SLGP_RAWPATH);
            link->GetArguments(args,2048);
            evidence+=L" "+wstring(target)+L" "+args;
            // A document or folder shortcut follows its target's type.
            if(metadata.dwFileAttributes!=INVALID_FILE_ATTRIBUTES && (metadata.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return 7;
            auto dest=lower(PathFindExtensionW(target));
            if(!dest.empty() && dest!=L".exe" && dest!=L".com" && dest!=L".bat" && dest!=L".cmd") return 8;
        }
    } else if(url) {
        wchar_t address[2048]{};
        GetPrivateProfileStringW(L"InternetShortcut",L"URL",L"",address,2048,path.c_str());
        evidence+=L" "+wstring(address);
    }
    evidence=lower(evidence);
    if(containsAny(evidence,{L"steam",L"wegame",L"epicgames",L"epic games",L"ubisoft",L"battle.net",L"游戏",L"riot games",L"rockstar games"})) return 3;
    if(containsAny(evidence,{L"visual studio",L"vscode",L"code.exe",L"idea64",L"jetbrains",L"pycharm",L"android studio",L"docker",L"git bash",L"terminal",L"codex",L"cursor.exe"})) return 2;
    if(containsAny(evidence,{L"winword",L"excel",L"powerpnt",L"office",L"wps",L"onenote",L"outlook",L"acrobat",L"notion"})) return 1;
    if(containsAny(evidence,{L"photoshop",L"illustrator",L"premiere",L"figma",L"blender",L"vlc",L"mpv",L"music",L"spotify",L"音乐",L"视频",L"剪映"})) return 4;
    if(url || containsAny(evidence,{L"chrome",L"msedge",L"firefox",L"wechat",L"weixin",L"微信",L"qq.exe",L"telegram",L"飞书",L"teams.exe",L"slack",L"discord",L"浏览器"})) return 5;
    return 6;
}
struct FreePidl { void operator()(ITEMIDLIST* p) const { CoTaskMemFree(p); } };
struct Icon {
    wstring key,name;
    std::unique_ptr<ITEMIDLIST,FreePidl> pidl;
    layout::Point current;
    SFGAOF attrs;
    int type=0;
};
struct Desktop {
    ComPtr<IFolderView2> view;
    HWND window{};
    layout::Point cell{};
    int imageInset=0;
    vector<layout::Screen> screens;
    vector<wstring> screenLabels;
    vector<Icon> icons;
    static BOOL CALLBACK monitor(HMONITOR m,HDC,LPRECT,LPARAM data) {
        auto& d=*reinterpret_cast<Desktop*>(data);
        MONITORINFOEXW info{}; info.cbSize=sizeof(info);
        if(!GetMonitorInfoW(m,&info)) return TRUE;
        DISPLAY_DEVICEW dev{}; dev.cb=sizeof(dev);
        EnumDisplayDevicesW(info.szDevice,0,&dev,EDD_GET_DEVICE_INTERFACE_NAME);
        RECT r=info.rcWork;
        MapWindowPoints(nullptr,d.window,reinterpret_cast<POINT*>(&r),2);
        d.screens.push_back({dev.DeviceID[0]?dev.DeviceID:info.szDevice,
            {r.left,r.top,r.right-r.left,r.bottom-r.top},(info.dwFlags&MONITORINFOF_PRIMARY)!=0});
        d.screenLabels.push_back(wstring(info.szDevice)+L" · "+std::to_wstring(info.rcMonitor.right-info.rcMonitor.left)+L" × "+
            std::to_wstring(info.rcMonitor.bottom-info.rcMonitor.top));
        return TRUE;
    }
    static Desktop read() {
        for(int attempt=0;;++attempt) {
            try{return readOnce();}catch(const Error& e){
                bool transient=e.code==RPC_E_CALL_REJECTED || e.code==RPC_E_SERVERCALL_RETRYLATER ||
                    e.code==RPC_E_DISCONNECTED || e.code==HRESULT_FROM_WIN32(RPC_S_UNKNOWN_IF);
                if(!transient || attempt==3)throw;
                Sleep(60*(attempt+1));
            }
        }
    }
    static Desktop readOnce() {
        Desktop d;
        ComPtr<IShellWindows> windows;
        check(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&windows)),L"连接资源管理器失败");
        VARIANT where{},empty{}; where.vt=VT_I4; where.lVal=CSIDL_DESKTOP;
        long handle=0;
        ComPtr<IDispatch> dispatch;
        check(windows->FindWindowSW(&where,&empty,SWC_DESKTOP,&handle,SWFO_NEEDDISPATCH,&dispatch),L"查找桌面失败");
        if(!dispatch) throw Error{L"桌面尚未就绪"};
        ComPtr<IServiceProvider> service;
        ComPtr<IShellBrowser> browser;
        ComPtr<IShellView> shell;
        check(dispatch.As(&service),L"读取桌面服务失败");
        check(service->QueryService(SID_STopLevelBrowser,IID_PPV_ARGS(&browser)),L"读取桌面窗口失败");
        check(browser->QueryActiveShellView(&shell),L"打开桌面视图失败");
        check(shell.As(&d.view),L"桌面视图不支持图标定位");
        HRESULT windowResult=shell->GetWindow(&d.window);
        if(FAILED(windowResult) || !IsWindow(d.window)){
            // Some Explorer builds do not marshal the inherited IOleWindow method.
            // The desktop view still provides the item and position interfaces.
            d.window=nullptr;
            EnumWindows([](HWND w,LPARAM param)->BOOL {
                wchar_t name[32]{};GetClassNameW(w,name,32);
                if(wcscmp(name,L"WorkerW") && wcscmp(name,L"Progman"))return TRUE;
                HWND def=FindWindowExW(w,nullptr,L"SHELLDLL_DefView",nullptr);
                if(!def || !FindWindowExW(def,nullptr,L"SysListView32",nullptr))return TRUE;
                *reinterpret_cast<HWND*>(param)=def;return FALSE;
            },reinterpret_cast<LPARAM>(&d.window));
            if(!d.window)throw Error{L"资源管理器桌面窗口尚未就绪",windowResult};
        }
        HWND list=FindWindowExW(d.window,nullptr,L"SysListView32",nullptr);
        if(list) d.window=list;
        EnumDisplayMonitors(nullptr,nullptr,monitor,reinterpret_cast<LPARAM>(&d));
        if(d.screens.empty()) throw Error{L"没有可用显示器"};
        POINT spacing{};
        check(d.view->GetSpacing(&spacing),L"读取图标间距失败");
        if(spacing.x<=0 || spacing.y<=0) throw Error{L"桌面图标间距无效"};
        d.cell={spacing.x,spacing.y};
        FOLDERVIEWMODE mode{};int iconSize=0;
        if(SUCCEEDED(d.view->GetViewModeAndIconSize(&mode,&iconSize)) && iconSize>0)
            d.imageInset=std::max(0,(d.cell.x-MulDiv(iconSize,GetDpiForWindow(d.window),96))/2);
        ComPtr<IShellFolder> folder;
        check(d.view->GetFolder(IID_PPV_ARGS(&folder)),L"读取桌面目录失败");
        ComPtr<IEnumIDList> all;
        check(d.view->Items(SVGIO_ALLVIEW,IID_PPV_ARGS(&all)),L"枚举桌面图标失败");
        if(!all) return d;
        for(;;) {
            PITEMID_CHILD raw=nullptr;
            auto next=all->Next(1,&raw,nullptr);
            if(next==S_FALSE) break;
            check(next,L"读取图标列表失败");
            Icon icon{}; icon.pidl.reset(raw);
            auto getName=[&](SHGDNF mode) {
                STRRET sr{}; PWSTR p=nullptr;
                check(folder->GetDisplayNameOf(raw,mode,&sr),L"读取图标名称失败");
                check(StrRetToStrW(&sr,raw,&p),L"转换图标名称失败");
                wstring value(p); CoTaskMemFree(p); return value;
            };
            icon.key=getName(SHGDN_FORPARSING); icon.name=getName(SHGDN_NORMAL);
            icon.attrs=SFGAO_FILESYSTEM|SFGAO_FOLDER;
            PCUITEMID_CHILD child=raw;
            check(folder->GetAttributesOf(1,&child,&icon.attrs),L"读取图标类型失败");
            POINT p{}; check(d.view->GetItemPosition(raw,&p),L"读取图标位置失败");
            icon.current={p.x,p.y};
            d.icons.push_back(std::move(icon));
        }
        std::sort(d.icons.begin(),d.icons.end(),[](const Icon& a,const Icon& b){return a.key<b.key;});
        return d;
    }
    int groupOf(Icon& i,const Settings& s) {
        auto it=s.assigned.find(i.key);
        if(it!=s.assigned.end()) return it->second;
        if(!s.automatic) return 0;
        if(!i.type) i.type=classify(i.key,i.name,i.attrs);
        return std::any_of(s.groups.begin(),s.groups.end(),[&](auto& g){return g.id==i.type;})?i.type:0;
    }
    layout::Result plan(const Settings& s) {
        vector<layout::Item> items;
        std::map<std::pair<int,wstring>,int> ranks;
        for(auto& g:s.groups) for(size_t i=0;i<g.order.size();++i) ranks[{g.id,g.order[i]}]=static_cast<int>(i);
        for(auto& i:icons) {
            int id=groupOf(i,s);
            auto rank=ranks.find({id,i.key});
            items.push_back({i.key,id,i.current,rank==ranks.end()?INT_MAX:rank->second});
        }
        UINT dpi=GetDpiForWindow(window);
        return layout::plan(screens,s.groups,items,cell,MulDiv(8,dpi,96),MulDiv(28,dpi,96),imageInset);
    }
    vector<wstring> droppedOrder(const Settings& s,const layout::Group& group,int slot,const vector<wstring>& keys) {
        std::set<wstring> incoming(keys.begin(),keys.end()),remaining;
        for(auto& i:icons) if(groupOf(i,s)==group.id && !incoming.count(i.key))remaining.insert(i.key);
        vector<wstring> order;
        for(auto& key:group.order) if(remaining.erase(key))order.push_back(key);
        order.insert(order.end(),remaining.begin(),remaining.end());
        order.insert(order.begin()+std::min<size_t>(slot,order.size()),keys.begin(),keys.end());
        return order;
    }
    bool move(const vector<layout::Move>& moves) {
        vector<PCUITEMID_CHILD> ids;
        vector<POINT> points;
        for(auto m:moves) {
            auto& i=icons.at(m.index);
            if(i.current.x==m.to.x && i.current.y==m.to.y) continue;
            ids.push_back(i.pidl.get()); points.push_back({m.to.x,m.to.y});
        }
        if(ids.empty())return false;
        check(view->SelectAndPositionItems(static_cast<UINT>(ids.size()),ids.data(),points.data(),SVSI_POSITIONITEM),L"摆放图标失败");
        return true;
    }
};
