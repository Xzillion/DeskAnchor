#pragma once
#include "frames.hpp"

inline void drawPreview(DRAWITEMSTRUCT& item,const layout::Group& group,bool examples) {
    using namespace Gdiplus;
    int w=item.rcItem.right,h=item.rcItem.bottom;
    if(w<24 || h<24)return;
    Bitmap image(w,h,PixelFormat32bppPARGB);
    Graphics g(&image);g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(255,246,248,252));
    GraphicsPath clip;theme::rounded(clip,0,0,float(w),float(h),10);
    g.SetClip(&clip);
    LinearGradientBrush sky(Point(0,0),Point(w,h),Color(255,112,160,211),Color(255,49,65,145));
    g.FillRectangle(&sky,0,0,w,h);
    GraphicsPath ridge;
    ridge.AddBezier(0.f,h*.8f,w*.32f,h*.72f,w*.65f,-h*.12f,float(w),h*.13f);
    ridge.AddLine(float(w),h*.13f,float(w),float(h));ridge.AddLine(float(w),float(h),0.f,float(h));ridge.CloseFigure();
    LinearGradientBrush slope(Point(0,h),Point(w,0),Color(255,80,103,190),Color(255,165,190,242));
    g.FillPath(&slope,&ridge);
    GraphicsPath foregroundRidge;
    foregroundRidge.AddBezier(0.f,h*.9f,w*.44f,h*.58f,w*.72f,h*.94f,float(w),h*.36f);
    foregroundRidge.AddLine(float(w),h*.36f,float(w),float(h));foregroundRidge.AddLine(float(w),float(h),0.f,float(h));foregroundRidge.CloseFigure();
    LinearGradientBrush shade(Point(0,0),Point(w,h),Color(255,117,159,222),Color(255,38,63,135));
    g.FillPath(&shade,&foregroundRidge);
    float s=std::min(w/240.f,h/140.f);
    int inset=std::max(6,int(15*s)),fw=w-inset*2,fh=h-inset*2;
    Bitmap frame(fw,fh,PixelFormat32bppPARGB);
    Frames::draw(frame,{0,0,fw,fh},group,std::max(55u,UINT(96*s)),!examples);
    g.DrawImage(&frame,inset,inset,fw,fh);
    if(examples){
        int count=std::min(3,group.columns);
        const wchar_t* names[]={L"文件夹",L"文档",L"应用"};
        float band=fw/float(count),size=std::min(34*s,band*.5f),top=inset+fh*.43f;
        for(int i=0;i<count;++i){
            REAL x=inset+band*(i+.5f)-size/2,y=top;
            if(i==0) {
                theme::tile(g,{x,y+size*.15f,size*.52f,size*.32f},3*s,Color(255,244,173,70));
                theme::tile(g,{x,y+size*.28f,size,size*.59f},4*s,Color(255,255,209,99));
                theme::tile(g,{x+size*.08f,y+size*.32f,size*.84f,2*s},s,Color(255,255,231,155));
            }else if(i==1){
                theme::tile(g,{x+size*.13f,y,size*.74f,size},4*s,Color(255,234,243,255));
                Pen lines(Color(255,95,140,221),2*s);
                for(int j=0;j<3;++j) g.DrawLine(&lines,x+size*.29f,y+size*(.35f+j*.16f),x+size*(j==2?.51f:.71f),y+size*(.35f+j*.16f));
            }else{
                theme::tile(g,{x,y,size,size},8*s,Color(255,148,133,229));
                theme::gridGlyph(g,x+size*.23f,y+size*.23f,size*.54f,Color::White);
            }
            theme::label(g,names[i],{inset+band*i,top+size,band,21*s},11*s,Color::White,false,StringAlignmentCenter);
        }
    }
    Graphics screen(item.hDC);screen.DrawImage(&image,0,0,w,h);
}
