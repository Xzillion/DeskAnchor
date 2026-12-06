#pragma once
#include "desktop.hpp"
#include <gdiplus.h>
#include "theme.hpp"


class Frames {
    struct Layer { HWND hwnd; wstring signature; };
    vector<Layer> layers;
    HWND guides[2]{};
    static std::pair<HWND,HWND> host(HWND iconWindow) {
        HWND def=GetParent(iconWindow);
        wchar_t cls[64]{};
        GetClassNameW(iconWindow,cls,64);
        if(wcscmp(cls,L"SHELLDLL_DefView")==0) def=iconWindow;
        HWND top=GetAncestor(def,GA_ROOT);
        HWND prog=FindWindowW(L"Progman",nullptr);
        auto find=[&]() -> std::pair<HWND,HWND> {
            // Raised desktop: icons and wallpaper are siblings under Progman.
            if(GetParent(def)==prog && FindWindowExW(prog,nullptr,L"WorkerW",nullptr)) return {prog,def};
            // Classic desktop: a separate WorkerW immediately below the icon host.
            HWND worker=FindWindowExW(nullptr,top,L"WorkerW",nullptr);
            if(worker && !FindWindowExW(worker,nullptr,L"SHELLDLL_DefView",nullptr)) return {worker,HWND_TOP};
            return {};
        };
        auto pair=find();
        if(!pair.first && prog) {
            DWORD_PTR ignored{};
            SendMessageTimeoutW(prog,0x052C,0xD,0,SMTO_ABORTIFHUNG,500,&ignored);
            SendMessageTimeoutW(prog,0x052C,0xD,1,SMTO_ABORTIFHUNG,500,&ignored);
            pair=find();
            if(!pair.first) {
                SendMessageTimeoutW(prog,0x052C,0,0,SMTO_ABORTIFHUNG,500,&ignored);
                pair=find();
            }
        }
        if(!pair.first) throw Error{L"无法连接桌面背景层，请在资源管理器就绪后重试"};
        return pair;
    }
    static Gdiplus::Color color(int rgb,int alpha) {
        return Gdiplus::Color(static_cast<BYTE>(alpha),GetRValue(rgb),GetGValue(rgb),GetBValue(rgb));
    }
public:
    static void draw(Gdiplus::Bitmap& surface,layout::Rect r,const layout::Group& g,UINT dpi,
                     bool empty=false,const layout::Rect* slot=nullptr) {
        using namespace Gdiplus;
        Graphics ctx(&surface);
        REAL factor=dpi/96.f;
        ctx.Clear(Color(0,0,0,0));ctx.SetSmoothingMode(SmoothingModeAntiAlias);
        REAL stroke=g.borderWidth*factor;
        theme::tile(ctx,{stroke/2,stroke/2,r.w-stroke,r.h-stroke},12*factor,
            color(g.background,MulDiv(100-g.transparency,255,100)),color(g.border,g.borderWidth?255:0),stroke);
        ctx.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        Font font(L"Microsoft YaHei UI",14*factor,FontStyleBold,UnitPixel);
        StringFormat format;
        format.SetFormatFlags(StringFormatFlagsNoWrap);
        format.SetLineAlignment(StringAlignmentCenter);
        format.SetTrimming(StringTrimmingEllipsisCharacter);
        theme::gridGlyph(ctx,10*factor,9*factor,10*factor,Color(230,225,239,255));
        RectF label(26*factor,1*factor,std::max(10.f,r.w-52*factor),26*factor);
        SolidBrush shadow(Color(200,10,19,24)), ink(Color(255,255,255,255));
        label.X+=factor; label.Y+=factor;
        ctx.DrawString(g.name.c_str(),-1,&font,label,&format,&shadow);
        label.X-=factor; label.Y-=factor;
        ctx.DrawString(g.name.c_str(),-1,&font,label,&format,&ink);
        SolidBrush grip(Color(175,228,237,249));
        for(int k=0;k<6;++k) ctx.FillEllipse(&grip,r.w-(15-(k%2)*4)*factor,(9+(k/2)*4)*factor,2*factor,2*factor);
        Pen separator(Color(MulDiv(100-g.transparency,65,100),224,235,248),factor);
        ctx.DrawLine(&separator,8*factor,27*factor,r.w-8*factor,27*factor);
        Pen handle(Color(215,225,237,255),1.4f*factor);
        for(int i:{6,10})ctx.DrawLine(&handle,r.w-(i+4)*factor,r.h-5*factor,r.w-5*factor,r.h-(i+4)*factor);
        if(empty && !slot) {
            Font hint(L"Microsoft YaHei UI",13*factor,FontStyleRegular,UnitPixel);
            format.SetAlignment(StringAlignmentCenter);
            RectF body(10*factor,34*factor,r.w-20*factor,r.h-44*factor);
            GraphicsPath outline;theme::rounded(outline,body.X,body.Y,body.Width,body.Height,7*factor);
            Pen dashed(Color(125,216,231,255),factor);dashed.SetDashStyle(DashStyleDash);ctx.DrawPath(&dashed,&outline);
            ctx.DrawString(g.columns>1?L"＋  拖入桌面图标":L"＋ 拖入",-1,&hint,body,&format,&ink);
        }
        if(slot) {
            theme::tile(ctx,{slot->x+2.f,slot->y+2.f,slot->w-4.f,slot->h-4.f},7*factor,
                Color(95,90,168,252),Color(255,163,218,255),2*factor);
        }
        ctx.Flush(FlushIntentionSync);
    }
private:
    static void paint(HWND w,POINT screen,layout::Rect r,const layout::Group& g,UINT dpi,bool empty,const layout::Rect* slot) {
        BITMAPINFO bi{}; bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth=r.w; bi.bmiHeader.biHeight=-r.h;
        bi.bmiHeader.biPlanes=1; bi.bmiHeader.biBitCount=32; bi.bmiHeader.biCompression=BI_RGB;
        HDC dc=CreateCompatibleDC(nullptr); void* pixels=nullptr;
        HBITMAP dib=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&pixels,nullptr,0);
        if(!dc || !dib) {
            if(dc) DeleteDC(dc); if(dib) DeleteObject(dib);
            throw Error{L"创建分组绘图表面失败"};
        }
        HGDIOBJ old=SelectObject(dc,dib);
        bool ok=false;
        {
            using namespace Gdiplus;
            Bitmap surface(r.w,r.h,r.w*4,PixelFormat32bppPARGB,static_cast<BYTE*>(pixels));
            draw(surface,r,g,dpi,empty,slot);
            POINT zero{}; SIZE size{r.w,r.h}; BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
            ok=UpdateLayeredWindow(w,nullptr,&screen,&size,dc,&zero,0,&blend,ULW_ALPHA)!=FALSE;
        }
        SelectObject(dc,old); DeleteObject(dib); DeleteDC(dc);
        if(!ok) throw Error{L"绘制桌面分组失败"};
    }
public:
    ~Frames(){clear();}
    void clear() {
        for(auto& h:guides){if(IsWindow(h))DestroyWindow(h);h=nullptr;}
        for(auto& l:layers) if(IsWindow(l.hwnd)) DestroyWindow(l.hwnd);
        layers.clear();
    }
    void update(const Desktop& d,const Settings& s,const layout::Result& plan,int hotGroup=-1,int hotSlot=-1,
                const layout::Snap* snap=nullptr,layout::Rect area={}) {
        if(plan.frames.empty()) {clear(); return;}
        auto [parent,after]=host(d.window);
        UINT dpi=GetDpiForWindow(d.window);
        size_t index=0;
        for(auto& frame:plan.frames) {
            auto r=frame.rect;
            auto& g=*std::find_if(s.groups.begin(),s.groups.end(),[&](const auto& v){return v.id==frame.group;});
            POINT pt{r.x,r.y}; ClientToScreen(d.window,&pt);
            wstring signature;
            for(int v:{int(pt.x),int(pt.y),r.w,r.h,g.border,g.background,g.transparency,g.borderWidth,int(dpi)})
                signature+=std::to_wstring(v)+L"/";
            signature+=g.name;
            int hot=hotGroup==g.id?hotSlot:-1;
            signature+=L"|"+std::to_wstring(frame.members)+L"|"+std::to_wstring(hot);
            if(index==layers.size()) layers.push_back({});
            auto& layer=layers[index++];
            if(!IsWindow(layer.hwnd) || GetParent(layer.hwnd)!=parent) {
                if(IsWindow(layer.hwnd)) DestroyWindow(layer.hwnd);
                layer.hwnd=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,
                    L"DeskAnchor.Frame",L"",WS_CHILD,0,0,1,1,parent,nullptr,GetModuleHandleW(nullptr),nullptr);
                layer.signature.clear();
                if(!layer.hwnd) throw Error{L"创建分组背景窗口失败"};
            }
            RECT actual{};
            // Explorer can move the parent during a mode switch even when the
            // cached screen coordinates still match the desired frame.
            GetWindowRect(layer.hwnd,&actual);
            if(layer.signature!=signature || actual.left!=pt.x || actual.top!=pt.y ||
               actual.right-actual.left!=r.w || actual.bottom-actual.top!=r.h) {
                layout::Rect slot{MulDiv(8,dpi,96)+(std::max(0,hot)%frame.columns)*d.cell.x,
                    MulDiv(28,dpi,96)+(std::max(0,hot)/frame.columns)*d.cell.y,d.cell.x,d.cell.y};
                paint(layer.hwnd,pt,r,g,dpi,frame.members==0,hot>=0?&slot:nullptr);
                ScreenToClient(parent,&pt);
                if(!SetWindowPos(layer.hwnd,after,pt.x,pt.y,r.w,r.h,SWP_NOACTIVATE|SWP_SHOWWINDOW))
                    throw Error{L"定位分组背景失败"};
                layer.signature=signature;
            }
        }
        while(layers.size()>index) {DestroyWindow(layers.back().hwnd); layers.pop_back();}
        for(int axis=0;axis<2;++axis){
            auto coordinate=snap?(axis==0?snap->x:snap->y):std::optional<int>{};
            HWND& h=guides[axis];
            if(!coordinate){if(IsWindowVisible(h))ShowWindow(h,SW_HIDE);continue;}
            if(!IsWindow(h) || GetParent(h)!=parent){
                if(IsWindow(h))DestroyWindow(h);
                h=CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE,L"DeskAnchor.Guide",L"",
                    WS_CHILD,0,0,1,1,parent,nullptr,GetModuleHandleW(nullptr),nullptr);
                if(!h)continue;
                SetLayeredWindowAttributes(h,0,220,LWA_ALPHA);
            }
            POINT at{axis==0?*coordinate:area.x,axis==1?*coordinate:area.y};
            MapWindowPoints(d.window,parent,&at,1);
            int thickness=std::max(1,MulDiv(2,dpi,96));
            SetWindowPos(h,after,at.x,at.y,axis==0?thickness:area.w,axis==1?thickness:area.h,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        }
    }
    static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
        if(msg==WM_NCHITTEST) return HTTRANSPARENT;
        if(msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        return DefWindowProcW(h,msg,wp,lp);
    }
};
