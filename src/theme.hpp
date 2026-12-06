#pragma once
#include <windows.h>
#include <commctrl.h>
#include <gdiplus.h>
#include <algorithm>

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
inline LRESULT CALLBACK trackHover(HWND h,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR) {
    if(msg==WM_MOUSEMOVE && !GetPropW(h,hoverProperty)){
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,h,0};
        if(TrackMouseEvent(&track)){SetPropW(h,hoverProperty,reinterpret_cast<HANDLE>(1));InvalidateRect(h,nullptr,FALSE);}
    }else if(msg==WM_MOUSELEAVE){
        RemovePropW(h,hoverProperty);InvalidateRect(h,nullptr,FALSE);
    }else if(msg==WM_NCDESTROY){RemovePropW(h,hoverProperty);RemoveWindowSubclass(h,trackHover,id);}
    return DefSubclassProc(h,msg,wp,lp);
}
inline void headerButton(DRAWITEMSTRUCT& d,HWND adjacent,bool more) {
    Graphics g(d.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.Clear(Color(255,246,248,252));
    RECT peer{};GetClientRect(adjacent,&peer);
    REAL s=GetDpiForWindow(d.hwndItem)/96.f,w=REAL(d.rcItem.right),h=REAL(d.rcItem.bottom);
    REAL peerWidth=REAL(peer.right),left=more?-peerWidth:0;
    GraphicsPath shell;rounded(shell,left+.5f,1.f,w+peerWidth-1,h-2,8*s);
    SolidBrush surface(Color(255,254,255,255));g.FillPath(&surface,&shell);
    bool hot=GetPropW(d.hwndItem,hoverProperty)!=nullptr;
    if(hot || (d.itemState&ODS_SELECTED)){
        auto state=g.Save();g.SetClip(&shell);
        SolidBrush over((d.itemState&ODS_SELECTED)?Color(255,225,234,248):Color(255,237,243,252));
        g.FillRectangle(&over,0.f,0.f,w,h);g.Restore(state);
    }
    Pen outline(Color(255,208,217,230),1.f*s);g.DrawPath(&outline,&shell);
    if(more){
        Pen separator(Color(255,218,225,235),s);g.DrawLine(&separator,.5f,h*.24f,.5f,h*.76f);
        SolidBrush dot(Color(255,73,87,111));
        for(int i=-1;i<=1;++i)g.FillEllipse(&dot,w/2+(i*4.8f-1.35f)*s,h/2-1.35f*s,2.7f*s,2.7f*s);
    }else{
        wchar_t caption[40]{};GetWindowTextW(d.hwndItem,caption,40);
        REAL start=(w-74*s)/2,mid=h/2;
        Pen plus(Color(255,62,99,167),1.7f*s);
        plus.SetStartCap(LineCapRound);plus.SetEndCap(LineCapRound);
        g.DrawLine(&plus,start,mid,start+10*s,mid);g.DrawLine(&plus,start+5*s,mid-5*s,start+5*s,mid+5*s);
        label(g,caption,{start+18*s,0,w-start-20*s,h},13.5f*s,ink());
    }
    if((d.itemState&ODS_FOCUS) && !(d.itemState&ODS_NOFOCUSRECT)){
        RECT box=d.rcItem;InflateRect(&box,-4,-4);DrawFocusRect(d.hDC,&box);
    }
}
inline void menuButton(DRAWITEMSTRUCT& d) {
    Graphics g(d.hDC);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.Clear(Color(255,246,248,252));
    REAL s=GetDpiForWindow(d.hwndItem)/96.f,w=REAL(d.rcItem.right),h=REAL(d.rcItem.bottom);
    bool off=(d.itemState&ODS_DISABLED)!=0;
    if(!off && (GetPropW(d.hwndItem,hoverProperty) || d.itemState&ODS_SELECTED))
        tile(g,{1,1,w-2,h-2},5*s,Color(255,232,238,247));
    auto color=off?Color(255,143,151,165):muted();
    wchar_t text[48]{};GetWindowTextW(d.hwndItem,text,48);
    label(g,text,{0,0,w-18*s,h},13*s,color,false,StringAlignmentFar);
    Pen pen(color,1.5f*s);
    g.DrawLine(&pen,w-13*s,h/2-s,w-10*s,h/2+2*s);g.DrawLine(&pen,w-10*s,h/2+2*s,w-7*s,h/2-s);
    if(d.itemState&ODS_FOCUS){RECT box=d.rcItem;InflateRect(&box,-2,-2);DrawFocusRect(d.hDC,&box);}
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
