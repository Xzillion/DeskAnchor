#include "store.hpp"
#include "layout_changes.hpp"
#include "frames.hpp"
#include "editor.hpp"
#include "drop.hpp"
#include "app.hpp"
#include "integration.hpp"
#include "update.hpp"
#include "update_download.hpp"
#include <uxtheme.h>
#include <deque>
#include <future>
#include <system_error>
#include <thread>

namespace {
constexpr UINT shellEvent=WM_APP+1, trayEvent=WM_APP+2, desktopMoved=WM_APP+3;
constexpr UINT settle=1, recheck=2;
constexpr UINT updateTimer=18;
constexpr UINT menuTipTimer=19;
HWND menuTips{};
HMENU tipMenu{};
UINT tipCommand{};
ULONGLONG tipSince{};
bool tipVisible{};
inline constexpr wchar_t pauseHelp[]=L"暂停自动定位，图标保留在当前位置。点击「应用布局设置」可恢复固定。";
inline constexpr wchar_t undoHelp[]=L"恢复上次整理前的图标位置、自动排列和网格对齐选项，并暂停固定。容器配置会保留。";
TOOLINFOW layoutMenuTool(HWND owner,UINT id){
    TOOLINFOW info{sizeof(info)};info.hwnd=owner;info.uId=id;
    info.uFlags=TTF_TRACK|TTF_ABSOLUTE|TTF_TRANSPARENT;
    info.lpszText=const_cast<wchar_t*>(id==PAUSEFIX?pauseHelp:undoHelp);return info;
}
void hideMenuTip(HWND h){
    if(tipCommand){
        auto info=layoutMenuTool(h,tipCommand);
        SendMessageW(menuTips,TTM_TRACKACTIVATE,FALSE,reinterpret_cast<LPARAM>(&info));
    }
    tipCommand=0;tipVisible=false;
}
constexpr UINT layoutPanelMessage=WM_APP+40;
std::future<updates::Result> updateCheck;
HWND mainWindow{}, watchedView{};
HFONT sectionFont{};
HWINEVENTHOOK moveHook{}, dragHook{};
DWORD watchedProcess{};
UINT taskbarMessage{};
ULONG shellWatch{};
NOTIFYICONDATAW tray{};
std::map<int,HICON> appIcons;
bool trayReady{},busy{},dirty{};
int retry{}, displayChecks{};
bool warnedAboutSpace{};
Desktop desktop;
Settings committed,draft;
Frames frames;
Integration integration;
UINT launchMessage{};
std::deque<POINT> quickRequests;
constexpr UINT quickTimer=17;
std::map<wstring,int> shellImages;
DropSurface drops;
layout::Result visibleLayout;
vector<layout::Rect> looseCells;
struct PendingDrop { int group=-1,slot=-1;vector<wstring> keys; };
PendingDrop pendingDrop;
int hoverGroup=-1,hoverSlot=-1;
constexpr UINT previewMessage=WM_APP+11,acceptMessage=WM_APP+12;
struct ContainerPosition {int id=-1;POINT origin{},cursor{};bool finish=false,resizing=false;};
ContainerPosition pendingPosition;
constexpr UINT positionTimer=15;
constexpr UINT commitTimer=16;
bool arrange(Settings next,bool persist,bool useDraft,bool* positioned=nullptr);

HWND control(int id){return GetDlgItem(mainWindow,id);}
void status(const wstring& s){SetDlgItemTextW(mainWindow,STATUS,s.c_str());}
void schedule(int ms=550){if(committed.active) SetTimer(mainWindow,settle,ms,nullptr);}
void CALLBACK winEvent(HWINEVENTHOOK,DWORD event,HWND h,LONG object,LONG,DWORD,DWORD) {
    // Explorer also captures the mouse on an ordinary icon click.
    if(committed.active && event==EVENT_SYSTEM_DRAGDROPSTART &&
       (h==watchedView || (h && GetAncestor(h,GA_ROOT)==GetAncestor(watchedView,GA_ROOT))) &&
       (GetAsyncKeyState(VK_LBUTTON)&0x8000)) {
        PostMessageW(mainWindow,DropSurface::armMessage,0,0);return;
    }
    if(!mainWindow || !committed.active || (h!=watchedView && event!=EVENT_SYSTEM_DRAGDROPEND)) return;
    if(event==EVENT_OBJECT_LOCATIONCHANGE && object!=OBJID_CLIENT) return;
    PostMessageW(mainWindow,desktopMoved,0,0);
}
void watch(HWND view) {
    DWORD pid{}; GetWindowThreadProcessId(view,&pid);
    watchedView=view;
    if(pid==watchedProcess) return;
    if(moveHook) UnhookWinEvent(moveHook);
    if(dragHook) UnhookWinEvent(dragHook);
    watchedProcess=pid;
    moveHook=SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE,EVENT_OBJECT_LOCATIONCHANGE,nullptr,winEvent,pid,0,WINEVENT_OUTOFCONTEXT);
    dragHook=SetWinEventHook(EVENT_SYSTEM_DRAGDROPSTART,EVENT_SYSTEM_DRAGDROPEND,nullptr,winEvent,pid,0,WINEVENT_OUTOFCONTEXT);
}
int groupId() {
    int row=static_cast<int>(SendMessageW(control(GROUPS),LB_GETCURSEL,0,0));
    return row<0?-1:static_cast<int>(SendMessageW(control(GROUPS),LB_GETITEMDATA,row,0));
}
auto groupBy(int id) {
    return std::find_if(draft.groups.begin(),draft.groups.end(),[&](auto& g){return g.id==id;});
}
vector<wstring> selected() {
    vector<wstring> keys;
    for(int row=-1;(row=ListView_GetNextItem(control(ICONS),row,LVNI_SELECTED))>=0;)
        if(static_cast<size_t>(row)<desktop.icons.size()) keys.push_back(desktop.icons[row].key);
    return keys;
}
void showFixedCounts(){
    status(L"已固定 "+std::to_wstring(visibleLayout.frames.size())+L" 个容器 · "+std::to_wstring(visibleLayout.moves.size())+L" 个图标");
}
void buttons() {
    int count=ListView_GetSelectedCount(control(ICONS));
    auto summary=count?L"已选 "+std::to_wstring(count)+L" 项":wstring();
    SetDlgItemTextW(mainWindow,ICONSELECTION,summary.c_str());
}
int placeHeadingAction(int caption,int button){
    HWND heading=control(caption);
    RECT r{};GetWindowRect(heading,&r);MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&r),2);
    auto dc=GetDC(heading);auto font=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(heading,WM_GETFONT,0,0)));
    wchar_t title[32]{};int length=GetWindowTextW(heading,title,32);
    SIZE text{};GetTextExtentPoint32W(dc,title,length,&text);
    SelectObject(dc,font);ReleaseDC(heading,dc);
    int dpi=GetDpiForWindow(mainWindow),hit=MulDiv(26,dpi,96),gap=MulDiv(2,dpi,96);
    RECT line{};GetWindowRect(control(AUTOMATIC),&line);
    MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&line),2);
    int center=(line.top+line.bottom)/2;
    UINT flags=SWP_NOACTIVATE|SWP_NOZORDER;
    SetWindowPos(heading,nullptr,r.left,center-hit/2,text.cx+1,hit,flags);
    int x=r.left+text.cx+1;
    SetWindowPos(control(button),nullptr,x,center-hit/2,hit,hit,flags);
    return x+hit+gap;
}
void layoutSectionHeadings(){
    LOGFONTW font{};
    GetObjectW(reinterpret_cast<HFONT>(SendMessageW(mainWindow,WM_GETFONT,0,0)),sizeof(font),&font);
    font.lfHeight=-MulDiv(11,GetDpiForWindow(mainWindow),72);font.lfWeight=FW_SEMIBOLD;
    if(auto next=CreateFontIndirectW(&font)){
        for(int id:{GROUPHEADING,ICONHEADING})SendMessageW(control(id),WM_SETFONT,reinterpret_cast<WPARAM>(next),TRUE);
        if(sectionFont)DeleteObject(sectionFont);
        sectionFont=next;
    }
    placeHeadingAction(GROUPHEADING,NEWGROUP);
    int x=placeHeadingAction(ICONHEADING,REFRESH);
    RECT heading{};GetWindowRect(control(ICONHEADING),&heading);
    MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&heading),2);
    UINT flags=SWP_NOACTIVATE|SWP_NOZORDER;
    RECT list{};GetWindowRect(control(ICONS),&list);MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&list),2);
    SetWindowPos(control(ICONSELECTION),nullptr,x,heading.top,list.right-x,heading.bottom-heading.top,flags);
    HWND automatic=control(AUTOMATIC);
    RECT panel{},checkBox{};GetWindowRect(control(GROUPPANEL),&panel);GetWindowRect(automatic,&checkBox);
    MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&panel),2);
    MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&checkBox),2);
    SIZE ideal{};
    if(SendMessageW(automatic,BCM_GETIDEALSIZE,0,reinterpret_cast<LPARAM>(&ideal)) && ideal.cx>0)
        SetWindowPos(automatic,nullptr,panel.right-ideal.cx,checkBox.top,ideal.cx,checkBox.bottom-checkBox.top,flags);
}
void layoutVersionLink(){
    auto version=L"v"+updates::label(updates::installed);
    HWND label=control(APPVERSIONLABEL),button=control(REPOSITORY);
    SetWindowTextW(label,version.c_str());
    HDC dc=GetDC(label);auto prior=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(label,WM_GETFONT,0,0)));
    SIZE size{};GetTextExtentPoint32W(dc,version.c_str(),static_cast<int>(version.size()),&size);
    SelectObject(dc,prior);ReleaseDC(label,dc);
    RECT row{},list{};GetWindowRect(button,&row);GetWindowRect(control(ICONS),&list);
    for(auto r:{&row,&list})MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(r),2);
    int dpi=GetDpiForWindow(mainWindow),w=MulDiv(25,dpi,96),gap=MulDiv(2,dpi,96);
    int left=list.right-size.cx-1,iconLeft=left-gap-w;
    UINT flags=SWP_NOZORDER|SWP_NOACTIVATE;
    SetWindowPos(label,nullptr,left,(row.top+row.bottom-size.cy)/2,size.cx+1,size.cy,flags);
    SetWindowPos(button,nullptr,iconLeft,row.top,w,row.bottom-row.top,flags);
}
void layoutGroupPanel() {
    HWND list=control(GROUPS);
    RECT area{};GetWindowRect(control(GROUPPANEL),&area);
    MapWindowPoints(nullptr,mainWindow,reinterpret_cast<POINT*>(&area),2);
    int dpi=GetDpiForWindow(mainWindow),pad=MulDiv(4,dpi,96);
    int w=area.right-area.left-2*pad,h=area.bottom-area.top-2*pad;
    int row=MulDiv(32,dpi,96),count=static_cast<int>(SendMessageW(list,LB_GETCOUNT,0,0));
    SendMessageW(list,LB_SETITEMHEIGHT,0,row);
    UINT flags=SWP_NOZORDER|SWP_NOACTIVATE;
    SetWindowPos(list,nullptr,area.left+pad,area.top+pad,w,h,flags|(count?SWP_SHOWWINDOW:SWP_HIDEWINDOW));
    InvalidateRect(control(GROUPPANEL),nullptr,FALSE);
}
void populate(int focus=-1,const vector<wstring>& select={}) {
    auto list=control(ICONS),groups=control(GROUPS);
    std::set<wstring> selection(select.begin(),select.end());
    if(focus<0) focus=groupId();
    SendMessageW(list,WM_SETREDRAW,FALSE,0); SendMessageW(groups,WM_SETREDRAW,FALSE,0);
    ListView_DeleteAllItems(list); SendMessageW(groups,LB_RESETCONTENT,0,0);
    std::map<int,int> counts;
    for(size_t i=0;i<desktop.icons.size();++i) {
        auto& icon=desktop.icons[i]; int id=desktop.groupOf(icon,draft);
        auto g=groupBy(id); ++counts[id];
        LVITEMW item{}; item.mask=LVIF_TEXT; item.iItem=static_cast<int>(i); item.pszText=icon.name.data();
        auto cached=shellImages.find(icon.key);
        if(cached==shellImages.end()) {
            SHFILEINFOW info{};
            auto images=SHGetFileInfoW(reinterpret_cast<LPCWSTR>(icon.pidl.get()),0,&info,sizeof(info),SHGFI_PIDL|SHGFI_SYSICONINDEX|SHGFI_SMALLICON);
            if(images){
                if(!ListView_GetImageList(list,LVSIL_SMALL))ListView_SetImageList(list,reinterpret_cast<HIMAGELIST>(images),LVSIL_SMALL);
                cached=shellImages.emplace(icon.key,info.iIcon).first;
            }
        }
        if(cached!=shellImages.end()){item.mask|=LVIF_IMAGE;item.iImage=cached->second;}
        ListView_InsertItem(list,&item);
        const wchar_t* name=g==draft.groups.end()?L"未分组":g->name.c_str();
        ListView_SetItemText(list,i,1,const_cast<wchar_t*>(name));
        if(selection.count(icon.key)) ListView_SetItemState(list,i,LVIS_SELECTED,LVIS_SELECTED);
    }
    for(auto& g:draft.groups) {
        if(g.id<100 && !draft.automatic && !counts[g.id]) continue;
        wstring name=g.name+L"   ("+std::to_wstring(counts[g.id])+L")";
        auto row=SendMessageW(groups,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(name.c_str()));
        SendMessageW(groups,LB_SETITEMDATA,row,g.id);
        if(g.id==focus) SendMessageW(groups,LB_SETCURSEL,row,0);
    }
    if(SendMessageW(groups,LB_GETCOUNT,0,0)>0){
        if(groupId()<0)SendMessageW(groups,LB_SETCURSEL,0,0);
    }
    SendMessageW(list,WM_SETREDRAW,TRUE,0); SendMessageW(groups,WM_SETREDRAW,TRUE,0);
    layoutGroupPanel();
    auto selectedRow=SendMessageW(groups,LB_GETCURSEL,0,0);
    if(selectedRow!=LB_ERR)SendMessageW(groups,LB_SETCURSEL,selectedRow,0);
    InvalidateRect(list,nullptr,TRUE); InvalidateRect(groups,nullptr,TRUE);
    InvalidateRect(control(SIDEPREVIEW),nullptr,FALSE);
    CheckDlgButton(mainWindow,AUTOMATIC,draft.automatic?BST_CHECKED:BST_UNCHECKED);
    buttons();
}
void refresh() {
    auto selection=selected();
    desktop=Desktop::read(); watch(desktop.window); populate(groupId(),selection);
}
void changed(int focus,const vector<wstring>& keys) {
    dirty=layoutChanges(committed,draft).total()!=0; populate(focus,keys);
    status(dirty?L"有待应用的更改。点击「应用布局设置」更新桌面。":L"布局设置与已保存的配置一致。");
}
void editGroup(bool create,const POINT* quick=nullptr) {
    auto keys=selected(); int id=groupId();
    Editor e{};e.creating=create;
    if(create) {
        if(quick)desktop=Desktop::read();
        id=100;
        for(auto& g:draft.groups) id=std::max(id,g.id+1);
        for(auto& g:committed.groups) id=std::max(id,g.id+1);
        e.value={id,L"新容器",L"",4000,2000,3};
        groupPalette(e.value,id-100);
        if(committed.commonStyle)committed.commonStyle->apply(e.value);
        auto used=[&](const Settings& s){return std::any_of(s.groups.begin(),s.groups.end(),[&](const auto& g){return g.name==e.value.name;});};
        for(int n=2;used(committed)||used(draft);++n)e.value.name=L"新容器 "+std::to_wstring(n);
        if(quick){
            POINT p=*quick;ScreenToClient(desktop.window,&p);
            for(const auto& screen:desktop.screens)if(layout::intersects(screen.area,{p.x,p.y,1,1})){
                e.value.monitor=screen.id;e.value.x=layout::fraction(p.x-screen.area.x,screen.area.w);
                e.value.y=layout::fraction(p.y-screen.area.y,screen.area.h);break;
            }
            // Allocate after all existing containers. Save the free spot the
            // user actually sees, even after a second click at the same point.
            auto trial=committed;trial.groups.push_back(e.value);
            auto allocation=desktop.plan(trial);
            if(!allocation.fits)throw Error{L"该工作区没有可容纳新容器的空位。"};
            auto area=layout::screenFor(desktop.screens,e.value.monitor).area;
            auto rect=allocation.frames.back().rect;
            e.value.x=layout::fraction(rect.x-area.x,area.w);
            e.value.y=layout::fraction(rect.y-area.y,area.h);
        }
    } else {
        auto it=groupBy(id); if(it==draft.groups.end()) return;
        e.value=*it;
    }
    if(!quick && !e.edit(mainWindow,desktop)) return;
    if(create) {
        auto insert=[&](Settings& s) {
            auto at=std::find_if(s.groups.begin(),s.groups.end(),[](auto& g){return g.id<100;});
            s.groups.insert(at,e.value);
        };
        Settings next=committed;insert(next);
        if(!arrange(std::move(next),true,false))return;
        insert(draft);draft.active=true;
        populate(id,keys);
        status(L"已创建「"+e.value.name+L"」。把桌面图标拖进容器即可。");
        if(!quick && trayReady && !dirty && IsWindowVisible(mainWindow))ShowWindow(mainWindow,SW_MINIMIZE);
        return;
    } else *groupBy(id)=e.value;
    changed(id,keys);
}
bool arrange(Settings next,bool manual,bool useDraft,bool* positioned) {
    auto d=Desktop::read(); watch(d.window);
    auto plan=d.plan(next);
    if(!plan.fits) {
        if(!manual) {
            frames.clear();drops.clear();visibleLayout={};
            const wchar_t* detail=L"当前工作区放不下所有容器。布局已保留，空间足够时会自动恢复。";
            if(retry>=2 && trayReady && !warnedAboutSpace){
                auto note=tray;note.uFlags=NIF_INFO;
                wcscpy_s(note.szInfoTitle,L"桌面空间不足");wcscpy_s(note.szInfo,detail);
                warnedAboutSpace=Shell_NotifyIconW(NIM_MODIFY,&note)!=FALSE;
            }
            throw Error{detail};
        }
        throw Error{L"当前工作区放不下所有分组。可调整每行数量、分组成员或显示器后再应用。"};
    }
    DWORD flags{}; check(d.view->GetCurrentFolderFlags(&flags),L"读取桌面排列选项失败");
    bool disable=(flags&store::gridFlags) && !plan.moves.empty();
    if(disable && !manual) throw Error{L"系统桌面排列选项已改变，点击「应用布局设置」重新启用定位。"};
    if(disable && MessageBoxW(mainWindow,L"固定分组需要关闭桌面的自动排列和网格对齐。继续应用？撤销上次整理可还原这些选项。",
        L"桌面排列选项",MB_YESNO|MB_ICONQUESTION)!=IDYES) return false;
    next.active=true;
    if(manual) store::backup(d,flags);
    if(disable) check(d.view->SetCurrentFolderFlags(store::gridFlags,0),L"关闭桌面自动排列失败");
    bool attemptedMove=false;
    try {
        attemptedMove=true;
        bool moved=d.move(plan.moves);
        frames.update(d,next,plan);
        drops.update(d,plan);
        if(positioned)*positioned=moved;
        if(manual) store::save(next);
    } catch(...) {
        if(attemptedMove && manual) {
            for(auto& m:plan.moves){m.to=d.icons[m.index].current;d.icons[m.index].current={INT_MIN,INT_MIN};}
            try{d.move(plan.moves);}catch(...){}
        }
        if(disable) d.view->SetCurrentFolderFlags(store::gridFlags,flags&store::gridFlags);
        drops.clear();frames.clear();visibleLayout={};schedule();throw;
    }
    if(manual)committed=next;
    if(useDraft){draft=next;dirty=false;}
    auto keys=selected();
    for(auto m:plan.moves) d.icons[m.index].current=m.to;
    desktop=std::move(d);
    looseCells.clear();
    for(auto& icon:desktop.icons)if(!desktop.groupOf(icon,next))
        looseCells.push_back({icon.current.x-desktop.imageInset,icon.current.y,desktop.cell.x,desktop.cell.y});
    visibleLayout=std::move(plan);
    if(IsWindowVisible(mainWindow)) populate(groupId(),keys);
    if(!dirty)showFixedCounts();
    buttons(); retry=0;warnedAboutSpace=false;
    return true;
}
bool readDrop(IDataObject* data,vector<wstring>& keys,std::map<int,int>& members) {
    if(!data || !committed.active || !IsWindowEnabled(mainWindow))return false;
    ComPtr<IShellItemArray> items;
    if(FAILED(SHCreateShellItemArrayFromDataObject(data,IID_PPV_ARGS(&items))))return false;
    DWORD count=0;
    if(FAILED(items->GetCount(&count)) || !count || count>desktop.icons.size())return false;
    std::set<wstring> seen;
    for(DWORD i=0;i<count;++i) {
        ComPtr<IShellItem> item; PWSTR path=nullptr;
        if(FAILED(items->GetItemAt(i,&item)) || FAILED(item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING,&path)))return false;
        wstring key(path);CoTaskMemFree(path);
        auto icon=std::find_if(desktop.icons.begin(),desktop.icons.end(),[&](auto& v){
            return CompareStringOrdinal(key.c_str(),-1,v.key.c_str(),-1,TRUE)==CSTR_EQUAL;
        });
        if(icon==desktop.icons.end())return false;
        if(seen.insert(icon->key).second){keys.push_back(icon->key);++members[desktop.groupOf(*icon,committed)];}
    }
    return !keys.empty();
}
void previewDrop(int group,int slot) {
    try{frames.update(desktop,committed,visibleLayout,group,slot);}catch(const Error& e){status(e.message);}
}
void writeContainer(const layout::Group& value) {
    Settings next=committed;
    auto old=std::find_if(next.groups.begin(),next.groups.end(),[&](const auto& g){return g.id==value.id;});
    if(old==next.groups.end())return;
    auto before=*old;*old=value;
    if(!arrange(std::move(next),true,false))return;
    auto pending=groupBy(value.id);
    if(pending!=draft.groups.end()){
        auto merge=[&](auto member){if(before.*member!=value.*member)(*pending).*member=value.*member;};
        using G=layout::Group;
        merge(&G::x);merge(&G::y);merge(&G::monitor);merge(&G::name);merge(&G::rows);merge(&G::columns);
        merge(&G::explicitGrid);merge(&G::border);merge(&G::background);merge(&G::transparency);merge(&G::borderWidth);
    }
    populate(value.id,selected());
}
void positionContainer(int id,POINT p,POINT cursor,bool finish,bool resizing) {
    if(busy)return;
    auto layout=visibleLayout;
    auto f=std::find_if(layout.frames.begin(),layout.frames.end(),[&](auto& v){return v.group==id;});
    if(f==layout.frames.end())return;
    if(resizing){
        auto cfg=committed;
        auto& g=*std::find_if(cfg.groups.begin(),cfg.groups.end(),[&](auto& v){return v.id==id;});
        UINT dpi=GetDpiForWindow(desktop.window);
        int w=f->rect.w+p.x-f->rect.x-2*MulDiv(8,dpi,96);
        int h=f->rect.h+p.y-f->rect.y-MulDiv(28,dpi,96)-MulDiv(8,dpi,96);
        g.columns=std::clamp((w+desktop.cell.x/2)/desktop.cell.x,1,32);
        g.rows=std::clamp((h+desktop.cell.y/2)/desktop.cell.y,1,32);g.explicitGrid=true;
        busy=true;
        try{
            if(finish)writeContainer(g);
            else{auto trial=desktop.plan(cfg);if(trial.fits)frames.update(desktop,cfg,trial);}
        }catch(const Error& e){status(e.message);previewDrop(-1,-1);}
        busy=false;return;
    }
    auto screen=std::find_if(desktop.screens.begin(),desktop.screens.end(),[&](auto& s){
        return layout::intersects(s.area,{cursor.x,cursor.y,1,1});});
    if(screen==desktop.screens.end()){if(finish)previewDrop(-1,-1);return;}
    auto a=screen->area;
    f->rect.x=std::clamp<int>(p.x,a.x,a.x+std::max(0,a.w-f->rect.w));
    f->rect.y=std::clamp<int>(p.y,a.y,a.y+std::max(0,a.h-f->rect.h));
    layout::Snap alignment{f->rect,{},{}};
    if(!(GetKeyState(VK_SHIFT)&0x8000)){
        auto dpi=GetDpiForWindow(desktop.window);
        alignment=layout::snap(f->rect,id,a,visibleLayout.frames,MulDiv(10,dpi,96),MulDiv(8,dpi,96),looseCells);
        f->rect=alignment.rect;
    }
    busy=true;
    try {
        if(!finish)frames.update(desktop,committed,layout,-1,-1,&alignment,a);
        else for(auto g:committed.groups)if(g.id==id) {
            g.monitor=screen->id;g.x=layout::fraction(f->rect.x-a.x,a.w);g.y=layout::fraction(f->rect.y-a.y,a.h);
            writeContainer(g);break;
        }
    }catch(const Error& e){status(e.message);previewDrop(-1,-1);}
    busy=false;
}
void queuePosition(int id,POINT p,POINT cursor,bool finish,bool resizing) {
    if(id<0){pendingPosition={};KillTimer(mainWindow,positionTimer);return;}
    if(pendingPosition.id<0)SetTimer(mainWindow,positionTimer,16,nullptr);
    pendingPosition={id,p,cursor,finish,resizing};
}
void editDesktopContainer(int id) {
    if(busy)return;
    busy=true;
    try {
        for(auto g:committed.groups)if(g.id==id){
            Editor e{};e.value=g;if(e.edit(mainWindow,desktop))writeContainer(e.value);break;
        }
    }catch(const Error& e){status(e.message);}
    busy=false;
}
bool acceptDrop(int group,int slot,const vector<wstring>& keys) {
    if(busy || !committed.active || keys.empty() || slot<0)return false;
    Settings next=committed;
    auto findGroup=[&](Settings& s){return std::find_if(s.groups.begin(),s.groups.end(),[&](auto& g){return g.id==group;});};
    auto target=findGroup(next);
    if(target==next.groups.end() || findGroup(draft)==draft.groups.end())return false;
    std::set<wstring> incoming(keys.begin(),keys.end());
    auto order=desktop.droppedOrder(committed,*target,slot,keys);
    auto assign=[&](Settings& s) {
        for(auto& g:s.groups){
            if(g.id==group)g.order=order;
            else g.order.erase(std::remove_if(g.order.begin(),g.order.end(),[&](auto& k){return incoming.count(k)!=0;}),g.order.end());
        }
        for(auto& k:keys)s.assigned[k]=group;
    };
    assign(next);
    busy=true;
    try {
        bool ok=arrange(std::move(next),true,false);
        if(ok){assign(draft);populate(group,keys);}
        busy=false;return ok;
    } catch(const Error& e) {
        busy=false;status(e.message);
        if(trayReady){auto note=tray;note.uFlags=NIF_INFO;wcscpy_s(note.szInfoTitle,L"图标未加入容器");
            wcsncpy_s(note.szInfo,e.message.c_str(),_TRUNCATE);Shell_NotifyIconW(NIM_MODIFY,&note);}
        return false;
    } catch(...){busy=false;throw;}
}
bool queueDrop(int group,int slot,const vector<wstring>& keys) {
    if(pendingDrop.group!=-1 || !committed.active || group<0 || keys.empty())return false;
    pendingDrop={group,slot,keys};
    if(PostMessageW(mainWindow,acceptMessage,0,0))return true;
    pendingDrop={};return false;
}
void queuePreview(int group,int slot) {
    hoverGroup=group;hoverSlot=slot;PostMessageW(mainWindow,previewMessage,0,0);
}
void pause() {
    Settings next=committed; next.active=false; store::save(next);
    committed=next; draft.active=false;
    KillTimer(mainWindow,settle); KillTimer(mainWindow,recheck);
    drops.clear();frames.clear();visibleLayout={};buttons();status(L"已暂停固定，图标保留在当前位置。");
}
HICON appIcon(int pixels) {
    auto& icon=appIcons[pixels];
    if(!icon)icon=static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_ICON),IMAGE_ICON,pixels,pixels,0));
    return icon;
}
void windowIcons(HWND h) {
    auto dpi=GetDpiForWindow(h);
    SendMessageW(h,WM_SETICON,ICON_BIG,reinterpret_cast<LPARAM>(appIcon(GetSystemMetricsForDpi(SM_CXICON,dpi))));
    SendMessageW(h,WM_SETICON,ICON_SMALL,reinterpret_cast<LPARAM>(appIcon(GetSystemMetricsForDpi(SM_CXSMICON,dpi))));
}
void addTray() {
    tray={}; tray.cbSize=sizeof(tray); tray.hWnd=mainWindow; tray.uID=1;
    tray.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP; tray.uCallbackMessage=trayEvent;
    tray.hIcon=appIcon(GetSystemMetricsForDpi(SM_CXSMICON,GetDpiForSystem()));
    wcscpy_s(tray.szTip,L"桌面分组 · 双击打开");
    trayReady=Shell_NotifyIconW(NIM_ADD,&tray)!=FALSE;
}
void show() {
    ShowWindow(mainWindow,SW_RESTORE); SetForegroundWindow(mainWindow);
    refresh();
}
void unifiedStyle() {
    Editor editor{};editor.styleOnly=true;
    auto current=groupBy(groupId());
    editor.value=current==draft.groups.end()?layout::Group{100,L"",L"",0,0,3}:*current;
    editor.value.name=L"样式预览";
    if(committed.commonStyle)committed.commonStyle->apply(editor.value);
    if(!editor.edit(mainWindow,desktop))return;
    auto style=Appearance::from(editor.value);
    Settings next=committed;next.styleAll(style);
    try {
        if(committed.active)frames.update(desktop,next,visibleLayout);
        store::save(next);
    }catch(...){if(committed.active)previewDrop(-1,-1);throw;}
    committed=std::move(next);draft.styleAll(style);
    populate(groupId(),selected());
    status(L"容器样式已统一。新建容器将使用此样式。");
}
void removeGroup(Settings& s,int id) {
    s.groups.erase(std::remove_if(s.groups.begin(),s.groups.end(),[&](const auto& g){return g.id==id;}),s.groups.end());
    for(auto& entry:s.assigned)if(entry.second==id)entry.second=0;
}
void deleteDesktopGroup(int id) {
    auto it=std::find_if(committed.groups.begin(),committed.groups.end(),[&](const auto& g){return g.id==id;});
    if(it==committed.groups.end())return;
    auto prompt=L"删除「"+it->name+L"」？里面的图标将保留在桌面。";
    if(MessageBoxW(mainWindow,prompt.c_str(),L"删除容器",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDYES)return;
    Settings next=committed;removeGroup(next,id);
    if(arrange(std::move(next),true,false)){removeGroup(draft,id);populate(-1,selected());}
}
INT_PTR CALLBACK optionsDialog(HWND h,UINT msg,WPARAM wp,LPARAM) {
    auto sync=[&]{
        CheckDlgButton(h,CLOSETRAY,integration.background()?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,DESKTOPMENU,integration.menu()?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(h,SIGNIN,integration.startup()?BST_CHECKED:BST_UNCHECKED);
    };
    try{
        if(msg==WM_INITDIALOG){sync();return TRUE;}
        if(msg==WM_COMMAND){
            int id=LOWORD(wp);
            if(id==IDOK || id==IDCANCEL){EndDialog(h,id);return TRUE;}
            bool enabled=IsDlgButtonChecked(h,id)==BST_CHECKED;
            switch(id){
            case SIGNIN:integration.startup(enabled);break;
            case CLOSETRAY:integration.background(enabled);break;
            case DESKTOPMENU:integration.menu(enabled);break;
            default:return FALSE;
            }
            sync();return TRUE;
        }
    }catch(const Error& e){MessageBoxW(h,e.message.c_str(),L"运行设置",MB_OK|MB_ICONERROR);try{sync();}catch(const Error&){}}
    return FALSE;
}
void startUpdateCheck() {
    if(updateCheck.valid())return;
    std::packaged_task<updates::Result()> task([]{
#ifdef DESKANCHOR_TESTING
        if(wcsstr(GetCommandLineW(),L"--simulate-old-version"))return updates::fetch({0,0,0});
#endif
        return updates::fetch();
    });
    auto result=task.get_future();
    if(!SetTimer(mainWindow,updateTimer,150,nullptr))throw Error{L"无法开始更新检查，请重试。"};
    try{std::thread(std::move(task)).detach();}
    catch(const std::system_error&){KillTimer(mainWindow,updateTimer);throw Error{L"无法开始更新检查，请重试。"};}
    updateCheck=std::move(result);
    status(L"正在检查 GitHub 上的最新正式版…");
}
bool confirmApply(bool beforeUpdate=false){
    auto next=draft;next.active=true;
    auto changes=layoutChanges(committed,next);
    if(!changes.total()){MessageBoxW(mainWindow,L"没有变更",L"应用布局设置",MB_OK|MB_ICONINFORMATION);return true;}
    auto text=changes.description();
    if(!committed.active)text+=L"\n桌面位置固定将启用。";
    text+=beforeUpdate?L"\n\n应用这些更改并继续更新？":L"\n\n现在应用到桌面？";
    if(MessageBoxW(mainWindow,text.c_str(),L"确认应用布局",MB_OKCANCEL|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDOK)return false;
    return arrange(std::move(next),true,true);
}
struct UpdateDownload {
    wstring version,target,error;
    updates::DownloadProgress progress;
    std::future<void> worker;
};
INT_PTR CALLBACK downloadDialog(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    auto job=reinterpret_cast<UpdateDownload*>(GetWindowLongPtrW(h,DWLP_USER));
    if(msg==WM_INITDIALOG){
        job=reinterpret_cast<UpdateDownload*>(lp);
        SetWindowLongPtrW(h,DWLP_USER,lp);
        SendDlgItemMessageW(h,DOWNLOADBAR,PBM_SETRANGE32,0,100);
        try{
            if(!SetTimer(h,1,100,nullptr))throw std::runtime_error("timer");
            job->worker=std::async(std::launch::async,[job]{updates::download(job->version,job->target,job->progress);});
        }catch(...){job->error=L"无法启动下载，请重试。";EndDialog(h,IDABORT);}
        return TRUE;
    }
    if(!job)return FALSE;
    if(msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==IDCANCEL)){
        job->progress.cancel=true;
        EnableWindow(GetDlgItem(h,IDCANCEL),FALSE);
        SetDlgItemTextW(h,DOWNLOADTEXT,L"正在取消下载…");return TRUE;
    }
    if(msg==WM_TIMER && wp==1 && job->worker.valid()){
        if(job->worker.wait_for(std::chrono::seconds(0))==std::future_status::ready){
            try{job->worker.get();}catch(const Error& e){job->error=e.message;}catch(...){job->error=L"下载更新失败，请重试。";}
            KillTimer(h,1);
            EndDialog(h,job->progress.cancel?IDCANCEL:job->error.empty()?IDOK:IDABORT);
        }else if(!job->progress.cancel){
            DWORD bytes=job->progress.bytes,total=job->progress.total;
            if(bytes){
                auto text=L"正在下载 "+job->version+L" · "+std::to_wstring(bytes/1024)+L" KB";
                if(total){text+=L" / "+std::to_wstring(total/1024)+L" KB";SendDlgItemMessageW(h,DOWNLOADBAR,PBM_SETPOS,100ull*bytes/total,0);}
                SetDlgItemTextW(h,DOWNLOADTEXT,text.c_str());
            }
        }
        return TRUE;
    }
    return FALSE;
}
void installUpdate(const wstring& version){
    if(dirty && !confirmApply(true))return;
    UpdateDownload job{version,store::path(L"DeskAnchor-update.msi")};
    auto choice=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_DOWNLOAD),mainWindow,downloadDialog,reinterpret_cast<LPARAM>(&job));
    if(choice==IDCANCEL){status(L"已取消更新。");return;}
    try{
        if(choice!=IDOK)throw Error{job.error.empty()?L"无法打开更新下载窗口。":job.error};
        updates::launchInstaller(job.target);
    }catch(const Error& e){status(e.message);MessageBoxW(mainWindow,e.message.c_str(),L"更新 DeskAnchor",MB_OK|MB_ICONWARNING);return;}
    DestroyWindow(mainWindow);
}
void presentUpdate(const updates::Result& result) {
    using updates::State;
    auto current=updates::label(updates::installed);
    wstring title,body,action;
    switch(result.state){
    case State::available:
        title=L"发现新版本 "+result.version;action=L"下载并安装";
        body=L"当前版本为 "+current+L"。下载并校验完成后，DeskAnchor 将退出并打开安装向导。";break;
    case State::releasePage:
        title=L"发现新版本 "+result.version;action=L"打开发行页";
        body=L"当前版本为 "+current+L"。暂时无法确认安装包，可前往该版本的 GitHub 发行页查看下载。";break;
    case State::current:
        title=L"已是最新版本";body=L"当前版本为 "+current+L"，与 GitHub 最新正式版一致。";break;
    case State::ahead:
        title=L"当前版本较新";body=L"当前版本为 "+current+L"，GitHub 最新正式版为 "+result.version+L"。";break;
    case State::noRelease:
        title=L"尚无正式版本";body=L"GitHub Releases 目前没有可用的正式版。";break;
    case State::error:
        title=L"未能完成更新检查";action=L"打开发行页";
        body=L"请检查网络后重试，也可在浏览器中查看 GitHub Releases。当前版本为 "+current+L"。";break;
    }
    status(title);
    if(!IsWindowVisible(mainWindow))return;
    TASKDIALOG_BUTTON button{100,action.c_str()};
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.hwndParent=mainWindow;dialog.dwFlags=TDF_POSITION_RELATIVE_TO_WINDOW|TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.pszWindowTitle=L"DeskAnchor · 检查更新";dialog.pszMainInstruction=title.c_str();dialog.pszContent=body.c_str();
    dialog.pszMainIcon=result.state==State::error?TD_WARNING_ICON:TD_INFORMATION_ICON;
    dialog.dwCommonButtons=action.empty()?TDCBF_OK_BUTTON:TDCBF_CANCEL_BUTTON;
    if(!action.empty()){dialog.pButtons=&button;dialog.cButtons=1;}
    int choice=0;
    if(FAILED(TaskDialogIndirect(&dialog,&choice,nullptr,nullptr))){
        auto prompt=title+L"\n\n"+body;
        if(!action.empty())prompt+=L"\n\n"+action+L"？";
        if(MessageBoxW(mainWindow,prompt.c_str(),dialog.pszWindowTitle,action.empty()?MB_OK:MB_YESNO)==IDYES)choice=button.nButtonID;
    }
    if(choice==button.nButtonID && result.state==State::available){installUpdate(result.version);return;}
    if(!action.empty() && choice==button.nButtonID &&
        reinterpret_cast<INT_PTR>(ShellExecuteW(mainWindow,L"open",result.url.c_str(),nullptr,nullptr,SW_SHOWNORMAL))<=32){
        MessageBoxW(mainWindow,(L"无法打开默认浏览器。请访问：\n"+result.url).c_str(),L"检查更新",MB_OK|MB_ICONWARNING);
    }
}
int menuChoice(int source,const POINT* rowPoint=nullptr) {
    HMENU menu=CreatePopupMenu();
    if(!menu)throw Error{L"无法打开操作菜单。"};
    auto add=[&](int id,const wchar_t* text,bool enabled=true){
        AppendMenuW(menu,MF_STRING|(enabled?MF_ENABLED:MF_GRAYED),id,text);
    };
    if(source==GROUPS){
        add(EDITGROUP,L"编辑容器…");add(DELGROUP,L"删除容器");
    }else if(source==ICONS){
        add(ASSIGN,L"加入所选容器",groupId()>0);add(EXCLUDE,L"移出容器");
        add(AUTORESET,L"跟随自动分类",draft.automatic);
    }else if(source==LAYOUTMENU){
        add(PAUSEFIX,L"暂停固定",committed.active);
        add(RESTORE,L"撤销整理",GetFileAttributesW(store::path(L"previous.bin").c_str())!=INVALID_FILE_ATTRIBUTES);
    }else{
        add(UNIFYSTYLE,L"统一样式…");add(RUNOPTIONS,L"运行设置…");
        AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
        add(CHECKUPDATE,updateCheck.valid()?L"正在检查更新…":L"检查更新…",!updateCheck.valid());
    }
    POINT at{};
    UINT align=TPM_LEFTALIGN|TPM_TOPALIGN;
    if(rowPoint)at=*rowPoint;
    else{
        RECT rect{};GetWindowRect(control(source),&rect);
        int gap=MulDiv(3,GetDpiForWindow(mainWindow),96);
        at={rect.right,source==LAYOUTMENU?rect.top-gap:rect.bottom+gap};
        align=TPM_RIGHTALIGN|(source==LAYOUTMENU?TPM_BOTTOMALIGN:TPM_TOPALIGN);
    }
    if(source==LAYOUTMENU){tipMenu=menu;SetTimer(mainWindow,menuTipTimer,90,nullptr);}
    auto item=TrackPopupMenu(menu,align|TPM_RETURNCMD|TPM_RIGHTBUTTON,at.x,at.y,0,mainWindow,nullptr);
    if(source==LAYOUTMENU){KillTimer(mainWindow,menuTipTimer);hideMenuTip(mainWindow);tipMenu=nullptr;}
    DestroyMenu(menu);return item;
}
int groupRowMenu(LPARAM pos) {
    HWND list=control(GROUPS);
    POINT at{GET_X_LPARAM(pos),GET_Y_LPARAM(pos)};
    bool keyboard=pos==-1;
    int row;
    RECT bounds{};
    if(keyboard){
        row=static_cast<int>(SendMessageW(list,LB_GETCURSEL,0,0));
        if(row==LB_ERR)return 0;
    }else{
        ScreenToClient(list,&at);
        auto hit=SendMessageW(list,LB_ITEMFROMPOINT,0,MAKELPARAM(at.x,at.y));
        if(HIWORD(hit))return 0;
        row=LOWORD(hit);
    }
    if(SendMessageW(list,LB_GETITEMDATA,row,0)<=0 ||
       SendMessageW(list,LB_GETITEMRECT,row,reinterpret_cast<LPARAM>(&bounds))==LB_ERR)return 0;
    if(keyboard)at={bounds.left,bounds.bottom};
    else if(!PtInRect(&bounds,at))return 0;
    ClientToScreen(list,&at);
    SetFocus(list);
    SendMessageW(list,LB_SETCURSEL,row,0);
    InvalidateRect(control(SIDEPREVIEW),nullptr,FALSE);
    return menuChoice(GROUPS,&at);
}
int iconRowMenu(LPARAM pos) {
    HWND list=control(ICONS);
    POINT at{GET_X_LPARAM(pos),GET_Y_LPARAM(pos)};
    int row=-1;
    if(at.x==-1 && at.y==-1){
        row=ListView_GetNextItem(list,-1,LVNI_FOCUSED);
        if(ListView_GetSelectedCount(list) && (row<0 || !ListView_GetItemState(list,row,LVIS_SELECTED)))
            row=ListView_GetNextItem(list,-1,LVNI_SELECTED);
        if(row<0)return 0;
        ListView_EnsureVisible(list,row,FALSE);
        RECT label{};if(!ListView_GetItemRect(list,row,&label,LVIR_LABEL))return 0;
        at={label.left,label.bottom};ClientToScreen(list,&at);
    }else{
        LVHITTESTINFO hit{};hit.pt=at;ScreenToClient(list,&hit.pt);
        row=ListView_SubItemHitTest(list,&hit);
        if(row<0)return 0;
    }
    SetFocus(list);
    if(!ListView_GetItemState(list,row,LVIS_SELECTED)){
        ListView_SetItemState(list,-1,0,LVIS_SELECTED);
        ListView_SetSelectionMark(list,row);
    }
    ListView_SetItemState(list,row,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    return menuChoice(ICONS,&at);
}
void command(int id,int event) {
    if(id==MOREMENU || id==LAYOUTMENU){id=menuChoice(id);if(!id)return;}
    auto keys=selected(); int group=groupId();
    switch(id) {
    case GROUPS: if(event==LBN_DBLCLK) editGroup(false); else buttons();
        InvalidateRect(control(SIDEPREVIEW),nullptr,FALSE);break;
    case NEWGROUP: editGroup(true); break;
    case IDOK: if(GetFocus()==control(GROUPS) && groupId()>0)editGroup(false);break;
    case EDITGROUP: editGroup(false); break;
    case UNIFYSTYLE:unifiedStyle();break;
    case RUNOPTIONS:DialogBoxW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_OPTIONS),mainWindow,optionsDialog);break;
    case CHECKUPDATE:startUpdateCheck();break;
    case REPOSITORY:{
        constexpr wchar_t repo[]=L"https://github.com/Xzillion/DeskAnchor";
        if(reinterpret_cast<INT_PTR>(ShellExecuteW(mainWindow,L"open",repo,nullptr,nullptr,SW_SHOWNORMAL))<=32)
            MessageBoxW(mainWindow,repo,L"无法打开 GitHub 仓库",MB_OK|MB_ICONINFORMATION);
        break;
    }
    case DELGROUP:
        if(group<=0)break;
        removeGroup(draft,group);
        changed(-1,keys); break;
    case AUTOMATIC:
        draft.automatic=IsDlgButtonChecked(mainWindow,AUTOMATIC)==BST_CHECKED;
        if(draft.automatic)for(auto rule:defaults().groups)if(groupBy(rule.id)==draft.groups.end()){
            if(draft.commonStyle)draft.commonStyle->apply(rule);
            draft.groups.push_back(std::move(rule));
        }
        changed(group,keys);break;
    case ASSIGN: case EXCLUDE: case AUTORESET:
        for(auto& key:keys) {
            if(id==AUTORESET) draft.assigned.erase(key);
            else if(id!=ASSIGN || group>0) draft.assigned[key]=id==ASSIGN?group:0;
        }
        changed(group,keys); break;
    case REFRESH: refresh(); break;
    case PAUSEFIX: pause(); break;
    case RESTORE: {
        auto d=Desktop::read(); store::restore(d); pause(); refresh(); status(L"已还原上次手动应用前的图标位置，固定已暂停。"); break;
    }
    case APPLY: confirmApply();break;
    case IDCANCEL: PostMessageW(mainWindow,WM_CLOSE,0,0); break;
    }
}
void header(DRAWITEMSTRUCT& di) {
    using namespace Gdiplus;
    float scale=GetDpiForWindow(mainWindow)/96.f;
    Graphics g(di.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.Clear(Color(255,246,248,252));
    float h=float(di.rcItem.bottom),top=(h-40*scale)/2;
    int side=static_cast<int>(std::lround(44*scale));
    auto dc=g.GetHDC();
    DrawIconEx(dc,static_cast<int>(18*scale),static_cast<int>(top-2*scale),appIcon(side),side,side,0,nullptr,DI_NORMAL);
    g.ReleaseHDC(dc);
    theme::label(g,L"桌面分组",{73*scale,0,230*scale,h},22*scale,theme::ink(),true);
}
void groupRow(DRAWITEMSTRUCT& d) {
    using namespace Gdiplus;
    Graphics g(d.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    RECT rc=d.rcItem;float s=GetDpiForWindow(mainWindow)/96.f,w=float(rc.right-rc.left),h=float(rc.bottom-rc.top);
    SolidBrush white(Color::White);g.FillRectangle(&white,float(rc.left),float(rc.top),w,h);
    auto group=groupBy(static_cast<int>(d.itemData));
    if(group==draft.groups.end() || d.itemID==UINT(-1))return;
    bool chosen=d.itemState&ODS_SELECTED;
    if(chosen)theme::tile(g,{rc.left+3.f,rc.top+2.f,w-6,h-4},5*s,Color(255,231,239,255));
    auto c=group->border;
    theme::tile(g,{rc.left+10*s,rc.top+(h-13*s)/2,13*s,13*s},4*s,Color(255,GetRValue(c),GetGValue(c),GetBValue(c)));
    theme::label(g,group->name.c_str(),{rc.left+31*s,float(rc.top),w-75*s,h},13*s,chosen?theme::blue():theme::ink(),chosen);
    int len=static_cast<int>(SendMessageW(d.hwndItem,LB_GETTEXTLEN,d.itemID,0));
    if(len>0){
        wstring row(len+1,L'\0');SendMessageW(d.hwndItem,LB_GETTEXT,d.itemID,reinterpret_cast<LPARAM>(row.data()));
        auto pos=row.rfind(L'(');if(pos!=wstring::npos){
            auto count=row.substr(pos+1,row.find(L')',pos)-pos-1);
            theme::label(g,count.c_str(),{rc.right-38*s,float(rc.top),27*s,h},12*s,theme::muted(),false,StringAlignmentFar);
        }
    }
}
INT_PTR CALLBACK dialog(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
    try {
        if(msg==WM_INITDIALOG) {
            mainWindow=h; addTray();drops.bind(h,readDrop,queueDrop,queuePreview,queuePosition,editDesktopContainer);

            for(int id:{NEWGROUP,MOREMENU,REPOSITORY,REFRESH,APPLY,LAYOUTMENU})SetWindowSubclass(control(id),theme::trackHover,1,0);
            HWND tips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
                CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,h,nullptr,GetModuleHandleW(nullptr),nullptr);
            if(tips){
                TOOLINFOW tool{sizeof(tool)};tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tool.hwnd=h;
                tool.uId=reinterpret_cast<UINT_PTR>(control(MOREMENU));tool.lpszText=const_cast<wchar_t*>(L"设置");
                SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
                tool.uId=reinterpret_cast<UINT_PTR>(control(REFRESH));tool.lpszText=const_cast<wchar_t*>(L"刷新桌面图标");
                SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
                tool.uId=reinterpret_cast<UINT_PTR>(control(NEWGROUP));tool.lpszText=const_cast<wchar_t*>(L"新建容器");
                SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
                tool.uId=reinterpret_cast<UINT_PTR>(control(REPOSITORY));tool.lpszText=const_cast<wchar_t*>(L"在 GitHub 上查看项目");
                SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
                tool.uId=reinterpret_cast<UINT_PTR>(control(LAYOUTMENU));tool.lpszText=const_cast<wchar_t*>(L"布局操作");
                SendMessageW(tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
                SendMessageW(tips,TTM_SETMAXTIPWIDTH,0,MulDiv(280,GetDpiForWindow(h),96));
            }
            menuTips=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE|WS_EX_TRANSPARENT,TOOLTIPS_CLASSW,nullptr,
                WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,h,nullptr,GetModuleHandleW(nullptr),nullptr);
            for(int id:{PAUSEFIX,RESTORE}){
                auto item=layoutMenuTool(h,id);SendMessageW(menuTips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&item));
            }
            SendMessageW(menuTips,TTM_SETMAXTIPWIDTH,0,MulDiv(280,GetDpiForWindow(h),96));
            layoutSectionHeadings();
            layoutVersionLink();
            windowIcons(h);
            auto list=control(ICONS);
            ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER|LVS_EX_LABELTIP);
            SetWindowTheme(list,L"Explorer",nullptr);
            ListView_SetTextColor(list,RGB(35,48,72));ListView_SetBkColor(list,RGB(255,255,255));
            RECT r{}; GetClientRect(list,&r);
            const wchar_t* names[]={L"名称",L"所属分组"};
            for(int i=0;i<2;++i){LVCOLUMNW col{}; col.mask=LVCF_TEXT|LVCF_WIDTH; col.pszText=const_cast<wchar_t*>(names[i]);
                col.cx=MulDiv(r.right,i?35:61,100); ListView_InsertColumn(list,i,&col);}
            SHChangeNotifyEntry entries[3]{}; int n=0;
            for(auto folder:{CSIDL_DESKTOP,CSIDL_DESKTOPDIRECTORY,CSIDL_COMMON_DESKTOPDIRECTORY}) {
                PIDLIST_ABSOLUTE pidl{};
                if(SUCCEEDED(SHGetSpecialFolderLocation(h,folder,&pidl))) entries[n++]={pidl,FALSE};
            }
            if(n) shellWatch=SHChangeNotifyRegister(h,SHCNRF_ShellLevel|SHCNRF_InterruptLevel|SHCNRF_NewDelivery,
                SHCNE_CREATE|SHCNE_DELETE|SHCNE_MKDIR|SHCNE_RMDIR|SHCNE_RENAMEITEM|SHCNE_RENAMEFOLDER|SHCNE_UPDATEDIR,shellEvent,n,entries);
            for(int i=0;i<n;++i) CoTaskMemFree(const_cast<ITEMIDLIST*>(entries[i].pidl));
            committed=defaults(); draft=committed;
            committed=store::load(); draft=committed;
            showFixedCounts();
            if(committed.active) schedule(300);
            refresh();
            return TRUE;
        }
        if(msg==launchMessage && launchMessage){
            if(wp==QUICKCREATE){
                quickRequests.push_back({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});SetTimer(h,quickTimer,30,nullptr);
            }else if(!busy)show();
            return TRUE;
        }
        if(msg==WM_TIMER && wp==menuTipTimer){
            RECT r{},first{};
            if(tipMenu && GetMenuItemRect(nullptr,tipMenu,GetMenuItemCount(tipMenu)-1,&r) && GetMenuItemRect(nullptr,tipMenu,0,&first)){
                POINT mouse{};GetCursorPos(&mouse);
                UINT item=PtInRect(&first,mouse)?PAUSEFIX:PtInRect(&r,mouse)?RESTORE:0;
                if(item!=tipCommand){hideMenuTip(h);tipCommand=item;tipSince=GetTickCount64();}
                if(!item || tipVisible || GetTickCount64()-tipSince<400)return TRUE;
                auto info=layoutMenuTool(h,tipCommand);
                MONITORINFO monitor{sizeof(monitor)};GetMonitorInfoW(MonitorFromRect(&r,MONITOR_DEFAULTTONEAREST),&monitor);
                int dpi=GetDpiForWindow(h),gap=MulDiv(6,dpi,96),w=MulDiv(300,dpi,96),height=MulDiv(68,dpi,96);
                int x=std::max(int(monitor.rcWork.left),int(r.right)-w);
                int y=r.bottom+gap+height<=monitor.rcWork.bottom?r.bottom+gap:first.top-height-gap;
                SendMessageW(menuTips,TTM_TRACKPOSITION,0,MAKELPARAM(x,y));
                SendMessageW(menuTips,TTM_TRACKACTIVATE,TRUE,reinterpret_cast<LPARAM>(&info));
                tipVisible=true;
            }
            return TRUE;
        }
        if(msg==WM_TIMER && wp==updateTimer){
            if(busy || !updateCheck.valid() || updateCheck.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return TRUE;
            KillTimer(h,updateTimer);
            updates::Result result;
            try{result=updateCheck.get();}catch(const std::exception&){}
            busy=true;try{presentUpdate(result);}catch(...){busy=false;throw;}busy=false;
            return TRUE;
        }
        if(msg==WM_TIMER && wp==quickTimer){
            if(busy || !IsWindowEnabled(h))return TRUE;
            if(quickRequests.empty()){KillTimer(h,quickTimer);return TRUE;}
            auto point=quickRequests.front();quickRequests.pop_front();
            if(quickRequests.empty())KillTimer(h,quickTimer);
            busy=true;
            try{editGroup(true,&point);}
            catch(const Error& e){MessageBoxW(h,e.message.c_str(),L"新建桌面容器",MB_OK|MB_ICONINFORMATION);}
            busy=false;return TRUE;
        }
        if(msg==DropSurface::menuMessage && !busy){
            if(wp==DropSurface::editAction)editDesktopContainer(static_cast<int>(lp));
            if(wp==DropSurface::deleteAction){busy=true;try{deleteDesktopGroup(static_cast<int>(lp));}catch(...){busy=false;throw;}busy=false;}
            return TRUE;
        }
        if(msg==WM_CTLCOLORDLG || msg==WM_CTLCOLORSTATIC){
            if(msg==WM_CTLCOLORSTATIC){SetBkMode(reinterpret_cast<HDC>(wp),TRANSPARENT);auto id=GetDlgCtrlID(reinterpret_cast<HWND>(lp));SetTextColor(reinterpret_cast<HDC>(wp),id==APPVERSIONLABEL?RGB(111,119,130):id==ICONSELECTION?RGB(92,107,128):RGB(48,63,85));}
            return reinterpret_cast<INT_PTR>(theme::canvas());
        }
        if(msg==WM_MEASUREITEM && wp==GROUPS) {
            reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight=MulDiv(32,GetDpiForWindow(h),96);return TRUE;
        }
        if(msg==WM_DRAWITEM){
            auto& di=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if(wp==HEADER)header(di);
            else if(wp==GROUPS)groupRow(di);
            else if(wp==SIDEPREVIEW){
                auto g=groupBy(groupId());
                if(g!=draft.groups.end())drawPreview(di,*g,true);
                else drawPreview(di,{100,L"新容器",L"",0,0,3},false);
            }else if(wp==GROUPPANEL){
                FillRect(di.hDC,&di.rcItem,GetSysColorBrush(COLOR_WINDOW));
                FrameRect(di.hDC,&di.rcItem,GetSysColorBrush(COLOR_3DLIGHT));
                if(SendMessageW(control(GROUPS),LB_GETCOUNT,0,0)==0){
                    Gdiplus::Graphics g(di.hDC);g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
                    theme::label(g,L"没有容器",{0,0,float(di.rcItem.right),float(di.rcItem.bottom)},
                        12.f*GetDpiForWindow(h)/96.f,Gdiplus::Color(255,111,119,130),false,Gdiplus::StringAlignmentCenter);
                }
            }else if(wp==REPOSITORY || wp==MOREMENU || wp==REFRESH || wp==NEWGROUP){
                int icon=wp==REPOSITORY?ID_GITHUB_ICON:wp==MOREMENU?ID_GEAR_ICON:wp==NEWGROUP?ID_PLUS_ICON:ID_SYNC_ICON;
                theme::iconButton(di,icon,wp==REPOSITORY?15:wp==MOREMENU?24:22);
            }
            else if(wp==APPLY || wp==LAYOUTMENU)theme::layoutButton(di,control(wp==APPLY?LAYOUTMENU:APPLY),wp==LAYOUTMENU);
            else if(di.CtlType==ODT_BUTTON)theme::button(di,false);
            else return FALSE;
            return TRUE;
        }
        if(msg==shellEvent) {
            PIDLIST_ABSOLUTE* changedItems=nullptr; LONG event=0;
            HANDLE lock=SHChangeNotification_Lock(reinterpret_cast<HANDLE>(wp),static_cast<DWORD>(lp),&changedItems,&event);
            if(lock) SHChangeNotification_Unlock(lock);
            schedule(); return TRUE;
        }
        if(msg==taskbarMessage) {addTray(); retry=0; schedule(1300); return TRUE;}
        if(msg==desktopMoved) {schedule(); return TRUE;}
        if(msg==previewMessage){if(committed.active && !busy)previewDrop(hoverGroup,hoverSlot);return TRUE;}
        if(msg==acceptMessage || (msg==WM_TIMER && wp==commitTimer)){
            if(busy){SetTimer(h,commitTimer,40,nullptr);return TRUE;}
            KillTimer(h,commitTimer);
            auto request=std::move(pendingDrop);pendingDrop={};
            acceptDrop(request.group,request.slot,request.keys);return TRUE;
        }
        if(msg==DropSurface::armMessage){
            if(committed.active && !busy && (GetAsyncKeyState(VK_LBUTTON)&0x8000))drops.arm();
            return TRUE;
        }
        if(msg==WM_TIMER && wp==DropSurface::releaseTimer){drops.release();return TRUE;}
        if(msg==WM_TIMER && wp==positionTimer) {
            if(busy)return TRUE;
            KillTimer(h,positionTimer);auto position=pendingPosition;pendingPosition={};
            if(committed.active && position.id>=0)positionContainer(position.id,position.origin,position.cursor,position.finish,position.resizing);
            return TRUE;
        }
        if(msg==WM_DISPLAYCHANGE || msg==WM_SETTINGCHANGE || msg==WM_DPICHANGED) {
            if(msg==WM_DPICHANGED){windowIcons(h);PostMessageW(h,layoutPanelMessage,0,0);}
            retry=0; schedule(700);
            if(committed.active){displayChecks=3;SetTimer(h,recheck,2400,nullptr);}
            return FALSE;
        }
        if(msg==WM_TIMER && (wp==settle || wp==recheck)) {
            KillTimer(h,wp);
            if(!committed.active) return TRUE;
            if(busy || drops.dragging()) {SetTimer(h,wp,550,nullptr);return TRUE;}
            busy=true;
            try{
                bool moved=false;
                arrange(committed,false,false,&moved);
                if(wp==recheck && moved && --displayChecks>0)SetTimer(h,recheck,700,nullptr);
            }catch(const Error& e){status(e.message);if(++retry<=3) schedule(1200*retry);}
            busy=false; return TRUE;
        }
        if(msg==layoutPanelMessage){layoutGroupPanel();layoutSectionHeadings();layoutVersionLink();return TRUE;}
        if(msg==WM_CONTEXTMENU && (reinterpret_cast<HWND>(wp)==control(ICONS) || reinterpret_cast<HWND>(wp)==control(GROUPS))){
            if(!busy){
                busy=true;
                try{
                    int choice=reinterpret_cast<HWND>(wp)==control(GROUPS)?groupRowMenu(lp):iconRowMenu(lp);
                    if(choice)command(choice,0);
                }catch(...){busy=false;throw;}
                busy=false;
            }
            return TRUE;
        }
        if(msg==WM_COMMAND && LOWORD(wp)!=EXITAPP && !busy) {
            busy=true; try{command(LOWORD(wp),HIWORD(wp));}catch(...){busy=false;throw;} busy=false; return TRUE;
        }
        if(msg==WM_NOTIFY && reinterpret_cast<NMHDR*>(lp)->idFrom==ICONS && reinterpret_cast<NMHDR*>(lp)->code==LVN_ITEMCHANGED){buttons(); return FALSE;}
        if(msg==WM_SIZE && wp==SIZE_MINIMIZED && trayReady){ShowWindow(h,SW_HIDE);return TRUE;}
        if(msg==trayEvent) {
            if(lp==WM_LBUTTONDBLCLK) show();
            if(lp==WM_RBUTTONUP) {
                HMENU menu=CreatePopupMenu();AppendMenuW(menu,MF_STRING,3,L"新建桌面容器");AppendMenuW(menu,MF_STRING,1,L"打开桌面分组"); AppendMenuW(menu,MF_STRING,2,L"退出");
                POINT p{}; GetCursorPos(&p); SetForegroundWindow(h);
                auto choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,h,nullptr);
                DestroyMenu(menu); if(choice==1) show(); else if(choice==2) PostMessageW(h,WM_COMMAND,EXITAPP,0);
                else if(choice==3) PostMessageW(h,WM_COMMAND,NEWGROUP,0);
            }
            return TRUE;
        }
        if(msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(wp)==EXITAPP && !busy)) {
            if(msg==WM_CLOSE && trayReady && integration.background()){ShowWindow(h,SW_HIDE);return TRUE;}
            if(dirty && MessageBoxW(h,L"放弃尚未应用的分组更改并退出？",L"桌面分组",MB_YESNO|MB_ICONQUESTION)!=IDYES) return TRUE;
            DestroyWindow(h); return TRUE;
        }
        if(msg==WM_DESTROY) {
            if(sectionFont){DeleteObject(sectionFont);sectionFont=nullptr;}
            if(shellWatch) SHChangeNotifyDeregister(shellWatch);
            if(moveHook) UnhookWinEvent(moveHook); if(dragHook) UnhookWinEvent(dragHook);
            Shell_NotifyIconW(NIM_DELETE,&tray);drops.clear();frames.clear();desktop=Desktop{};PostQuitMessage(0);return TRUE;
        }
    } catch(const Error& e){status(e.message); if(msg==WM_COMMAND) MessageBoxW(h,e.message.c_str(),L"桌面分组",MB_OK|MB_ICONINFORMATION);}
    return FALSE;
}
}
HWND createControlWindow(HINSTANCE instance) {
    INITCOMMONCONTROLSEX ic{sizeof(ic),ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES|ICC_STANDARD_CLASSES|ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&ic);
    WNDCLASSW wc{}; wc.lpfnWndProc=Frames::proc; wc.hInstance=instance; wc.lpszClassName=L"DeskAnchor.Frame";
    RegisterClassW(&wc);
    static HBRUSH guideBrush=CreateSolidBrush(RGB(100,192,255));
    wc.lpszClassName=L"DeskAnchor.Guide";wc.hbrBackground=guideBrush;RegisterClassW(&wc);
    wc.lpfnWndProc=DropSurface::proc;wc.style=CS_DBLCLKS;wc.lpszClassName=L"DeskAnchor.Drop";wc.hbrBackground=GetSysColorBrush(COLOR_WINDOW);
    RegisterClassW(&wc);taskbarMessage=RegisterWindowMessageW(L"TaskbarCreated");
    launchMessage=RegisterWindowMessageW(L"DeskAnchor.Activate.3");
    return CreateDialogParamW(instance,MAKEINTRESOURCEW(ID_MAIN),nullptr,dialog,0);
}
#ifdef DESKANCHOR_TESTING
void useTestIntegration(HKEY root,const wstring& startup){integration={root,startup};}
#endif
int runDeskAnchor(HINSTANCE instance,const wstring& suffix) {
    int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    bool hidden=false,quick=false,uninstall=false,migrate=false;
    for(int i=1;argv && i<argc;++i){
        hidden|=!wcscmp(argv[i],L"--tray");quick|=!wcscmp(argv[i],L"--new-container");
        uninstall|=!wcscmp(argv[i],L"--remove-integration");
        migrate|=!wcscmp(argv[i],L"--migrate-integration");
    }
    LocalFree(argv);
    if(uninstall || migrate){
        if(FAILED(OleInitialize(nullptr)))return 1;
        int result=0;
        try{
            if(uninstall){
                if(integration.startup())integration.startup(false);
                if(integration.menu())integration.menu(false);
            }else integration.migrateInstalledEntries();
        }catch(const Error&){result=1;}
        OleUninitialize();return result;
    }
    POINT at{};GetCursorPos(&at);
    wstring property=L"DeskAnchor.Control.3"+suffix;
    wstring mutexName=L"Local\\DeskAnchor.Control.1"+suffix;
    HANDLE mutex=CreateMutexW(nullptr,FALSE,mutexName.c_str());
    if(!mutex)return 1;
    if(mutex && GetLastError()==ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);if(hidden && !quick)return 0;
        HWND h=nullptr;
        for(int n=0;n<100 && !h;++n){
            while((h=FindWindowExW(nullptr,h,L"#32770",L"桌面分组")) && !GetPropW(h,property.c_str())){}
            if(!h)Sleep(50);
        }
        if(!h){
            if(suffix.empty())MessageBoxW(nullptr,L"请先从托盘退出正在运行的旧版桌面分组，然后重新打开新版。",L"桌面分组",MB_OK);
            return 1;
        }
        DWORD pid{};GetWindowThreadProcessId(h,&pid);AllowSetForegroundWindow(pid);
        return PostMessageW(h,RegisterWindowMessageW(L"DeskAnchor.Activate.3"),quick?QUICKCREATE:0,MAKELPARAM(at.x,at.y))?0:1;
    }
    if(FAILED(OleInitialize(nullptr))) return 1;
    Gdiplus::GdiplusStartupInput input; ULONG_PTR gdip{};
    if(Gdiplus::GdiplusStartup(&gdip,&input,nullptr)!=Gdiplus::Ok) return 1;
    HWND h=createControlWindow(instance);
    if(h) {
        SetPropW(h,property.c_str(),reinterpret_cast<HANDLE>(1));
        ShowWindow(h,((hidden || quick) && trayReady)?SW_HIDE:SW_SHOW);
        if(quick)PostMessageW(h,launchMessage,QUICKCREATE,MAKELPARAM(at.x,at.y));
        MSG m;
        while(GetMessageW(&m,nullptr,0,0)>0){
            theme::observeInput(m);
            if(!IsDialogMessageW(h,&m)){TranslateMessage(&m);DispatchMessageW(&m);}
        }
    }
    desktop=Desktop{};for(auto& entry:appIcons)DestroyIcon(entry.second);appIcons.clear();
    Gdiplus::GdiplusShutdown(gdip); OleUninitialize(); if(mutex) CloseHandle(mutex);
    return h?0:1;
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    return runDeskAnchor(instance,L"");
}
