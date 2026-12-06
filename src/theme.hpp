#pragma once
#include <windows.h>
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
