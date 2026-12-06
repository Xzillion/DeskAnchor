#pragma once
#include "desktop.hpp"
#include "resource.h"
#include "preview.hpp"
#include <commctrl.h>
#include <commdlg.h>

inline wstring field(HWND h,int id) {
    auto control=GetDlgItem(h,id);
    wstring s(GetWindowTextLengthW(control)+1,L'\0');
    s.resize(GetWindowTextW(control,s.data(),static_cast<int>(s.size())));
    return s;
}
struct Editor {
    layout::Group value;
    vector<wstring> ids,labels;
    bool creating=false;
    bool styleOnly=false;
    static INT_PTR CALLBACK proc(HWND h,UINT msg,WPARAM wp,LPARAM lp) {
        auto* e=reinterpret_cast<Editor*>(GetWindowLongPtrW(h,DWLP_USER));
        if(msg==WM_INITDIALOG) {
            e=reinterpret_cast<Editor*>(lp); SetWindowLongPtrW(h,DWLP_USER,lp);
            auto& g=e->value;
            SetWindowTextW(h,e->styleOnly?L"统一容器样式":e->creating?L"新建桌面容器":L"容器设置");
            SetDlgItemTextW(h,IDOK,e->styleOnly?L"应用到全部":e->creating?L"创建容器":L"保存");
            SendMessageW(h,DM_SETDEFID,IDOK,0);
            SendDlgItemMessageW(h,GNAME,EM_SETLIMITTEXT,80,0);
            SetDlgItemTextW(h,GNAME,g.name.c_str());
            for(size_t i=0;i<e->ids.size();++i) {
                SendDlgItemMessageW(h,MONITOR,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(e->labels[i].c_str()));
                if(e->ids[i]==g.monitor) SendDlgItemMessageW(h,MONITOR,CB_SETCURSEL,i,0);
            }
            wchar_t b[32];
            swprintf_s(b,L"%.2f",g.x/100.); SetDlgItemTextW(h,ANCHORX,b);
            swprintf_s(b,L"%.2f",g.y/100.); SetDlgItemTextW(h,ANCHORY,b);
            SetDlgItemInt(h,COLS,g.columns,FALSE); SetDlgItemInt(h,BORDERWIDTH,g.borderWidth,FALSE);
            SetDlgItemInt(h,ROWS,g.rows,FALSE);
            SendDlgItemMessageW(h,ALPHASLIDER,TBM_SETRANGE,TRUE,MAKELPARAM(0,100));
            SendDlgItemMessageW(h,ALPHASLIDER,TBM_SETPOS,TRUE,g.transparency);
            SetDlgItemTextW(h,ALPHATEXT,(std::to_wstring(g.transparency)+L"%").c_str());
            return TRUE;
        }
        if(!e) return FALSE;
        auto& g=e->value;
        if(msg==WM_CTLCOLORDLG || msg==WM_CTLCOLORSTATIC){
            if(msg==WM_CTLCOLORSTATIC){SetBkMode(reinterpret_cast<HDC>(wp),TRANSPARENT);SetTextColor(reinterpret_cast<HDC>(wp),RGB(48,63,85));}
            return reinterpret_cast<INT_PTR>(theme::canvas());
        }
        if(msg==WM_HSCROLL) {
            g.transparency=static_cast<int>(SendDlgItemMessageW(h,ALPHASLIDER,TBM_GETPOS,0,0));
            SetDlgItemTextW(h,ALPHATEXT,(std::to_wstring(g.transparency)+L"%").c_str());
            InvalidateRect(GetDlgItem(h,PREVIEW),nullptr,FALSE);
            return TRUE;
        }
        if(msg==WM_DRAWITEM) {
            auto& di=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if(di.CtlID==PREVIEW){
                auto sample=g;
                if(!e->styleOnly){sample.name=field(h,GNAME);sample.columns=std::clamp<int>(GetDlgItemInt(h,COLS,nullptr,FALSE),1,32);}
                sample.borderWidth=std::clamp<int>(GetDlgItemInt(h,BORDERWIDTH,nullptr,FALSE),0,8);
                drawPreview(di,sample,true);return TRUE;
            }
            COLORREF rgb=di.CtlID==BORDER?g.border:g.background;
            theme::button(di,di.CtlID==IDOK,(di.CtlID==BORDER || di.CtlID==BACKGROUND)?&rgb:nullptr);
            return TRUE;
        }
        if(msg==WM_COMMAND) {
            int id=LOWORD(wp);
            if(HIWORD(wp)==EN_CHANGE && (id==GNAME || id==COLS || id==BORDERWIDTH)){
                InvalidateRect(GetDlgItem(h,PREVIEW),nullptr,FALSE);return TRUE;
            }
            if(id==BORDER || id==BACKGROUND) {
                static COLORREF custom[16]{};
                int& rgb=id==BORDER?g.border:g.background;
                CHOOSECOLORW c{}; c.lStructSize=sizeof(c); c.hwndOwner=h; c.rgbResult=rgb;
                c.lpCustColors=custom; c.Flags=CC_FULLOPEN|CC_RGBINIT;
                if(ChooseColorW(&c)){rgb=c.rgbResult; InvalidateRect(GetDlgItem(h,id),nullptr,TRUE);InvalidateRect(GetDlgItem(h,PREVIEW),nullptr,FALSE);}
                return TRUE;
            }
            if(id==IDOK) {
                if(e->styleOnly){
                    BOOL ok=FALSE;auto width=GetDlgItemInt(h,BORDERWIDTH,&ok,FALSE);
                    if(!ok || width>8){MessageBoxW(h,L"边框宽度范围为 0–8。",L"统一样式",MB_OK);return TRUE;}
                    g.borderWidth=width;EndDialog(h,IDOK);return TRUE;
                }
                auto percent=[&](int control,int& out) {
                    auto s=field(h,control); wchar_t* end=nullptr;
                    double n=wcstod(s.c_str(),&end);
                    if(end==s.c_str() || *end || !std::isfinite(n) || n<0 || n>100) return false;
                    out=static_cast<int>(std::lround(n*100)); return true;
                };
                auto name=field(h,GNAME);
                BOOL cOk,bOk,rOk;
                int rows=GetDlgItemInt(h,ROWS,&rOk,FALSE);
                int cols=GetDlgItemInt(h,COLS,&cOk,FALSE),width=GetDlgItemInt(h,BORDERWIDTH,&bOk,FALSE);
                if(name.find_first_not_of(L" \t")==wstring::npos || !percent(ANCHORX,g.x) || !percent(ANCHORY,g.y)
                    || !cOk || cols<1 || cols>32 || !rOk || rows<1 || rows>32 || !bOk || width>8) {
                    MessageBoxW(h,L"请输入分组名称。锚点范围为 0–100%，行列范围为 1–32，边框宽度为 0–8。",L"检查分组设置",MB_OK|MB_ICONINFORMATION);
                    return TRUE;
                }
                auto monitor=SendDlgItemMessageW(h,MONITOR,CB_GETCURSEL,0,0);
                if(monitor==CB_ERR) return TRUE;
                g.explicitGrid=g.explicitGrid || rows!=g.rows || cols!=g.columns;
                g.monitor=e->ids.at(monitor); g.name=name; g.columns=cols;g.rows=rows;g.borderWidth=width;
                EndDialog(h,IDOK); return TRUE;
            }
            if(id==IDCANCEL) {EndDialog(h,IDCANCEL); return TRUE;}
        }
        return FALSE;
    }
    bool edit(HWND owner,const Desktop& d) {
        if(styleOnly)return DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_STYLE),owner,proc,reinterpret_cast<LPARAM>(this))==IDOK;
        ids.push_back(L""); labels.push_back(L"跟随主显示器");
        for(size_t i=0;i<d.screens.size();++i) {ids.push_back(d.screens[i].id);labels.push_back(d.screenLabels[i]);}
        if(std::find(ids.begin(),ids.end(),value.monitor)==ids.end()) {
            ids.push_back(value.monitor); labels.push_back(L"已断开的显示器");
        }
        return DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(ID_EDITOR),owner,proc,reinterpret_cast<LPARAM>(this))==IDOK;
    }
};
