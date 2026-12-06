#pragma once
#include "desktop.hpp"
#include <set>
#include <windowsx.h>

// The narrow foreground windows receive OLE drops. The Shell continues to own
// the actual icons. Holes over occupied cells leave their normal mouse input intact.
class DropSurface final : public IDropTarget {
    struct Zone { HWND window{}; layout::Frame frame{}; };
    vector<Zone> zones;
    HWND view{},owner{};
    HHOOK mouse{};
    layout::Point cell{};
    int pad{},title{},hotGroup=-1,hotSlot=-1;
    bool pressed{},expanded{};
    POINT start{};
    HWND movingWindow{};
    int movingGroup=-1;
    POINT grip{};
    bool shifted{},resizing{};
    LONG refs=1;
    vector<wstring> keys;
    std::map<int,int> draggedMembers;
    ULONGLONG releasedSince=0;
    inline static DropSurface* active{};
    bool (*resolve)(IDataObject*,vector<wstring>&,std::map<int,int>&){};
    bool (*accept)(int,int,const vector<wstring>&){};
    void (*highlight)(int,int){};
    void (*moveContainer)(int,POINT,POINT,bool,bool){};
    void (*editContainer)(int){};
    static LRESULT CALLBACK mouseEvent(int code,WPARAM message,LPARAM data) {
        auto* self=active;
        if(code==HC_ACTION && self) {
            POINT p=reinterpret_cast<MSLLHOOKSTRUCT*>(data)->pt;
            if(message==WM_LBUTTONDOWN) {
                self->pressed=WindowFromPoint(p)==self->view;
                self->start=p;
            } else if(message==WM_MOUSEMOVE && self->pressed &&
                      (std::abs(p.x-self->start.x)>=GetSystemMetrics(SM_CXDRAG) ||
                       std::abs(p.y-self->start.y)>=GetSystemMetrics(SM_CYDRAG))) {
                self->pressed=false;
                PostMessageW(self->owner,armMessage,0,0);
            } else if(message==WM_LBUTTONUP) self->pressed=false;
        }
        return CallNextHookEx(nullptr,code,message,data);
    }
    void shape(Zone& z) {
        auto& f=z.frame;
        HRGN r=CreateRectRgn(0,0,f.rect.w,f.rect.h);
        if(!expanded && f.members) {
            int rows=f.members/f.columns, last=f.members%f.columns;
            auto hole=[&](int y,int cols,int count) {
                if(!cols || !count) return;
                HRGN occupied=CreateRectRgn(pad,title+y*cell.y,pad+cols*cell.x,title+(y+count)*cell.y);
                CombineRgn(r,r,occupied,RGN_DIFF);DeleteObject(occupied);
            };
            hole(0,f.columns,rows);hole(rows,last,1);
            HRGN corner=CreateRectRgn(f.rect.w-2*pad,f.rect.h-2*pad,f.rect.w,f.rect.h);
            CombineRgn(r,r,corner,RGN_OR);DeleteObject(corner);
        }
        if(!SetWindowRgn(z.window,r,TRUE)) DeleteObject(r);
    }
    void mark(int id,int slot) {
        if(hotGroup==id && hotSlot==slot) return;
        hotGroup=id;hotSlot=slot;
#ifdef DESKANCHOR_TESTING
        for(auto& z:zones){
            if(z.frame.group==id)SetPropW(z.window,L"DeskAnchor.DragOver",reinterpret_cast<HANDLE>(1));
            else RemovePropW(z.window,L"DeskAnchor.DragOver");
        }
#endif
        if(highlight) highlight(id,slot);
    }
    void over(POINTL pt,DWORD* effect) {
        DWORD allowed=*effect; *effect=DROPEFFECT_NONE;
        POINT p{pt.x,pt.y};ScreenToClient(view,&p);
        if(!keys.empty() && (allowed&(DROPEFFECT_LINK|DROPEFFECT_COPY))) for(auto& z:zones) {
            auto& f=z.frame;
            if(!layout::intersects(f.rect,{p.x,p.y,1,1})) continue;
            int slot=layout::slotAt(f,{p.x,p.y},cell,pad,title);
            mark(f.group,std::min(slot,std::max(0,f.members-draggedMembers[f.group])));
            // This is a logical link. The source must never delete a file.
            if(allowed&DROPEFFECT_LINK) *effect=DROPEFFECT_LINK;
            else if(allowed&DROPEFFECT_COPY) *effect=DROPEFFECT_COPY;
            return;
        }
        mark(-1,-1);
    }
    void close(Zone& z) {
        if(IsWindow(z.window)){RevokeDragDrop(z.window);DestroyWindow(z.window);}
    }
    void finishDrag() {
        keys.clear();
        if(expanded){
            KillTimer(owner,releaseTimer);
            expanded=false;
            for(auto& z:zones)shape(z);
        }
        mark(-1,-1);
    }
public:
    static constexpr UINT armMessage=WM_APP+10;
    static constexpr UINT menuMessage=WM_APP+18;
    static constexpr UINT editAction=1,deleteAction=2;
    static constexpr UINT releaseTimer=14;
    void bind(HWND h,decltype(resolve) read,decltype(accept) drop,decltype(highlight) preview,
              decltype(moveContainer) move,decltype(editContainer) edit) {
        owner=h;resolve=read;accept=drop;highlight=preview;moveContainer=move;editContainer=edit;
    }
    static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
        auto* s=active;
        if(!s)return DefWindowProcW(h,msg,wp,lp);
        auto z=std::find_if(s->zones.begin(),s->zones.end(),[&](auto& v){return v.window==h;});
        if(z==s->zones.end())return DefWindowProcW(h,msg,wp,lp);
        auto corner=[&](int x,int y){return x>=z->frame.rect.w-2*s->pad && y>=z->frame.rect.h-2*s->pad;};
        if(msg==WM_CONTEXTMENU){
            POINT at{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};if(at.x==-1 && at.y==-1)GetCursorPos(&at);
            const int id=z->frame.group;
            HMENU menu=CreatePopupMenu();if(!menu)return 0;
            AppendMenuW(menu,MF_STRING,editAction,L"调整行列与外观…");
            AppendMenuW(menu,MF_SEPARATOR,0,nullptr);AppendMenuW(menu,MF_STRING,deleteAction,L"删除容器…");
            auto command=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,at.x,at.y,0,h,nullptr);
            DestroyMenu(menu);if(command)PostMessageW(s->owner,menuMessage,command,id);
            return 0;
        }
        if(msg==WM_SETCURSOR) {
            POINT pt{};GetCursorPos(&pt);ScreenToClient(h,&pt);
            SetCursor(LoadCursorW(nullptr,corner(pt.x,pt.y)?IDC_SIZENWSE:pt.y<s->title?IDC_SIZEALL:IDC_ARROW));return TRUE;
        }
        if((msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK) && (GET_Y_LPARAM(lp)<s->title || corner(GET_X_LPARAM(lp),GET_Y_LPARAM(lp)))) {
            if(msg==WM_LBUTTONDBLCLK){s->editContainer(z->frame.group);return 0;}
            s->movingGroup=z->frame.group;s->movingWindow=h;s->shifted=false;
            s->resizing=corner(GET_X_LPARAM(lp),GET_Y_LPARAM(lp));
            s->grip={GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            SetCapture(h);return 0;
        }
        if(s->movingWindow==h && (msg==WM_MOUSEMOVE || msg==WM_LBUTTONUP)) {
            POINT cursor{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};MapWindowPoints(h,s->view,&cursor,1);
            POINT p=cursor;
            p.x-=s->grip.x;p.y-=s->grip.y;
            if(std::abs(p.x-z->frame.rect.x)>=GetSystemMetrics(SM_CXDRAG) ||
               std::abs(p.y-z->frame.rect.y)>=GetSystemMetrics(SM_CYDRAG))s->shifted=true;
            bool finish=msg==WM_LBUTTONUP;
            int id=s->movingGroup;
            if(finish){s->movingWindow=nullptr;ReleaseCapture();}
            if(s->shifted)s->moveContainer(id,p,cursor,finish,s->resizing);
            return 0;
        }
        if(s->movingWindow==h && msg==WM_CAPTURECHANGED) {
            s->movingWindow=nullptr;s->moveContainer(-1,{},{},false,false);s->highlight(-1,-1);
        }
        return DefWindowProcW(h,msg,wp,lp);
    }
    void clear() {
        if(mouse){UnhookWindowsHookEx(mouse);mouse=nullptr;}
        active=nullptr;pressed=false;expanded=false;movingWindow=nullptr;releasedSince=0;
        if(owner) KillTimer(owner,releaseTimer);
        keys.clear();hotGroup=hotSlot=-1;
        for(auto& z:zones) close(z);
        zones.clear();view=nullptr;
    }
    bool dragging() const{return expanded || movingWindow;}
    void arm() {
        if(expanded || zones.empty()) return;
        expanded=true;
        releasedSince=0;
        for(auto& z:zones) shape(z);
        SetTimer(owner,releaseTimer,240,nullptr);
    }
    void release() {
        if(GetAsyncKeyState(VK_LBUTTON)&0x8000) {releasedSince=0;return;}
        // OLE may still be dispatching Drop across processes after button-up.
        if(!keys.empty()){
            if(!releasedSince)releasedSince=GetTickCount64();
            if(GetTickCount64()-releasedSince<3000)return;
        }
        finishDrag();
    }
    void update(const Desktop& d,const layout::Result& plan) {
        if(view!=d.window) clear();
        if(plan.frames.empty()){clear();return;}
        view=d.window;cell=d.cell;
        UINT dpi=GetDpiForWindow(view);
        pad=MulDiv(8,dpi,96);title=MulDiv(28,dpi,96);
        size_t index=0;
        for(auto& f:plan.frames) {
            if(index==zones.size()) zones.emplace_back();
            auto& z=zones[index++];
            bool created=!IsWindow(z.window);
            if(created) {
                z.window=CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE,L"DeskAnchor.Drop",L"",WS_CHILD,
                    0,0,1,1,view,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(!z.window) throw Error{L"创建桌面容器的拖放区域失败"};
                SetLayeredWindowAttributes(z.window,0,1,LWA_ALPHA);
                HRESULT hr=RegisterDragDrop(z.window,this);
                if(FAILED(hr)){close(z);z.window=nullptr;check(hr,L"注册桌面容器拖放失败");}
            }
            z.frame=f;shape(z);
            SetWindowPos(z.window,HWND_TOP,f.rect.x,f.rect.y,f.rect.w,f.rect.h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        }
        while(zones.size()>index){close(zones.back());zones.pop_back();}
        if(!mouse) {
            active=this;
            mouse=SetWindowsHookExW(WH_MOUSE_LL,mouseEvent,GetModuleHandleW(nullptr),0);
            if(!mouse) throw Error{L"无法启用桌面图标拖动检测"};
        }
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if(!out)return E_POINTER;
        *out=nullptr;
        if(id!=IID_IUnknown && id!=IID_IDropTarget)return E_NOINTERFACE;
        *out=static_cast<IDropTarget*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return InterlockedIncrement(&refs);}
    ULONG STDMETHODCALLTYPE Release() override{return InterlockedDecrement(&refs);}
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data,DWORD,POINTL p,DWORD* effect) override {
        try {
            keys.clear();draggedMembers.clear();
            if(!resolve(data,keys,draggedMembers)) keys.clear();
            if(!keys.empty()) arm();
            over(p,effect);return S_OK;
        } catch(...) {keys.clear();*effect=DROPEFFECT_NONE;return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD,POINTL p,DWORD* effect) override {
        try{over(p,effect);return S_OK;}catch(...){*effect=DROPEFFECT_NONE;return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        keys.clear();
        if(GetAsyncKeyState(VK_LBUTTON)&0x8000)mark(-1,-1);
        else finishDrag();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data,DWORD,POINTL p,DWORD* effect) override {
        try {
            if(keys.empty()){draggedMembers.clear();if(!resolve(data,keys,draggedMembers))keys.clear();}
            over(p,effect);
            int id=hotGroup,slot=hotSlot;auto incoming=std::move(keys);keys.clear();
            finishDrag();
            if(*effect && !accept(id,slot,incoming))*effect=DROPEFFECT_NONE;
            return S_OK;
        } catch(...) {finishDrag();*effect=DROPEFFECT_NONE;return E_FAIL;}
    }
};
