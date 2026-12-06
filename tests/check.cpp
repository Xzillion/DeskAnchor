#include "../src/store.hpp"
#include "../src/layout_changes.hpp"
#include "../src/frames.hpp"
#include "../src/editor.hpp"
#include "../src/app.hpp"
#include "../src/integration.hpp"
#include "../src/drop.hpp"
#include "../src/update.hpp"
#include "../src/update_download.hpp"
#include <cstdio>
#include <exception>
#include <oleacc.h>
#include <tlhelp32.h>
#include <thread>

namespace {
void require(bool condition,const wchar_t* what){if(!condition) throw Error{what};}
void passed(const char* name){printf("PASS %s\n",name); fflush(stdout);}
void updateChecks(){
    using namespace updates;
    auto simulate=[](Version local,const wstring& location,DWORD latest=302,DWORD asset=302){
        unsigned calls=0;
        auto result=updates::check(local,[&](const wstring& path,bool readLocation){
            ++calls;
            if(calls==1){
                require(path==L"/Xzillion/DeskAnchor/releases/latest" && readLocation,L"更新检查路径错误");
                return Response{latest,location};
            }
            require(!readLocation && path==L"/Xzillion/DeskAnchor/releases/download/v1.10.0/DeskAnchor-1.10.0-windows-x64.msi",L"安装包检查路径错误");
            return Response{asset,{}};
        });
        require(calls==(result.state==State::available || result.state==State::releasePage?2u:1u),L"重复请求");
        return result;
    };
    wstring tag=L"/Xzillion/DeskAnchor/releases/tag/v1.10.0";
    auto newer=simulate({1,9,9},origin+tag);
    require(newer.state==State::available && newer.url==L"https://github.com/Xzillion/DeskAnchor/releases/download/v1.10.0/DeskAnchor-1.10.0-windows-x64.msi",L"新版本下载链接错误");
    require(simulate({1,10,0},tag).state==State::current && simulate({2,0,0},tag).state==State::ahead,L"版本比较错误");
    auto missing=simulate({1,0,0},tag,302,404);
    require(missing.state==State::releasePage && missing.url==origin+tag,L"缺少安装包时没有回退到发行页");
    require(simulate({1,0,0},releases).state==State::noRelease,L"无正式版本状态错误");
    for(auto code:{0u,403u,429u,500u})require(simulate({1,0,0},tag,code).state==State::error,L"网络失败被误报为最新");
    for(auto bad:{L"v1.2",L"v1.2.3.4",L"v1.01.0",L"v1.2.3-rc.1",L"v1.0.65536",L"v1.2.3/file",L"v1.2.3?x"})
        require(!parseTag(bad),L"接受了无效正式版本");
    require(simulate({1,0,0},L"https://other.example"+tag).state==State::error,L"接受了其他站点的地址");
    passed("updates: numeric versions, official MSI URL, same/older releases, missing asset, malformed tag and network failure");
    auto file=store::path(L"update-test.msi");
    const BYTE data[]={'a','b','c'};
    for(bool valid:{false,true}){
        PackageWriter writer(file);writer.open();writer.append(data,3);
        bool accepted=true;
        try{writer.finish(file,valid?"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  test.msi\n":"bad","test.msi");}
        catch(const Error&){accepted=false;}
        require(accepted==valid && (GetFileAttributesW(file.c_str())!=INVALID_FILE_ATTRIBUTES)==valid,L"安装包校验处理错误");
    }
    DeleteFileW(file.c_str());
    DownloadProgress cancelled;cancelled.cancel=true;
    bool stopped=false;
    try{cancelled.checkCancel();}catch(const Error&){stopped=true;}
    require(stopped,L"取消下载后继续执行");
    passed("update package: partial file rejected on digest mismatch, verified file committed, cancellation honored");
}
void changeCounts(){
    auto saved=defaults();saved.active=true;saved.assigned[L"A"]=1;
    auto next=saved;next.automatic=true;next.groups[0].name=L"改名";
    next.groups[0].columns++;next.groups[0].explicitGrid=true;
    next.groups.pop_back();next.groups.push_back({101,L"新增",L"",0,0,3});
    next.assigned.erase(L"A");next.assigned[L"B"]=0;
    auto diff=layoutChanges(saved,next);
    require(diff.total()==7 && diff.global==1 && diff.properties==2 && diff.added==1 && diff.removed==1 && diff.members==2,L"布局变更计数错误");
    require(layoutChanges(saved,saved).total()==0,L"还原后的配置仍被计入变更");
    passed("apply summary: net field changes, added/deleted groups, icon assignments and zero-change reapply");
}
void geometry() {
    using namespace layout;
    vector<Screen> screens{{L"panel",{0,0,1920,1040},true}};
    vector<Group> groups{{100,L"测试",L"panel",7000,3000,2}};
    vector<Item> items{{L"B",100,{10,10}},{L"A",100,{20,10}}};
    auto p=plan(screens,groups,items,{76,88});
    require(p.fits && p.frames.size()==1 && p.moves.size()==2,L"基准布局无效");
    require(p.frames[0].rect.x==1344 && p.frames[0].rect.y==312 && p.moves[0].index==1,L"锚点或组内排序异常");
    for(int i=0;i<100;++i) {
        screens[0].area={-1600,48,1600,852};
        p=plan(screens,groups,items,{95,110},10,35);
        require(p.frames[0].rect.x==-480 && p.frames[0].rect.y==304,L"非零原点的比例换算错误");
        screens[0].area={0,0,1920,1040};
        for(auto m:p.moves)items[m.index].current=m.to;
        p=plan(screens,groups,items,{76,88});
        require(p.frames[0].rect.x==1344 && p.frames[0].rect.y==312,L"往返出现漂移");
    }
    passed("100 resolution/DPI round trips, proportional anchors, negative origin, stable order");
    groups[0].x=9500; groups[0].y=9900;
    p=plan(screens,groups,items,{76,88});
    auto r=p.frames.at(0).rect;
    require(r.x+r.w==1920 && r.y+r.h==1040 && groups[0].x==9500,L"边界处理异常");
    screens.push_back({L"external",{-1280,0,1280,984},false}); groups[0].monitor=L"external";
    require(plan(screens,groups,items,{76,88}).frames[0].rect.x<0,L"副屏定位错误");
    screens.pop_back();
    require(plan(screens,groups,items,{76,88}).frames[0].rect.x==r.x && groups[0].monitor==L"external",L"断屏回退异常");
    passed("whole-group edge clamp and disconnected monitor fallback");
    groups.push_back({101,L"重叠组",L"",9500,9900,1});items.push_back({L"C",101,{0,0}});
    items.push_back({L"loose",0,{r.x,r.y}});
    p=plan(screens,groups,items,{76,88});
    require(p.fits && !intersects(p.frames[0].rect,p.frames[1].rect) && !intersects(p.frames[0].rect,{r.x,r.y,76,88}),L"分组碰撞");
    screens[0].area={0,0,10,10};p=plan(screens,groups,items,{76,88});
    require(!p.fits && p.moves.empty() && p.frames.empty(),L"空间不足仍然部分移动");
    passed("group collisions, unmanaged obstacles, insufficient space");
    auto aligned=snap({207,103,40,60},2,{0,0,500,500},{{1,{100,100,100,100},2,0}},10,8);
    require(aligned.rect.x==208 && aligned.rect.y==100 && aligned.x && aligned.y,L"相邻间距及两轴吸附错误");
    auto away=snap({222,245,40,60},2,{0,0,500,500},{{1,{100,100,100,100},2,0}},10,8);
    require(!away.x && !away.y,L"超出阈值仍然吸附");
    auto foreign=snap({0,103,40,60},2,{0,0,500,500},{{1,{-110,100,100,100},2,0}},10,8);
    require(!foreign.x && !foreign.y,L"其他屏幕错误参与吸附");
    screens[0].area={0,0,500,500};groups.resize(1);groups[0].columns=3;groups[0].rows=2;
    items.clear();p=plan(screens,groups,items,{50,60});
    require(p.frames.at(0).rect.w==166 && p.frames[0].rect.h==154,L"空容器预留行列错误");
    for(int i=0;i<7;++i)items.push_back({std::to_wstring(i),100,{0,0}});
    p=plan(screens,groups,items,{50,60});
    require(p.frames.at(0).rect.h==214 && p.moves.at(6).to.y-p.moves[0].to.y==120,L"行数溢出后没有换行");
    passed("two-axis snapping, neighbor gap, tolerance, monitor isolation, reserved grid and overflow");
}
void reducedResolution(){
    using namespace layout;
    vector<Group> edge{{100,L"A",L"panel",5600,0,1},{101,L"B",L"panel",9000,0,1}};
    auto line=plan({{L"panel",{0,0,300,75},true}},edge,{}, {90,60},5,10);
    require(line.fits && line.frames.size()==2 && line.frames[0].rect.x==100 && line.frames[1].rect.x==200,
            L"缩屏后靠右容器和左侧相邻容器互换了位置");

    vector<Group> groups;
    vector<Item> items;
    const int counts[]={2,6,4,7,31,6,1};
    const int xs[]={1128,83,83,83,8443,83,1128},ys[]={867,800,5224,2705,557,7167,2705};
    for(int i=0;i<7;++i){
        groups.push_back({100+i,L"grid",L"panel",xs[i],ys[i],(i==0 || i==6)?2:3});
        groups.back().rows=i==4?11:(i==0?2:1);
        for(int k=0;k<counts[i];++k)items.push_back({std::to_wstring(k),100+i,{0,0},k});
    }
    items.push_back({L"loose A",0,{12,10}});items.push_back({L"loose B",0,{65,14}});
    vector<Screen> screens{{L"panel",{0,0,3840,2100},true},{L"side",{-1280,0,1280,984},false}};
    groups.push_back({200,L"side",L"side",5000,5000,2});
    auto solve=[&](){return plan(screens,groups,items,{112,147},12,42,20);};
    auto high=solve();
    auto same=[](Rect a,Rect b){return a.x==b.x && a.y==b.y && a.w==b.w && a.h==b.h;};
    auto verify=[&](const Result& p){
        require(p.fits && p.frames.size()==groups.size() && p.moves.size()==57,L"未能为全部容器和图标分配位置");
        size_t m=0;
        for(size_t i=0;i<p.frames.size();++i){
            const auto& f=p.frames[i];Rect r=f.rect,area=screenFor(screens,groups[i].monitor).area;
            require(f.group==groups[i].id && r.x>=area.x && r.y>=area.y && r.x+r.w<=area.x+area.w &&
                    r.y+r.h<=area.y+area.h,L"容器次序或屏幕边界错误");
            for(size_t j=0;j<i;++j)require(!intersects(r,p.frames[j].rect),L"容器重叠");
            for(auto& item:items)if(!item.group)require(!intersects(r,{item.current.x-20,item.current.y,112,147}),L"覆盖了散放图标");
            for(int k=0;k<f.members;++k,++m){
                const auto& move=p.moves.at(m);
                require(move.index==m && move.to.x==r.x+12+20+(k%f.columns)*112 &&
                        move.to.y==r.y+42+(k/f.columns)*147,L"图标的顺序或格子和容器不一致");
            }
        }
    };
    verify(high);
    screens[0].area={0,0,1600,840};auto low=solve();verify(low);
    require(same(low.frames.back().rect,high.frames.back().rect),L"主屏缩小影响了副屏布局");
    for(auto& move:low.moves)items[move.index].current=move.to;
    auto repeat=solve();verify(repeat);
    for(size_t i=0;i<low.frames.size();++i)require(same(low.frames[i].rect,repeat.frames[i].rect),L"同一分辨率反复重排漂移");
    screens[0].area={0,0,1280,660};auto small=solve();
    require(!small.fits && small.frames.empty() && small.moves.empty(),L"空间不足时部分提交了分组");
    screens[0].area={0,0,3840,2100};auto restored=solve();verify(restored);
    for(size_t i=0;i<high.frames.size();++i)require(same(high.frames[i].rect,restored.frames[i].rect),L"切回大屏没有恢复原网格");
    passed("dense high-to-low-to-high layout, edge ordering, every icon in its cell, loose obstacles, independent monitor and insufficient space");
}
void classification() {
    for(auto [name,id]:std::initializer_list<std::pair<const wchar_t*,int>>{
        {L"Excel.exe",1},{L"Code.exe",2},{L"steam.exe",3},{L"Photoshop.exe",4},{L"chrome.exe",5},{L"custom.exe",6},{L"paper.pdf",8}}) {
        require(classify(name,name,SFGAO_FILESYSTEM)==id,L"应用类型识别错误");
    }
    require(classify(L"x",L"x",SFGAO_FILESYSTEM|SFGAO_FOLDER)==7 && classify(L"::{X}",L"x",0)==9,L"目录或系统图标识别错误");
    Desktop d;Icon i{};i.key=L"Excel.exe";i.attrs=SFGAO_FILESYSTEM;
    Settings s=defaults();require(d.groupOf(i,s)==0,L"未启用时发生自动分组");
    s.automatic=true;require(d.groupOf(i,s)==1,L"自动分组错误");
    s.assigned[i.key]=100;require(d.groupOf(i,s)==100,L"手动分组未优先");
    s.assigned[i.key]=0;require(d.groupOf(i,s)==0,L"移出分组无效");
    s.assigned.erase(i.key); require(d.groupOf(i,s)==1,L"恢复自动分类失败");
    passed("nine automatic classes, manual assignment, exclusion and reclassification");
}
void appearance() {
    using namespace Gdiplus;
    Bitmap bitmap(200,150,PixelFormat32bppPARGB);
    layout::Group g{100,L"工作",L"",3000,3000,2,RGB(255,64,16),RGB(32,128,224),0,4};
    auto sample=[&](int x,int y){Color c;bitmap.GetPixel(x,y,&c);return c;};
    for(int transparency:{0,50,100}) {
        g.transparency=transparency;
        Frames::draw(bitmap,{0,0,200,150},g,96);
        Color body=sample(100,100),edge=sample(2,70);
        require(body.GetA()==MulDiv(100-transparency,255,100),L"背景透明度像素错误");
        if(!transparency)require(body.GetR()==32 && body.GetG()==128 && body.GetB()==224,L"背景颜色像素错误");
        require(edge.GetA()==255 && edge.GetR()==255 && edge.GetG()==64 && edge.GetB()==16,L"边框颜色像素错误");
    }
    g.borderWidth=0; Frames::draw(bitmap,{0,0,200,150},g,96);
    require(sample(2,70).GetA()==0,L"隐藏边框失败");
    int glyphPixels=0;
    for(int y=1;y<28;++y) for(int x=8;x<150;++x) if(sample(x,y).GetA()>150)++glyphPixels;
    require(glyphPixels>8,L"透明背景上没有绘制分组名称");
    passed("rendered pixels: exact fill/border colors, 0/50/100% transparency, hidden border and visible title");
}
void applicationIcon(){
    for(int dpi:{96,120,144,192}){
        for(int id:{ID_PLUS_ICON,ID_SYNC_ICON,ID_GEAR_ICON,ID_GITHUB_ICON}){
            int size=MulDiv(id==ID_GITHUB_ICON?15:id==ID_GEAR_ICON?24:22,dpi,96);
            Gdiplus::Bitmap bmp(size,size,PixelFormat32bppARGB);
            {
                Gdiplus::Graphics graphics(&bmp);graphics.Clear(Gdiplus::Color(0,0,0,0));
                graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                theme::toolbarGlyph(graphics,id,0,0,float(size),Gdiplus::Color(255,65,84,106));
            }
            int coverage=0,edge=0,peak=0;
            for(int y=0;y<size;++y)for(int x=0;x<size;++x){
                Gdiplus::Color pixel;bmp.GetPixel(x,y,&pixel);
                coverage+=pixel.GetA();peak=std::max(peak,int(pixel.GetA()));
                edge+=pixel.GetA()>0 && pixel.GetA()<240;
            }
            if(peak<110 || edge==0 || coverage<size*size*5 || coverage>size*size*240)
                throw Error{L"SVG 渲染异常：资源 "+std::to_wstring(id)+L"，DPI "+std::to_wstring(dpi)+L"，覆盖值 "+std::to_wstring(coverage)+L"，最大像素覆盖 "+std::to_wstring(peak)};
        }
    }
    passed("all four SVG toolbar paths rendered at 100%, 125%, 150% and 200% with antialiased contours");
    auto instance=GetModuleHandleW(nullptr);
    auto resource=FindResourceW(instance,MAKEINTRESOURCEW(ID_ICON),RT_GROUP_ICON);
    require(resource!=nullptr,L"缺少应用图标资源");
    auto bytes=static_cast<const BYTE*>(LockResource(LoadResource(instance,resource)));
    int count=bytes[4]|(bytes[5]<<8);
    require(count==10 && SizeofResource(instance,resource)>=6+14u*count,L"图标尺寸目录不完整");
    for(int i=0;i<count;++i){
        int side=bytes[6+14*i]?bytes[6+14*i]:256;
        auto icon=static_cast<HICON>(LoadImageW(instance,MAKEINTRESOURCEW(ID_ICON),IMAGE_ICON,side,side,0));
        require(icon!=nullptr,L"Windows 无法加载图标");
        BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth=side;bi.bmiHeader.biHeight=-side;
        bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;void* pixels=nullptr;
        auto dc=CreateCompatibleDC(nullptr);auto bitmap=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&pixels,nullptr,0);
        auto old=SelectObject(dc,bitmap);RECT box{0,0,side,side};FillRect(dc,&box,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        bool drawn=DrawIconEx(dc,0,0,icon,side,side,0,nullptr,DI_NORMAL);GdiFlush();
        int blue=0,amber=0;auto colors=static_cast<RGBQUAD*>(pixels);
        for(int j=0;j<side*side;++j){auto p=colors[j];if(p.rgbBlue>p.rgbRed+65)++blue;if(p.rgbRed>200 && p.rgbGreen>75 && p.rgbBlue<100)++amber;}
        bool corner=colors[0].rgbRed==255 && colors[0].rgbBlue==255;
        SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);DestroyIcon(icon);
        require(drawn && corner && blue>side*side/12 && amber>side*side/100,L"嵌入图标透明区域或蓝橙识别色异常");
    }
    passed("ten native icon resources, 16-256 px, transparent corners, visible blue container and amber tile");
}
struct TestFile {
    wstring name;
    explicit TestFile(const wchar_t* suffix):name(L"test-"+std::to_wstring(GetCurrentProcessId())+suffix){}
    ~TestFile(){DeleteFileW(store::path(name.c_str()).c_str());}
};
void storage() {
    TestFile file(L"-settings.bin");
    auto s=defaults();s.automatic=true;s.active=true;
    layout::Group g{100,L"绘图 / 工作 ✓",L"display",7034,2987,4,RGB(5,45,200),RGB(100,30,20),73,4};
    s.groups.push_back(g);s.assigned[L"图标.lnk"]=100;
    s.groups.back().order={L"乙.lnk",L"甲.lnk"};
    store::save(s,file.name.c_str()); auto read=store::load(file.name.c_str());auto& v=read.groups.back();
    require(read.automatic && read.active && read.assigned==s.assigned && v.name==g.name && v.monitor==g.monitor &&
        v.x==g.x && v.y==g.y && v.columns==g.columns && v.border==g.border && v.background==g.background &&
        v.transparency==73 && v.borderWidth==4 && v.order==s.groups.back().order,L"布局保存读取不一致");
    store::Bytes legacy;legacy.put(0x31415344);legacy.put(1);legacy.put(1);legacy.put(static_cast<int>(s.groups.size()));
    for(auto& previous:s.groups){legacy.put(previous.id);legacy.put(previous.name);legacy.put(previous.monitor);
        for(int field:{previous.x,previous.y,previous.columns,previous.border,previous.background,previous.transparency,previous.borderWidth})legacy.put(field);}
    legacy.put(1);legacy.put(wstring(L"图标.lnk"));legacy.put(100);legacy.save(file.name.c_str());
    auto migrated=store::load(file.name.c_str());
    require(migrated.assigned==s.assigned && migrated.groups.back().name==g.name && migrated.groups.back().order.empty(),L"旧布局迁移失败");
    store::Bytes v2;v2.put(0x32415344);v2.put(1);v2.put(1);v2.put(static_cast<int>(s.groups.size()));
    for(auto& old:s.groups){v2.put(old.id);v2.put(old.name);v2.put(old.monitor);
        for(int n:{old.x,old.y,old.columns,old.border,old.background,old.transparency,old.borderWidth})v2.put(n);
        v2.put(static_cast<int>(old.order.size()));for(auto& key:old.order)v2.put(key);}
    v2.put(1);v2.put(wstring(L"图标.lnk"));v2.put(100);v2.save(file.name.c_str());
    auto upgraded=store::load(file.name.c_str());
    require(!upgraded.commonStyle && upgraded.groups.back().order==s.groups.back().order && upgraded.groups.back().rows==1,L"v2 迁移丢失顺序");
    s.styleAll({RGB(21,30,40),RGB(120,130,140),35,6});s.groups.back().rows=5;s.groups.back().explicitGrid=true;
    s.groups.erase(s.groups.begin());store::save(s,file.name.c_str());read=store::load(file.name.c_str());
    require(read.groups.size()==s.groups.size() && read.commonStyle && read.commonStyle->width==6 &&
        read.groups.back().x==g.x && read.groups.back().order==s.groups.back().order && read.groups.back().rows==5 &&
        read.groups.back().explicitGrid && read.assigned==s.assigned,L"统一样式、成员或网格持久化错误");
    for(auto& group:read.groups)require(group.background==RGB(120,130,140) && group.transparency==35,L"统一样式漏掉容器");
    Desktop d;Icon icon{};icon.key=L"Excel.exe";icon.attrs=SFGAO_FILESYSTEM;
    require(d.groupOf(icon,read)==0,L"删除的内置容器仍吸收图标");
    passed("v2 migration, deleted built-in group, v3 grid/style round trip with membership, anchor and order preserved");
    store::Bytes broken;broken.put(0);broken.save(file.name.c_str());
    bool rejected=false;try{store::load(file.name.c_str());}catch(const Error&){rejected=true;}
    require(rejected,L"损坏配置未识别");
    passed("Unicode names, anchors, colors, alpha, border width and membership persistence; corrupt file detection");
    passed("saved drag order and backward-compatible v1 layout loading");
}
void delay(int ms) {
    auto until=GetTickCount64()+ms;
    while(GetTickCount64()<until){
        MSG msg;
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        Sleep(20);
    }
}
#include "shell_ui.hpp"
auto findIcon(Desktop& d,const wstring& key){return std::find_if(d.icons.begin(),d.icons.end(),[&](auto& i){return i.key==key;});}
HWND testWindow{};
bool editorSaved{},colorSaved{};
BOOL CALLBACK modalAction(HWND h,LPARAM) {
    if(h==testWindow || !IsWindowVisible(h)) return TRUE;
    if(GetDlgItem(h,706) && GetDlgItem(h,707) && GetDlgItem(h,708)) {
        SetDlgItemInt(h,706,25,FALSE);SetDlgItemInt(h,707,110,FALSE);SetDlgItemInt(h,708,185,FALSE);
        colorSaved=true;PostMessageW(h,WM_COMMAND,IDOK,0);return FALSE;
    }
    if(GetDlgItem(h,GNAME)) {
        if(!IsWindowEnabled(h))return TRUE;
        SetDlgItemTextW(h,GNAME,L"自测 · 设计");
        SetDlgItemTextW(h,ANCHORX,L"51.25");SetDlgItemTextW(h,ANCHORY,L"42.75");
        SetDlgItemTextW(h,COLS,L"2");SetDlgItemTextW(h,BORDERWIDTH,L"3");
        SendDlgItemMessageW(h,ALPHASLIDER,TBM_SETPOS,TRUE,62);
        SendMessageW(h,WM_HSCROLL,0,reinterpret_cast<LPARAM>(GetDlgItem(h,ALPHASLIDER)));
        if(!colorSaved) {PostMessageW(h,WM_COMMAND,BACKGROUND,0);return FALSE;}
        editorSaved=true;PostMessageW(h,WM_COMMAND,IDOK,0);return FALSE;
    }
    wchar_t cls[40]{};GetClassNameW(h,cls,40);
    if(wcscmp(cls,L"#32770")==0 && IsWindowEnabled(h)) {
        PostMessageW(h,WM_COMMAND,GetDlgItem(h,IDYES)?IDYES:IDOK,0);return FALSE;
    }
    return TRUE;
}
void CALLBACK modalTimer(HWND,UINT,UINT_PTR,DWORD){EnumThreadWindows(GetCurrentThreadId(),modalAction,0);}
struct ControlTest {
    HWND h{};
    std::thread ui;
    ControlTest(){
        HANDLE ready=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        ui=std::thread([&,ready]{
            OleInitialize(nullptr);
            h=createControlWindow(GetModuleHandleW(nullptr));testWindow=h;
            if(h)SetTimer(h,800,120,modalTimer);
            SetEvent(ready);
            MSG msg;
            while(h && GetMessageW(&msg,nullptr,0,0)>0)
                if(!IsDialogMessageW(h,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}
            OleUninitialize();
        });
        while(WaitForSingleObject(ready,0)!=WAIT_OBJECT_0)delay(15);
        CloseHandle(ready);
        if(!h){ui.join();throw Error{L"启动控制窗口失败"};}
    }
    ~ControlTest(){PostMessageW(h,WM_COMMAND,EXITAPP,0);while(IsWindow(h))delay(15);ui.join();testWindow=nullptr;}
    void click(int id){
        bool done=false;
        require(SendMessageCallbackW(h,WM_COMMAND,id,0,[](HWND,UINT,ULONG_PTR arg,LRESULT){*reinterpret_cast<bool*>(arg)=true;},
            reinterpret_cast<ULONG_PTR>(&done))!=FALSE,L"测试控制命令投递失败");
        while(!done)delay(15);
    }
};
void rowMenuUi(){
    auto settings=defaults();
    settings.groups.push_back({100,L"右键测试",L"",0,0,2});
    settings.groups.push_back({101,L"第二个容器",L"",0,0,2});
    store::save(settings);
    ControlTest ui;
    HWND list=GetDlgItem(ui.h,ICONS);
    require(ListView_GetItemCount(list)>=3,L"行菜单实测需要三个桌面图标");
    ShowWindow(ui.h,SW_SHOW);SetForegroundWindow(ui.h);
    SetWindowPos(ui.h,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_SHOWWINDOW);
    POINT original{};GetCursorPos(&original);
    struct RestoreCursor{POINT p;~RestoreCursor(){SetCursorPos(p.x,p.y);}} restore{original};
    auto rightClick=[&](HWND target,POINT at){
        ClientToScreen(target,&at);SetCursorPos(at.x,at.y);
        require(WindowFromPoint(at)==target,L"列表被其他窗口遮挡");
        INPUT input[2]{};input[0].type=input[1].type=INPUT_MOUSE;
        input[0].mi.dwFlags=MOUSEEVENTF_RIGHTDOWN;input[1].mi.dwFlags=MOUSEEVENTF_RIGHTUP;
        require(SendInput(2,input,sizeof(INPUT))==2,L"右键输入失败");
    };
    auto rowClick=[&](int row,int col,const wchar_t* cmd){
        RECT r{};require(ListView_GetSubItemRect(list,row,col,LVIR_LABEL,&r),L"获取应用行位置失败");
        rightClick(list,{r.left+8,(r.top+r.bottom)/2});
        ShellTestHost::chooseOpenMenu(ui.h,cmd);
    };
    HWND groups=GetDlgItem(ui.h,GROUPS);
    RECT second{},area{};
    require(SendMessageW(groups,LB_GETITEMRECT,1,reinterpret_cast<LPARAM>(&second))!=LB_ERR,L"找不到第二个容器");
    rightClick(groups,{second.right-8,(second.top+second.bottom)/2});
    ShellTestHost::chooseOpenMenu(ui.h,L"编辑容器…");
    eventually([&]{
        wchar_t name[80]{};
        SendMessageW(groups,LB_GETTEXT,1,reinterpret_cast<LPARAM>(name));
        return wstring(name).find(L"自测 · 设计")==0 && IsWindowEnabled(ui.h);
    },L"右键编辑没有修改指定的容器");
    SendMessageW(ui.h,WM_NEXTDLGCTL,reinterpret_cast<WPARAM>(groups),TRUE);
    PostMessageW(groups,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(groups),-1);
    ShellTestHost::chooseOpenMenu(ui.h,L"删除容器");
    eventually([&]{return SendMessageW(groups,LB_GETCOUNT,0,0)==1 && SendMessageW(groups,LB_GETITEMDATA,0,0)==100;},L"删除容器时改错了目标行");
    auto panel=GetDlgItem(ui.h,GROUPPANEL);
    GetClientRect(panel,&area);POINT blank{8,area.bottom-4};ClientToScreen(panel,&blank);
    PostMessageW(ui.h,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(panel),MAKELPARAM(blank.x,blank.y));delay(200);
    GUITHREADINFO groupInfo{sizeof(groupInfo)};
    require(GetGUIThreadInfo(GetWindowThreadProcessId(groups,nullptr),&groupInfo) && !(groupInfo.flags&GUI_POPUPMENUMODE),L"容器列表空白处弹出了菜单");
    passed("container row menu: edit clicked row, delete keyboard target, preserve neighbor, ignore blank space");
    auto group=[&](int row){wchar_t name[80]{};ListView_GetItemText(list,row,1,name,80);return wstring(name);};
    ListView_SetItemState(list,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    ListView_SetItemState(list,1,LVIS_SELECTED,LVIS_SELECTED);
    rowClick(1,1,L"加入所选容器");
    eventually([&]{return group(0)==L"右键测试" && group(1)==L"右键测试" && group(2)==L"未分组";},L"右键已选行时丢失多选或改错了行");
    rowClick(2,0,L"加入所选容器");
    eventually([&]{return ListView_GetSelectedCount(list)==1 && group(2)==L"右键测试";},L"右键未选行未切换到目标");
    // Open the real Windows keyboard context menu on the remaining selection.
    INPUT key[2]{};key[0].type=key[1].type=INPUT_KEYBOARD;key[0].ki.wVk=key[1].ki.wVk=VK_APPS;
    key[1].ki.dwFlags=KEYEVENTF_KEYUP;require(SendInput(2,key,sizeof(INPUT))==2,L"菜单键输入失败");
    ShellTestHost::chooseOpenMenu(ui.h,L"移出容器");
    eventually([&]{return group(2)==L"未分组" && group(0)==L"右键测试" && group(1)==L"右键测试";},L"键盘菜单处理错误");
    CheckDlgButton(ui.h,AUTOMATIC,BST_CHECKED);ui.click(AUTOMATIC);
    SendMessageW(ui.h,WM_NEXTDLGCTL,reinterpret_cast<WPARAM>(list),TRUE);
    INPUT shortcut[4]{};for(auto& k:shortcut)k.type=INPUT_KEYBOARD;
    shortcut[0].ki.wVk=shortcut[3].ki.wVk=VK_SHIFT;shortcut[1].ki.wVk=shortcut[2].ki.wVk=VK_F10;
    shortcut[2].ki.dwFlags=shortcut[3].ki.dwFlags=KEYEVENTF_KEYUP;
    require(SendInput(4,shortcut,sizeof(INPUT))==4,L"Shift+F10 输入失败");
    ShellTestHost::chooseOpenMenu(ui.h,L"跟随自动分类");
    eventually([&]{auto name=group(2);return !name.empty() && name!=L"未分组" && name!=L"右键测试" && group(1)==L"右键测试";},L"跟随自动分类未更新目标行");
    while(ListView_GetItemCount(list)>3)ListView_DeleteItem(list,3);
    RECT client{};GetClientRect(list,&client);rightClick(list,{10,client.bottom-12});delay(200);
    GUITHREADINFO info{sizeof(info)};
    require(GetGUIThreadInfo(GetWindowThreadProcessId(list,nullptr),&info) && !(info.flags&GUI_POPUPMENUMODE),L"列表空白处不应显示行菜单");
    passed("native row context menu: both columns, multi-selection, unselected target, Apps key, Shift+F10, all three actions and blank space");
}
// Use the actual Explorer icon as the drag source. Hit-test its accessible name
// and the receiving window before sending input, and restore the desktop view.
void dragIcon(Desktop& d,Icon& icon,layout::Point destination,const vector<wstring>& also={}) {
    POINT saved{};GetCursorPos(&saved);
    struct MouseRestore {
        POINT cursor;ComPtr<IShellDispatch4> shell;bool shown=false,down=false;
        ~MouseRestore(){
            if(down){INPUT keys[2]{};keys[0].type=keys[1].type=INPUT_KEYBOARD;
                keys[0].ki.wVk=keys[1].ki.wVk=VK_ESCAPE;keys[1].ki.dwFlags=KEYEVENTF_KEYUP;SendInput(2,keys,sizeof(INPUT));
                INPUT up{};up.type=INPUT_MOUSE;up.mi.dwFlags=MOUSEEVENTF_LEFTUP;SendInput(1,&up,sizeof(INPUT));delay(200);}
            SetCursorPos(cursor.x,cursor.y);if(shown && shell)shell->ToggleDesktop();
        }
    } reset{saved,{}};
    POINT origin{icon.current.x,icon.current.y},dest{destination.x,destination.y};
    ClientToScreen(d.window,&origin);ClientToScreen(d.window,&dest);
    auto isSurface=[&](){wchar_t cls[80]{};GetClassNameW(WindowFromPoint(dest),cls,80);return wcscmp(cls,L"DeskAnchor.Drop")==0;};
    if(WindowFromPoint({origin.x+d.cell.x/2,origin.y+12})!=d.window || (!isSurface() && WindowFromPoint(dest)!=d.window)){
        check(CoCreateInstance(CLSID_Shell,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&reset.shell)),L"无法打开桌面视图");
        check(reset.shell->ToggleDesktop(),L"无法显示桌面");reset.shown=true;delay(500);
    }
    POINT src{};bool found=false;
    ComPtr<IAccessible> root;
    if(SUCCEEDED(AccessibleObjectFromWindow(d.window,OBJID_CLIENT,IID_IAccessible,reinterpret_cast<void**>(root.GetAddressOf())))){
        long count=0;root->get_accChildCount(&count);
        for(long k=1;k<=count;++k){
            VARIANT child{};child.vt=VT_I4;child.lVal=k;BSTR name=nullptr;
            bool match=SUCCEEDED(root->get_accName(child,&name)) && name && icon.name==name;
            SysFreeString(name);if(!match)continue;
            long x=0,y=0,w=0,h=0;
            if(SUCCEEDED(root->accLocation(&x,&y,&w,&h,child))){
                POINT p{x+w/2,y+std::min<long>(h/3,30)};
                if(WindowFromPoint(p)==d.window){src=p;found=true;}
            }
            break;
        }
    }
    vector<int> xs{d.cell.x/2},ys{d.cell.y/4};
    for(int x=4;x<d.cell.x;x+=8)xs.push_back(x);
    for(int y=4;y<d.cell.y;y+=8)ys.push_back(y);
    for(int y:ys)for(int x:xs) {
        if(found)break;
        POINT p{origin.x+x,origin.y+y};
        if(WindowFromPoint(p)!=d.window)continue;
        ComPtr<IAccessible> a;VARIANT child{};BSTR name=nullptr;
        if(SUCCEEDED(AccessibleObjectFromPoint(p,&a,&child)) && a &&
           SUCCEEDED(a->get_accName(child,&name)) && name && icon.name==name){src=p;found=true;}
        SysFreeString(name);VariantClear(&child);
    }
    if(!found) {
        POINT test{origin.x+d.cell.x/2,origin.y+d.cell.y/4};
        wchar_t cls[80]{};GetClassNameW(WindowFromPoint(test),cls,80);
        auto actual=Desktop::read();auto live=findIcon(actual,icon.key);
        fprintf(stderr,"Source hit=%ls old=%d,%d current=%d,%d toggled=%d\n",cls,icon.current.x,icon.current.y,
            live==actual.icons.end()?-1:live->current.x,live==actual.icons.end()?-1:live->current.y,reset.shown);
        require(false,L"无法命中临时测试图标");
    }
    require(isSurface() || WindowFromPoint(dest)==d.window,L"拖放位置被其他窗口遮挡");
    ComPtr<IShellView> shell;check(d.view.As(&shell),L"选择测试图标失败");
    if(!also.empty())check(shell->SelectItem(icon.pidl.get(),SVSI_DESELECTOTHERS|SVSI_SELECT|SVSI_FOCUSED),L"选择拖动源失败");
    for(auto& key:also){auto it=findIcon(d,key);require(it!=d.icons.end(),L"多选测试图标不存在");
        check(shell->SelectItem(it->pidl.get(),SVSI_SELECT),L"多选拖动源失败");}
    SetCursorPos(src.x,src.y);delay(100);
    INPUT input{};input.type=INPUT_MOUSE;input.mi.dwFlags=MOUSEEVENTF_LEFTDOWN;
    require(SendInput(1,&input,sizeof(input))==1,L"测试拖动未开始");reset.down=true;delay(100);
    require(WindowFromPoint(src)==d.window,L"尚未移动鼠标，容器就拦截了图标点击");
    SetCursorPos(src.x+9,src.y+6);delay(160);
    for(int i=1;i<=14;++i){SetCursorPos(src.x+(dest.x-src.x)*i/14,src.y+(dest.y-src.y)*i/14);delay(55);}
    bool entered=false;
    for(int tick=0;tick<40 && !entered;++tick){
        delay(80);auto hit=WindowFromPoint(dest);entered=isSurface() && GetPropW(hit,L"DeskAnchor.DragOver");
        if(!entered && tick%5==2){SetCursorPos(dest.x+1,dest.y);delay(30);SetCursorPos(dest.x,dest.y);}
    }
    if(!entered){
        wchar_t name[100]{};GetClassNameW(WindowFromPoint(dest),name,100);
        fprintf(stderr,"Unexpected hit: %ls\n",name);
        require(false,L"松手前未收到容器的原生 OLE 拖入事件");
    }
    input.mi.dwFlags=MOUSEEVENTF_LEFTUP;require(SendInput(1,&input,sizeof(input))==1,L"测试松手失败");reset.down=false;
    delay(1500);
}
void gridInteractions(ControlTest& ui,const wstring& first,int group) {
    struct TemporaryIcons {
        vector<wstring> paths;
        ~TemporaryIcons(){for(auto& p:paths){DeleteFileW(p.c_str());SHChangeNotify(SHCNE_DELETE,SHCNF_PATHW,p.c_str(),nullptr);}}
        void create(const wstring& path){
            HANDLE f=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
            require(f!=INVALID_HANDLE_VALUE,L"创建多选测试图标失败");CloseHandle(f);paths.push_back(path);
            SHChangeNotify(SHCNE_CREATE,SHCNF_PATHW,path.c_str(),nullptr);
        }
    } temp;
    wstring a=first+L"-A.txt",b=first+L"-B.txt";temp.create(a);temp.create(b);
    delay(1200);ui.click(REFRESH);
    auto d=Desktop::read();auto i=findIcon(d,a);require(i!=d.icons.end(),L"多选图标不可见");
    auto origin=findIcon(d,first)->current;
    dragIcon(d,*i,{origin.x+d.cell.x/2,origin.y+d.cell.y/2},{b});
    auto saved=store::load();
    require(saved.assigned.at(a)==group && saved.assigned.at(b)==group,L"多选拖放没有整批加入容器");
    auto verify=[&]() {
        d=Desktop::read();auto p=d.plan(saved);
        for(auto& m:p.moves)require(d.icons[m.index].current.x==m.to.x && d.icons[m.index].current.y==m.to.y,L"实际网格布局有错位");
        return p;
    };
    auto p=verify();
    auto f=p.frames[0];require(f.members==3 && f.columns==2 && p.moves.size()==3,L"容器没有自动换行");
    require(d.icons[p.moves[2].index].key==first,L"插入已有单元格时顺序错误");
    auto front=p.moves[0].to;
    dragIcon(d,*findIcon(d,first),{front.x+d.cell.x/2,front.y+d.cell.y/2});
    saved=store::load();p=verify();require(d.icons[p.moves[0].index].key==first,L"组内拖动没有更新顺序");
    passed("real multi-icon drop on an occupied cell, row wrapping, exact grid coordinates and in-place reorder");
    ui.click(NEWGROUP);saved=store::load();p=verify();
    auto other=std::find_if(p.frames.begin(),p.frames.end(),[&](auto& v){return v.group!=group;});
    require(other!=p.frames.end(),L"第二个空容器缺失");int second=other->group;
    dragIcon(d,*findIcon(d,a),{other->rect.x+25,other->rect.y+55});
    saved=store::load();p=verify();
    require(saved.assigned.at(a)==second && p.frames[0].members==2 && p.frames[1].members==1,L"跨容器移动或源容器补位失败");
    passed("real cross-container drop and compacted source grid");
    auto target=std::find_if(p.frames.begin(),p.frames.end(),[&](auto& f){return f.group==second;});
    POINT where{target->rect.x,target->rect.y};ClientToScreen(d.window,&where);
    HWND title=nullptr;
    for(HWND w=nullptr;(w=FindWindowExW(d.window,w,L"DeskAnchor.Drop",nullptr));){
        RECT r{};GetWindowRect(w,&r);if(r.left==where.x && r.top==where.y){title=w;break;}
    }
    require(title!=nullptr,L"未找到容器标题窗口");
    ComPtr<IShellDispatch4> shell;
    POINT start{where.x+18,where.y+10},cursor{};GetCursorPos(&cursor);
    bool reveal=WindowFromPoint(start)!=title;
    if(reveal){check(CoCreateInstance(CLSID_Shell,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&shell)),L"显示测试容器失败");
        shell->ToggleDesktop();delay(550);}
    if(WindowFromPoint(start)!=title){if(reveal)shell->ToggleDesktop();throw Error{L"标题被其他窗口遮挡"};}
    SetCursorPos(start.x,start.y);delay(100);INPUT button{};button.type=INPUT_MOUSE;button.mi.dwFlags=MOUSEEVENTF_LEFTDOWN;
    SendInput(1,&button,sizeof(button));delay(120);
    for(int n=1;n<=7;++n){SetCursorPos(start.x+n*15,start.y+n*8);delay(45);}
    button.mi.dwFlags=MOUSEEVENTF_LEFTUP;SendInput(1,&button,sizeof(button));delay(900);
    SetCursorPos(cursor.x,cursor.y);if(reveal)shell->ToggleDesktop();
    saved=store::load();
    auto shifted=std::find_if(saved.groups.begin(),saved.groups.end(),[&](auto& g){return g.id==second;});
    require(shifted!=saved.groups.end() && (shifted->x!=5125 || shifted->y!=4275),L"标题拖动未保存新的比例锚点");
    verify();
    passed("title-bar gesture updates the proportional anchor and moves the grid together");
}
void controls(const wstring& key) {
    ControlTest ui;HWND list=GetDlgItem(ui.h,ICONS);
    // Exclude existing desktop items before exercising automatic assignment.
    ListView_SetItemState(list,-1,LVIS_SELECTED,LVIS_SELECTED);ui.click(EXCLUDE);
    ListView_SetItemState(list,-1,0,LVIS_SELECTED);
    auto d=Desktop::read();auto item=findIcon(d,key);
    require(item!=d.icons.end(),L"界面测试图标不存在");
    int row=static_cast<int>(item-d.icons.begin());
    ListView_SetItemState(list,row,LVIS_SELECTED,LVIS_SELECTED);
    ui.click(NEWGROUP);
    require(editorSaved && colorSaved,L"分组编辑器或颜色选择器没有提交");
    auto empty=store::load();auto blank=d.plan(empty);
    require(empty.active && blank.frames.size()==1 && blank.moves.empty(),L"独立创建的空容器没有立即显示");
    auto r=blank.frames[0].rect;
    dragIcon(d,*item,{r.x+r.w/2,r.y+r.h/2});
    auto afterDrop=store::load();
    require(afterDrop.assigned.count(key) && afterDrop.assigned.at(key)==blank.frames[0].group,L"Explorer 拖入空容器没有保存成员");
    passed("real Explorer mouse drag into a newly created empty desktop container, immediate persistence");
    gridInteractions(ui,key,blank.frames[0].group);
    delay(850);ui.click(REFRESH);
    CheckDlgButton(ui.h,AUTOMATIC,BST_CHECKED);ui.click(AUTOMATIC);
    ui.click(APPLY);
    auto saved=store::load();
    require(saved.active && saved.automatic && saved.assigned.at(key)>=100,L"界面应用失败");
    auto g=std::find_if(saved.groups.begin(),saved.groups.end(),[&](auto& v){return v.id==saved.assigned.at(key);});
    require(g!=saved.groups.end() && g->name==L"自测 · 设计" && g->background==RGB(25,110,185) && g->transparency==62 &&
        g->borderWidth==3 && g->columns==2 && g->x==5125 && g->y==4275,L"编辑器输出与输入不一致");
    passed("control window: multiselect, create, name, native color chooser, transparency, border and apply");
    auto p=d.plan(saved);require(p.fits && p.moves.size()==1,L"手动覆盖没有隔离原有图标");
    auto m=p.moves[0]; d=Desktop::read();
    auto isAt=[&](layout::Point pos){auto at=findIcon(d,key);return at!=d.icons.end() && at->current.x==pos.x && at->current.y==pos.y;};
    require(isAt(m.to),L"应用按钮没有定位实际图标");
    auto wrong=m;wrong.to.x+=15;wrong.to.y+=13;d.move({wrong});
    SendMessageW(ui.h,WM_DISPLAYCHANGE,32,MAKELPARAM(1920,1080));
    delay(2800);d=Desktop::read();require(isAt(m.to),L"显示变化事件没有恢复分组");
    passed("display-change message, debounced restore and late Explorer recheck");
    wstring added=key+L".url";
    HANDLE file=CreateFileW(added.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(file!=INVALID_HANDLE_VALUE,L"创建自动分类测试快捷方式失败");
    const char data[]="[InternetShortcut]\r\nURL=steam://rungameid/0\r\n";
    DWORD wrote=0;WriteFile(file,data,sizeof(data)-1,&wrote,nullptr);CloseHandle(file);
    bool autoPlaced=false;
    try {
        SHChangeNotify(SHCNE_CREATE,SHCNF_PATHW,added.c_str(),nullptr);
        for(int k=0;k<15 && !autoPlaced;++k){
            delay(250);d=Desktop::read();auto addedIcon=findIcon(d,added);if(addedIcon==d.icons.end())continue;
            require(d.groupOf(*addedIcon,saved)==3,L"游戏快捷方式未识别");
            auto plan=d.plan(saved);
            for(auto move:plan.moves) if(d.icons[move.index].key==added)
                autoPlaced=move.to.x==addedIcon->current.x && move.to.y==addedIcon->current.y;
        }
    }catch(...){DeleteFileW(added.c_str());throw;}
    DeleteFileW(added.c_str());SHChangeNotify(SHCNE_DELETE,SHCNF_PATHW,added.c_str(),nullptr);
    require(autoPlaced,L"新图标没有自动进入游戏分组");
    passed("actual new Steam URL shortcut automatically classified and placed from shell notification");
    ui.click(PAUSEFIX);require(!store::load().active,L"暂停固定未保存");
    ShowWindow(ui.h,SW_SHOWMINIMIZED);delay(150);require(!IsWindowVisible(ui.h),L"最小化到托盘失败");
    SendMessageW(ui.h,WM_APP+2,1,WM_LBUTTONDBLCLK);require(IsWindowVisible(ui.h),L"托盘恢复失败");
    ui.click(RESTORE);
    require(field(ui.h,STATUS).find(L"已还原")!=wstring::npos,L"界面撤销失败");
    passed("pause, tray minimize/restore and undo through control window");
}
void live() {
    Desktop before=Desktop::read();DWORD flags{};
    check(before.view->GetCurrentFolderFlags(&flags),L"无法读取桌面排列选项");
    auto autoSettings=defaults(); autoSettings.automatic=true;
    auto dry=before.plan(autoSettings);
    printf("Desktop: %zu icons, %zu display(s), spacing %d x %d, flags 0x%lx, auto plan fits=%d, groups=%zu\n",
        before.icons.size(),before.screens.size(),before.cell.x,before.cell.y,flags,dry.fits,dry.frames.size());
    TestFile backup(L"-undo.bin"),original(L"-original.bin");
    store::backup(before,flags,original.name.c_str());
    PWSTR dir=nullptr; check(SHGetKnownFolderPath(FOLDERID_Desktop,0,nullptr,&dir),L"桌面路径不可用");
    wstring path=wstring(dir)+L"\\DeskAnchor-test-"+std::to_wstring(GetCurrentProcessId())+L".txt";CoTaskMemFree(dir);
    HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(file!=INVALID_HANDLE_VALUE,L"创建临时测试图标失败");CloseHandle(file);
    std::exception_ptr failure;
    try {
        SHChangeNotify(SHCNE_CREATE,SHCNF_PATHW,path.c_str(),nullptr);
        Desktop d;
        for(int tries=0;tries<20;++tries){delay(150);d=Desktop::read();if(findIcon(d,path)!=d.icons.end())break;}
        auto icon=findIcon(d,path); require(icon!=d.icons.end(),L"临时图标未出现在桌面");
        auto initial=icon->current;
        auto s=defaults();s.groups.push_back({100,L"外观自测",L"",5300,4100,1});s.assigned[path]=100;
        auto p=d.plan(s);require(p.fits && p.moves.size()==1,L"临时分组无法摆放");
        store::backup(d,flags,backup.name.c_str());
        check(d.view->SetCurrentFolderFlags(store::gridFlags,0),L"关闭网格排列失败");
        Frames f; f.update(d,s,p);
        auto to=p.moves.front().to;
        d.move(p.moves); delay(300);
        auto actual=Desktop::read();auto moved=findIcon(actual,path);
        require(moved!=actual.icons.end(),L"图标移动后丢失");
        printf("Position: target %d,%d; Explorer %d,%d\n",to.x,to.y,moved->current.x,moved->current.y);
        require(moved->current.x==to.x && moved->current.y==to.y,L"Explorer 图标位置与分组目标不一致");
        passed("live Explorer positioning and named desktop layer creation");
        auto& style=s.groups.back();style.name=L"自测改名";style.border=RGB(255,0,5);style.background=RGB(30,145,100);
        style.borderWidth=5;style.transparency=0;f.update(d,s,p);
        style.transparency=100;style.borderWidth=0;f.update(d,s,p);f.clear();
        passed("live layer redraw with renamed group, colors, border widths and both alpha endpoints");
        store::restore(actual,backup.name.c_str());delay(300);
        auto restored=Desktop::read();auto at=findIcon(restored,path);
        require(at!=restored.icons.end() && at->current.x==initial.x && at->current.y==initial.y,L"测试图标没有恢复原位");
        passed("undo original position and desktop arrangement flags");
        controls(path);
    } catch(...) {failure=std::current_exception();}
    require(DeleteFileW(path.c_str())!=FALSE,L"无法删除临时图标"); SHChangeNotify(SHCNE_DELETE,SHCNF_PATHW,path.c_str(),nullptr); delay(600);
    auto compare=[&](Desktop& d){
        DWORD now=0;check(d.view->GetCurrentFolderFlags(&now),L"无法验证桌面选项");
        if((now&store::gridFlags)!=(flags&store::gridFlags))return false;
        for(auto& i:before.icons){auto j=findIcon(d,i.key);if(j==d.icons.end() || j->current.x!=i.current.x || j->current.y!=i.current.y)return false;}
        return findIcon(d,path)==d.icons.end();
    };
    auto final=Desktop::read();
    if(!compare(final)){store::restore(final,original.name.c_str());delay(500);final=Desktop::read();}
    require(compare(final),L"原桌面图标位置或排列选项发生变化");
    passed("temporary icon removed; all pre-existing icon positions and arrangement flags verified");
    if(failure)std::rethrow_exception(failure);
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc>=3 && wcscmp(argv[1],L"--test-host")==0)return testHost(argv[2]);
    SetConsoleOutputCP(CP_UTF8);
    if(FAILED(OleInitialize(nullptr))) return 1;
    Gdiplus::GdiplusStartupInput input;ULONG_PTR token{};Gdiplus::GdiplusStartup(&token,&input,nullptr);
    WNDCLASSW wc{};wc.lpfnWndProc=Frames::proc;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"DeskAnchor.Frame";RegisterClassW(&wc);
    int result=0;
    store::directoryName=L"DeskAnchor-Test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    try {geometry();reducedResolution();classification();appearance();applicationIcon();storage();updateChecks();changeCounts();installerIntegration();
        if(argc==2 && wcscmp(argv[1],L"--update-live")==0){
            auto latest=updates::fetch({0,0,0});
            require(latest.state==updates::State::available,L"WinHTTP 未能找到官方安装包");
            printf("PASS live WinHTTP stable release and MSI: %ls\n",latest.version.c_str());
            auto local=updates::fetch();
            require(local.state==updates::State::ahead || local.state==updates::State::current || local.state==updates::State::available,L"当前版本在线检查失败");
            printf("PASS installed %ls, latest %ls\n",updates::label(updates::installed).c_str(),local.version.c_str());
            updateButtonUi(local);
        }
        if(argc==2 && wcscmp(argv[1],L"--row-menu")==0)rowMenuUi();
        if(argc==2 && wcscmp(argv[1],L"--panel-ui")==0)panelUi();
        if(argc==2 && wcscmp(argv[1],L"--update-handoff")==0)updateHandoffUi();
        if(argc==2 && wcscmp(argv[1],L"--live")==0)live();
        if(argc==2 && wcscmp(argv[1],L"--shell-ui")==0)shellUi();}
    catch(const Error& e){char message[2048]{};WideCharToMultiByte(CP_UTF8,0,e.message.c_str(),-1,message,sizeof(message),nullptr,nullptr);
        fprintf(stderr,"FAIL: %s\n",message);result=1;}
    catch(const std::exception& e){fprintf(stderr,"FAIL: %s\n",e.what());result=1;}
    for(auto file:{L"layout.bin",L"previous.bin"}) DeleteFileW(store::path(file).c_str());
    auto dir=store::path(L"");RemoveDirectoryW(dir.c_str());
    Gdiplus::GdiplusShutdown(token);OleUninitialize();return result;
}
