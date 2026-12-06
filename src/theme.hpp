#pragma once
#include <windows.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

namespace theme {
using namespace Gdiplus;
inline void rounded(GraphicsPath& path,REAL x,REAL y,REAL w,REAL h,REAL radius) {
    REAL d=std::max(1.f,std::min({2*radius,w,h}));
    path.AddArc(x,y,d,d,180,90);path.AddArc(x+w-d,y,d,d,270,90);
    path.AddArc(x+w-d,y+h-d,d,d,0,90);path.AddArc(x,y+h-d,d,d,90,90);path.CloseFigure();
}
inline void tile(Graphics& g,RectF rect,REAL radius,Color fill,Color line=Color(0,0,0,0),REAL width=1) {
    GraphicsPath path;rounded(path,rect.X,rect.Y,rect.Width,rect.Height,radius);
    SolidBrush brush(fill);g.FillPath(&brush,&path);
    if(line.GetA()){Pen pen(line,width);g.DrawPath(&pen,&path);}
}
inline void label(Graphics& g,const wchar_t* text,RectF rect,REAL size,Color color,
                  bool bold=false,StringAlignment align=StringAlignmentNear) {
    Font font(L"Microsoft YaHei UI",size,bold?FontStyleBold:FontStyleRegular,UnitPixel);
    StringFormat fmt;fmt.SetAlignment(align);fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush brush(color);g.DrawString(text,-1,&font,rect,&fmt,&brush);
}
inline Color ink(){return Color(255,29,42,68);}
inline Color muted(){return Color(255,89,105,132);}
inline Color blue(){return Color(255,48,90,211);}
inline HBRUSH canvas(){static HBRUSH b=CreateSolidBrush(RGB(246,248,252));return b;}
inline void gridGlyph(Graphics& g,REAL x,REAL y,REAL size,Color c) {
    REAL u=size/2.4f;
    for(int k=0;k<4;++k) tile(g,{x+(k%2)*(size-u),y+(k/2)*(size-u),u,u},u*.24f,c);
}
inline constexpr wchar_t hoverProperty[]=L"DeskAnchor.ButtonHover";
inline thread_local bool keyboardNavigation=false;
inline void observeInput(const MSG& m){
    if(m.message==WM_KEYDOWN || m.message==WM_SYSKEYDOWN)keyboardNavigation=true;
    else if(m.message==WM_LBUTTONDOWN || m.message==WM_RBUTTONDOWN)keyboardNavigation=false;
}
inline bool keyboardFocus(const DRAWITEMSTRUCT& d){
    return keyboardNavigation && (d.itemState&ODS_FOCUS) && !(d.itemState&ODS_NOFOCUSRECT);
}
inline LRESULT CALLBACK trackHover(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    if(msg==WM_LBUTTONDOWN){
        keyboardNavigation=false;
        SendMessageW(GetParent(h),WM_CHANGEUISTATE,MAKEWPARAM(UIS_SET,UISF_HIDEFOCUS),0);
    }else if(msg==WM_KEYDOWN){
        keyboardNavigation=true;
    }else if(msg==WM_MOUSEMOVE && !GetPropW(h,hoverProperty)){
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,h,0};
        if(TrackMouseEvent(&track)){SetPropW(h,hoverProperty,reinterpret_cast<HANDLE>(1));InvalidateRect(h,nullptr,FALSE);}
    }else if(msg==WM_MOUSELEAVE){
        RemovePropW(h,hoverProperty);InvalidateRect(h,nullptr,FALSE);
    }else if(msg==WM_NCDESTROY){RemovePropW(h,hoverProperty);RemoveWindowSubclass(h,trackHover,id);}
    return DefSubclassProc(h,msg,wp,lp);
}
inline void layoutButton(DRAWITEMSTRUCT& d,HWND peer,bool arrow) {
    Graphics g(d.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    RECT other{};GetClientRect(peer,&other);
    REAL s=GetDpiForWindow(d.hwndItem)/96.f,w=REAL(d.rcItem.right),h=REAL(d.rcItem.bottom);
    g.Clear(Color(255,246,248,252));
    auto fill=(d.itemState&ODS_SELECTED)?Color(255,40,68,150):
        GetPropW(d.hwndItem,hoverProperty)?Color(255,51,82,173):Color(255,59,94,184);
    tile(g,{arrow?.5f-other.right:.5f,1,w+other.right-1,h-2},6*s,fill);
    if(arrow){
        Pen line(Color(100,255,255,255),s);g.DrawLine(&line,0.f,h*.29f,0.f,h*.71f);
        Pen chevron(Color::White,1.6f*s);chevron.SetStartCap(LineCapRound);chevron.SetEndCap(LineCapRound);
        PointF pts[]={{w/2-3.4f*s,h/2-1.4f*s},{w/2,h/2+1.8f*s},{w/2+3.4f*s,h/2-1.4f*s}};
        g.DrawLines(&chevron,pts,3);
    }else label(g,L"应用布局设置",{2*s,0,w-2*s,h},13*s,Color::White,false,StringAlignmentCenter);
    if(keyboardFocus(d)){
        RECT box=d.rcItem;InflateRect(&box,-4,-4);DrawFocusRect(d.hDC,&box);
    }
}
inline void toolbarGlyph(Graphics& g,int resource,REAL x,REAL y,REAL side,Color color){
    auto module=GetModuleHandleW(nullptr);
    auto data=FindResourceW(module,MAKEINTRESOURCEW(resource),RT_RCDATA);
    // SVG viewBox, point count and fill rule precede the native cubic path.
    if(!data)return;
    auto words=static_cast<const DWORD*>(LockResource(LoadResource(module,data)));
    DWORD bytes=SizeofResource(module,data);
    if(!words || bytes<12 || !words[0] || !words[1] || words[1]>(bytes-12)/9)return;
    auto points=reinterpret_cast<const PointF*>(words+3);
    auto types=reinterpret_cast<const BYTE*>(points+words[1]);
    GraphicsPath path(points,types,static_cast<int>(words[1]),words[2]?FillModeWinding:FillModeAlternate);
    auto state=g.Save();
    g.TranslateTransform(x,y);
    g.ScaleTransform(side/words[0],side/words[0]);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    SolidBrush ink(color);
    g.FillPath(&ink,&path);
    g.Restore(state);
}
inline void iconButton(DRAWITEMSTRUCT& d,int resource,int size){
    Graphics g(d.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);
    REAL s=GetDpiForWindow(d.hwndItem)/96.f,w=REAL(d.rcItem.right),h=REAL(d.rcItem.bottom);
    g.Clear(Color(255,246,248,252));
    bool pressed=(d.itemState&ODS_SELECTED)!=0,hot=GetPropW(d.hwndItem,hoverProperty)!=nullptr;
    REAL hit=std::min({w-2,h-2,28*s});
    if(hot || pressed || keyboardFocus(d))
        tile(g,{(w-hit)/2,(h-hit)/2,hit,hit},5*s,pressed?Color(255,219,229,243):Color(255,232,238,247),
            keyboardFocus(d)?blue():Color(0,0,0,0));
    REAL side=REAL(MulDiv(size,GetDpiForWindow(d.hwndItem),96));
    Color color=pressed?Color(255,40,72,131):hot?Color(255,45,88,156):Color(255,65,84,106);
    toolbarGlyph(g,resource,std::round((w-side)/2),std::round((h-side)/2),side,color);
}
inline void button(DRAWITEMSTRUCT& d,bool primary=false,COLORREF* swatch=nullptr) {
    Graphics g(d.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(255,246,248,252));
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    REAL s=GetDpiForWindow(d.hwndItem)/96.f,w=static_cast<REAL>(d.rcItem.right),h=static_cast<REAL>(d.rcItem.bottom);
    bool off=d.itemState&ODS_DISABLED,pressed=d.itemState&ODS_SELECTED;
    Color bg=primary?(pressed?Color(255,34,68,174):blue()):Color(255,255,255,255);
    Color edge=primary?bg:Color(255,210,219,231);
    if(off){bg=Color(255,242,245,249);edge=Color(255,224,229,238);}
    tile(g,{1,1,w-2,h-2},6*s,bg,edge);
    RectF content(0,0,w,h);
    if(swatch){
        tile(g,{9*s,(h-14*s)/2,14*s,14*s},4*s,Color(255,GetRValue(*swatch),GetGValue(*swatch),GetBValue(*swatch)),edge);
        content.X+=18*s;content.Width-=18*s;
    }
    wchar_t name[100]{};GetWindowTextW(d.hwndItem,name,100);
    label(g,name,content,13*s,off?Color(255,151,161,177):primary?Color::White:ink(),primary,StringAlignmentCenter);
    if(d.itemState&ODS_FOCUS) {RECT focus=d.rcItem;InflateRect(&focus,-5,-4);DrawFocusRect(d.hDC,&focus);}
}
}
