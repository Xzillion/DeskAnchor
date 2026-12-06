// Included by check.cpp after the common test helpers.
template<class Predicate> void eventually(Predicate ready,const wchar_t* failure) {
    for(int n=0;n<160;++n){if(ready())return;delay(50);}
    throw Error{failure};
}
struct ShellTestHost {
    wstring key=L"Software\\"+store::directoryName;
    HKEY root{};
    HANDLE server{};
    DWORD pid{};
    HWND main{};
    ShellTestHost(){
        Integration::registry(RegCreateKeyExW(HKEY_CURRENT_USER,key.c_str(),0,nullptr,0,KEY_ALL_ACCESS,nullptr,&root,nullptr));
    }
    ~ShellTestHost(){
        if(server){
            if(IsWindow(main))PostMessageW(main,WM_COMMAND,EXITAPP,0);
            if(WaitForSingleObject(server,3000)==WAIT_TIMEOUT){TerminateProcess(server,1);WaitForSingleObject(server,2000);}
            CloseHandle(server);
        }
        RegCloseKey(root);RegDeleteTreeW(HKEY_CURRENT_USER,key.c_str());
        DeleteFileW(store::path(L"DeskAnchor.lnk").c_str());
    }
    void launch(const wchar_t* mode,bool first=false){
        auto exe=Integration::executable();
        wstring args=L"\""+exe+L"\" --test-host "+store::directoryName+L" "+mode;
        STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
        require(CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi),L"测试进程启动失败");
        CloseHandle(pi.hThread);
        if(first){server=pi.hProcess;pid=pi.dwProcessId;return;}
        DWORD code=1;
        bool done=WaitForSingleObject(pi.hProcess,8000)==WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess,&code);
        CloseHandle(pi.hProcess);require(done && code==0,L"唤起运行实例失败");
    }
    HWND window(const wchar_t* title){
        HWND h=nullptr;DWORD process=0;
        while((h=FindWindowExW(nullptr,h,L"#32770",title))){GetWindowThreadProcessId(h,&process);if(process==pid)return h;}
        return nullptr;
    }
    HWND modal(int command,const wchar_t* title){
        PostMessageW(main,WM_COMMAND,command,0);HWND result{};
        eventually([&]{result=window(title);return result && IsWindowVisible(result);},L"未显示预期对话框");
        return result;
    }
    void selectMenu(int controlId,const wchar_t* itemName){
        HWND sender=GetDlgItem(main,controlId);
        require(sender && IsWindowEnabled(sender),L"缺少可用的菜单入口");
        PostMessageW(sender,BM_CLICK,0,0);
        chooseOpenMenu(main,itemName);
    }
    static void chooseOpenMenu(HWND main,const wchar_t* itemName){
        ComPtr<IAccessible> accessible;
        HWND popup{};
        long count=0;
        eventually([&]{
            popup=windowForThread(GetWindowThreadProcessId(main,nullptr),L"#32768");
            return popup && IsWindowVisible(popup) &&
                SUCCEEDED(AccessibleObjectFromWindow(popup,OBJID_CLIENT,IID_IAccessible,reinterpret_cast<void**>(accessible.ReleaseAndGetAddressOf()))) &&
                accessible && SUCCEEDED(accessible->get_accChildCount(&count)) && count>0;
        },(L"操作菜单未显示："+wstring(itemName)).c_str());
        for(long i=1;i<=count;++i){
            VARIANT item{};item.vt=VT_I4;item.lVal=i;
            BSTR name{};accessible->get_accName(item,&name);
            bool match=name && wstring(name)==itemName;SysFreeString(name);
            if(match){
                check(accessible->accDoDefaultAction(item),L"执行操作菜单失败");
                eventually([&]{return !IsWindowVisible(popup);},L"选择命令后菜单没有关闭");
                return;
            }
        }
        throw Error{L"找不到菜单项："+wstring(itemName)};
    }
    void closeDialog(HWND h,int result){
        PostMessageW(h,WM_COMMAND,result,0);eventually([&]{return !IsWindow(h) && IsWindowEnabled(main);},L"对话框没有关闭");
    }
    void contextAction(HWND zone,int child){
        RECT rect{};GetWindowRect(zone,&rect);
        PostMessageW(zone,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(zone),MAKELPARAM(rect.left+8,rect.top+8));
        auto thread=GetWindowThreadProcessId(zone,nullptr);
        GUITHREADINFO info{sizeof(info)};
        eventually([&]{return GetGUIThreadInfo(thread,&info) && (info.flags&GUI_POPUPMENUMODE);},L"容器右键菜单没有打开");
        HWND popup=nullptr;
        eventually([&]{popup=windowForThread(thread,L"#32768");return popup!=nullptr;},L"未找到原生菜单窗口");
        ComPtr<IAccessible> accessible;
        check(AccessibleObjectFromWindow(popup,OBJID_CLIENT,IID_IAccessible,reinterpret_cast<void**>(accessible.GetAddressOf())),L"无法访问原生菜单");
        VARIANT item{};item.vt=VT_I4;item.lVal=child;
        BSTR name{};accessible->get_accName(item,&name);
        bool expected=name && wstring(name).find(child==1?L"调整行列":L"删除容器")!=wstring::npos;
        SysFreeString(name);require(expected,L"右键菜单项目错误");
        check(accessible->accDoDefaultAction(item),L"无法执行菜单命令");
    }
    static HWND windowForThread(DWORD thread,const wchar_t* cls){
        HWND w=nullptr;
        while((w=FindWindowExW(nullptr,w,cls,nullptr)))if(GetWindowThreadProcessId(w,nullptr)==thread)return w;
        return nullptr;
    }
};
int testHost(const wstring& dir){
    if(dir.rfind(L"DeskAnchor-Test-",0)!=0 || dir.find_first_not_of(L"0123456789-",16)!=wstring::npos)return 2;
    store::directoryName=dir;HKEY root{};
    auto key=L"Software\\"+dir;
    if(RegOpenKeyExW(HKEY_CURRENT_USER,key.c_str(),0,KEY_ALL_ACCESS,&root)!=ERROR_SUCCESS)return 2;
    useTestIntegration(root,store::path(L""));
    int result=runDeskAnchor(GetModuleHandleW(nullptr),dir);
    RegCloseKey(root);return result;
}
void updateButtonUi(const updates::Result& expected){
    auto settings=defaults();settings.groups.push_back({100,L"测试容器",L"",0,0,2});store::save(settings);
    ShellTestHost host;host.launch(L"",true);
    eventually([&]{host.main=host.window(L"桌面分组");return host.main && IsWindowVisible(host.main);},L"未找到测试主窗口");
    HWND groups=GetDlgItem(host.main,GROUPS);
    PostMessageW(groups,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(groups),-1);
    ShellTestHost::chooseOpenMenu(host.main,L"编辑容器…");
    HWND editor=nullptr;eventually([&]{return (editor=host.window(L"容器设置"))!=nullptr;},L"容器菜单未打开编辑器");
    host.closeDialog(editor,IDCANCEL);
    auto list=GetDlgItem(host.main,ICONS);
    bool hasIcons=SendMessageW(list,LVM_GETITEMCOUNT,0,0)>0;
    if(hasIcons){
        SendMessageW(list,WM_KEYDOWN,VK_HOME,0);
        PostMessageW(list,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(list),-1);
        ShellTestHost::chooseOpenMenu(host.main,L"加入所选容器");
    }
    HWND button=GetDlgItem(host.main,MOREMENU);
    host.selectMenu(MOREMENU,L"检查更新…");
    HWND prompt=nullptr;
    for(int n=0;n<400 && !prompt;++n){delay(100);prompt=host.window(L"DeskAnchor · 检查更新");}
    require(prompt!=nullptr,L"没有显示更新检查结果");
    wchar_t text[160]{};
    SendDlgItemMessageW(host.main,STATUS,WM_GETTEXT,160,reinterpret_cast<LPARAM>(text));
    std::wstring want=expected.state==updates::State::ahead?L"当前版本较新":expected.state==updates::State::current?
        L"已是最新版本":L"发现新版本 "+expected.version;
    bool matched=text==want;
    PostMessageW(prompt,WM_CLOSE,0,0);
    eventually([&]{return !IsWindow(prompt) && IsWindowEnabled(button);},L"无法关闭结果并再次检查");
    require(matched,L"在线更新界面提示与发行版本不符");
    // Applying changes here would move real Explorer icons. Cancel the test draft when exiting.
    PostMessageW(host.main,WM_COMMAND,EXITAPP,0);
    if(hasIcons){
        HWND confirm=nullptr;
        eventually([&]{confirm=GetLastActivePopup(host.main);return confirm && confirm!=host.main && GetDlgItem(confirm,IDYES);},L"未显示退出确认");
        PostMessageW(confirm,WM_COMMAND,IDYES,0);
    }
    require(WaitForSingleObject(host.server,5000)==WAIT_OBJECT_0,L"退出测试窗口失败");
    passed("container and icon menus, selection state, More > Check for updates and result dialog");
}
void shellUi(){
    ShellTestHost host;
    auto before=Desktop::read();DWORD flags{};check(before.view->GetCurrentFolderFlags(&flags),L"无法读取桌面排列选项");
    host.launch(L"--new-container",true);
    eventually([&]{host.main=host.window(L"桌面分组");return host.main && store::load().groups.size()==10;},L"冷启动没有创建空容器");
    require(!IsWindowVisible(host.main),L"右键快建意外弹出管理窗口");
    auto first=store::load().groups.front();
    require(first.id==100 && first.name==L"新容器" && !first.monitor.empty(),L"快建名称或显示器错误");
    auto style=host.modal(UNIFYSTYLE,L"统一容器样式");
    require(SendDlgItemMessageW(style,BORDERWIDTH,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"4")),L"无法输入统一边框宽度");
    SendDlgItemMessageW(style,ALPHASLIDER,TBM_SETPOS,TRUE,63);SendMessageW(style,WM_HSCROLL,0,0);
    host.closeDialog(style,IDOK);
    eventually([&]{return store::load().commonStyle.has_value();},L"统一样式没有保存");
    host.launch(L"--new-container");
    eventually([&]{return store::load().groups.size()==11;},L"后台实例未接收第二次快建");
    auto saved=store::load();auto second=saved.groups[1];
    require(second.name==L"新容器 2" && first.x==saved.groups[0].x && first.y==saved.groups[0].y,L"重复创建名称或锚点异常");
    for(auto& g:saved.groups)if(g.borderWidth!=4 || g.transparency!=63)
        throw Error{L"统一样式或新建继承失败，容器 "+std::to_wstring(g.id)+L"，边框 "+std::to_wstring(g.borderWidth)+L"，透明度 "+std::to_wstring(g.transparency)};
    passed("cold and warm shell quick-create, unique names, saved anchors, all existing and future container styles");

    auto desktop=Desktop::read();auto plan=desktop.plan(saved);
    require(plan.fits && plan.moves.empty(),L"空容器导致图标移动");
    auto f=plan.frames.front();POINT at{f.rect.x,f.rect.y};ClientToScreen(desktop.window,&at);
    HWND zone=nullptr;
    for(HWND w=nullptr;(w=FindWindowExW(desktop.window,w,L"DeskAnchor.Drop",nullptr));){
        DWORD p{};GetWindowThreadProcessId(w,&p);RECT r{};GetWindowRect(w,&r);
        if(p==host.pid && r.left==at.x && r.top==at.y){zone=w;break;}
    }
    require(zone!=nullptr,L"未找到测试容器");
    int x=f.rect.w-4,y=f.rect.h-4;
    SendMessageW(zone,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
    SendMessageW(zone,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x-desktop.cell.x,y+desktop.cell.y));
    SendMessageW(zone,WM_LBUTTONUP,0,MAKELPARAM(x-desktop.cell.x,y+desktop.cell.y));
    eventually([&]{auto g=store::load().groups.front();return g.columns==2 && g.rows==2 && g.explicitGrid;},L"角部拖动未保存行列");
    saved=store::load();plan=desktop.plan(saved);
    auto moving=plan.frames[0].rect,peer=plan.frames[1].rect;
    auto area=layout::screenFor(desktop.screens,first.monitor).area;
    int gap=MulDiv(8,GetDpiForWindow(desktop.window),96);
    bool snapped=false;
    vector<layout::Point> targets;
    for(int x:{peer.x+peer.w+gap,peer.x-moving.w-gap})
        for(int y:{peer.y,peer.y+peer.h-moving.h,peer.y+(peer.h-moving.h)/2})targets.push_back({x,y});
    for(int y:{peer.y+peer.h+gap,peer.y-moving.h-gap})
        for(int x:{peer.x,peer.x+peer.w-moving.w,peer.x+(peer.w-moving.w)/2})targets.push_back({x,y});
    for(auto target:targets){
        if(target.x<area.x || target.y<area.y || target.x+moving.w>area.x+area.w || target.y+moving.h>area.y+area.h)continue;
        auto trial=saved;auto& cfg=trial.groups.front();
        cfg.x=layout::fraction(target.x-area.x,area.w);cfg.y=layout::fraction(target.y-area.y,area.h);
        auto p=desktop.plan(trial);
        if(!p.fits || p.frames[0].rect.x!=target.x || p.frames[0].rect.y!=target.y ||
           p.frames[1].rect.x!=peer.x || p.frames[1].rect.y!=peer.y)continue;
        int dx=target.x+moving.w+3<=area.x+area.w?3:-3;
        int dy=target.y+moving.h+3<=area.y+area.h?3:-3;
        auto end=MAKELPARAM(8+target.x-moving.x+dx,6+target.y-moving.y+dy);
        SendMessageW(zone,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,6));
        SendMessageW(zone,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(24,22));SendMessageW(zone,WM_MOUSEMOVE,MK_LBUTTON,end);
        delay(100);SendMessageW(zone,WM_LBUTTONUP,0,end);
        eventually([&]{auto g=store::load().groups.front();return g.x==cfg.x && g.y==cfg.y;},L"标题拖动没有在两轴吸附到邻接位置");
        snapped=true;break;
    }
    require(snapped,L"测试桌面没有足够的空白区域进行吸附实测");
    passed("title drag snaps on both axes and persists the aligned proportional anchor");
    host.contextAction(zone,1);
    HWND edit=nullptr;eventually([&]{return (edit=host.window(L"容器设置"))!=nullptr;},L"菜单没有打开容器设置");
    require(SendDlgItemMessageW(edit,BORDERWIDTH,WM_SETTEXT,0,reinterpret_cast<LPARAM>(L"2")),L"无法输入单组边框宽度");
    host.closeDialog(edit,IDOK);
    eventually([&]{return store::load().groups.front().borderWidth==2;},L"单组样式未保存");
    require(store::load().commonStyle->width==4,L"单组编辑覆盖全局默认");
    host.contextAction(zone,3);
    HWND confirm=nullptr;eventually([&]{return (confirm=host.window(L"删除容器"))!=nullptr;},L"未显示删除确认");
    host.closeDialog(confirm,IDYES);
    eventually([&]{return store::load().groups.size()==10;},L"删除容器没有持久化");
    passed("desktop resize gesture, per-container style override and confirmed context-menu deletion");

    // Exercise the actual checkboxes with a private registry root and Startup folder.
    auto options=host.modal(RUNOPTIONS,L"运行设置");
    Integration sandbox{host.root,store::path(L"")};
    auto toggle=[&](int id){SendDlgItemMessageW(options,id,BM_CLICK,0,0);};
    toggle(SIGNIN);require(sandbox.startup(),L"自启快捷方式参数异常");toggle(SIGNIN);require(!sandbox.startup(),L"自启未移除");
    toggle(DESKTOPMENU);require(sandbox.menu(),L"桌面右键命令注册错误");toggle(DESKTOPMENU);require(!sandbox.menu(),L"右键注册未移除");
    toggle(CLOSETRAY);require(!sandbox.background(),L"后台开关未保存");toggle(CLOSETRAY);
    host.closeDialog(options,IDOK);
    host.launch(L"");eventually([&]{return IsWindowVisible(host.main);},L"双开没有唤起主窗口");
    PostMessageW(host.main,WM_CLOSE,0,0);eventually([&]{return !IsWindowVisible(host.main);},L"关闭主窗口没有后台运行");
    host.launch(L"--tray");require(!IsWindowVisible(host.main),L"自启参数抢占主窗口");
    PostMessageW(host.main,WM_COMMAND,EXITAPP,0);
    require(WaitForSingleObject(host.server,8000)==WAIT_OBJECT_0,L"托盘退出失败");CloseHandle(host.server);host.server=nullptr;
    host.launch(L"--tray",true);
    eventually([&]{host.main=host.window(L"桌面分组");return host.main && GetPropW(host.main,(L"DeskAnchor.Control.3"+store::directoryName).c_str());},L"登录模式启动失败");
    require(!IsWindowVisible(host.main),L"登录启动未隐藏");
    options=host.modal(RUNOPTIONS,L"运行设置");toggle(CLOSETRAY);host.closeDialog(options,IDOK);
    PostMessageW(host.main,WM_CLOSE,0,0);require(WaitForSingleObject(host.server,8000)==WAIT_OBJECT_0,L"禁用后台时未退出");
    passed("real settings switches, Startup link target and --tray, quoted Explorer verb, background/foreground and exit");
    DWORD now{};desktop=Desktop::read();desktop.view->GetCurrentFolderFlags(&now);
    require(now==flags && desktop.icons.size()==before.icons.size(),L"原有桌面排列设置或图标数量改变");
    for(size_t i=0;i<before.icons.size();++i){
        auto& a=before.icons[i];auto& b=desktop.icons[i];
        require(a.key==b.key && a.current.x==b.current.x && a.current.y==b.current.y,L"原有图标位置变化");
    }
    printf("PASS %zu existing desktop positions and Explorer arrangement flags unchanged\n",desktop.icons.size());
}
