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
void installerIntegration(){
    ShellTestHost host;
    Integration sandbox{host.root,store::path(L"")};
    const auto old=store::path(L"old build\\DeskAnchor.exe"); // Deliberately missing.
    const auto commandKey=wstring(Integration::verb)+L"\\command";
    auto setValue=[&](const wstring& key,const wchar_t* name,const wstring& value){
        Integration::registry(RegSetKeyValueW(host.root,key.c_str(),name,REG_SZ,value.c_str(),
            static_cast<DWORD>((value.size()+1)*sizeof(wchar_t))));
    };
    auto seedLink=[&](const wstring& target){
        ComPtr<IShellLinkW> link;ComPtr<IPersistFile> file;
        check(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)),L"创建测试自启入口失败");
        check(link->SetPath(target.c_str()),L"设置旧路径失败");check(link->SetArguments(L"--tray"),L"设置参数失败");
        check(link.As(&file),L"读取快捷方式失败");check(file->Save(sandbox.shortcut().c_str(),TRUE),L"保存测试入口失败");
    };
    for(bool startup:{false,true})for(bool menu:{false,true}){
        if(startup)seedLink(old);
        if(menu){
            setValue(commandKey,nullptr,L"\""+old+L"\" --new-container");
            setValue(Integration::verb,L"Icon",L"\""+old+L"\",0");
        }
        host.launch(L"--migrate-integration");
        require(startup?sandbox.startup():GetFileAttributesW(sandbox.shortcut().c_str())==INVALID_FILE_ATTRIBUTES,
                L"安装迁移未保留自启开关或参数");
        require(menu?sandbox.menu():sandbox.menuCommand().empty(),L"安装迁移未保留右键开关或命令");
        if(menu){
            wchar_t icon[32768]{};DWORD size=sizeof(icon);
            Integration::registry(RegGetValueW(host.root,Integration::verb,L"Icon",RRF_RT_REG_SZ,nullptr,icon,&size));
            require(L"\""+Integration::executable()+L"\",0"==icon,L"桌面菜单图标仍指向旧路径");
        }
        sandbox.startup(false);sandbox.menu(false);
    }
    auto other=store::path(L"Other.exe");seedLink(other);
    setValue(commandKey,nullptr,L"\""+other+L"\" --new-container");
    host.launch(L"--migrate-integration");
    require(sandbox.startupTarget()==other && sandbox.menuCommand()==L"\""+other+L"\" --new-container",L"错误接管了其他程序的入口");
    passed("installer migration: four independent opt-in states, missing legacy executable, quoted paths, menu icon and foreign targets");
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
void panelUi(){
    auto rect=[](HWND h){RECT r{};GetWindowRect(h,&r);return r;};
    auto tooltipContains=[](DWORD thread,const wchar_t* search){
        for(HWND tip=nullptr;(tip=FindWindowExW(nullptr,tip,TOOLTIPS_CLASSW,nullptr));){
            if(!IsWindowVisible(tip) || GetWindowThreadProcessId(tip,nullptr)!=thread)continue;
            wchar_t caption[180]{};SendMessageW(tip,WM_GETTEXT,180,reinterpret_cast<LPARAM>(caption));
            if(wstring(caption).find(search)!=wstring::npos)return true;
        }
        return false;
    };
    for(int count:{0,1,18}){
        auto settings=defaults();
        for(int i=0;i<count;++i)settings.groups.push_back({100+i,L"容器 "+std::to_wstring(i+1),L"",0,0,2});
        store::save(settings);
        ShellTestHost host;host.launch(L"",true);
        eventually([&]{host.main=host.window(L"桌面分组");return host.main && IsWindowVisible(host.main);},L"无法打开布局测试窗口");
        SetWindowPos(host.main,HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE);SetForegroundWindow(host.main);
        wchar_t version[32]{};GetDlgItemTextW(host.main,APPVERSIONLABEL,version,32);
        auto repo=rect(GetDlgItem(host.main,REPOSITORY)),versionLabel=rect(GetDlgItem(host.main,APPVERSIONLABEL));
        require(wstring(version)==L"v"+updates::label(updates::installed) && versionLabel.left>=repo.right &&
            abs((versionLabel.top+versionLabel.bottom)-(repo.top+repo.bottom))<=1,L"GitHub 版本号或对齐错误");
        HWND list=GetDlgItem(host.main,GROUPS),button=GetDlgItem(host.main,NEWGROUP);
        auto pane=rect(GetDlgItem(host.main,GROUPPANEL)),add=rect(button),rows=rect(list);
        HWND totals=GetDlgItem(host.main,STATUS);
        auto footer=rect(totals),applyButton=rect(GetDlgItem(host.main,APPLY));
        require(footer.left==pane.left && footer.top==applyButton.top && footer.right<applyButton.left,L"底部统计未与列表和操作栏对齐");
        wchar_t summary[96]{};GetWindowTextW(totals,summary,96);
        require(wstring(summary)==L"已固定 0 个容器 · 0 个图标",L"空布局应只显示已固定的数量");
        require(rect(GetDlgItem(host.main,AUTOMATIC)).right==pane.right,L"自动分组与容器列表右边缘未对齐");
        auto heading=rect(GetDlgItem(host.main,ICONHEADING));
        HWND refresh=GetDlgItem(host.main,REFRESH);
        auto refreshBounds=rect(refresh);
        auto selection=rect(GetDlgItem(host.main,ICONSELECTION));
        require(selection.right==rect(GetDlgItem(host.main,ICONS)).right,L"已选数量没有对齐图标列表右边缘");
        require(selection.top==heading.top && selection.bottom==heading.bottom && selection.top==refreshBounds.top &&
            selection.bottom==refreshBounds.bottom,L"标题、刷新图标和已选数量未垂直居中");
        require(refreshBounds.left>=heading.right && refreshBounds.left-heading.right<=MulDiv(4,GetDpiForWindow(host.main),96),L"刷新按钮没有紧邻标题");
        require(SendMessageW(list,LB_GETCOUNT,0,0)==count,L"容器列表的行数错误");
        auto groupHeading=rect(GetDlgItem(host.main,GROUPHEADING));
        require(IsWindowVisible(button) && add.top==refreshBounds.top && add.bottom==refreshBounds.bottom &&
            add.left-groupHeading.right==refreshBounds.left-heading.right,L"新建图标没有紧邻容器标题或未与刷新对齐");
        if(!count){
            require(!IsWindowVisible(list) && add.bottom<pane.top,L"空列表中出现了重复入口");
            auto apply=GetDlgItem(host.main,APPLY);
            PostMessageW(apply,BM_CLICK,0,0);
            HWND confirm{};eventually([&]{return (confirm=host.window(L"确认应用布局"))!=nullptr;},L"应用前没有确认");
            require(FindWindowExW(confirm,nullptr,L"Static",L"本次将应用 1 项配置变更。\n全局设置：1\n桌面位置固定将启用。\n\n现在应用到桌面？")!=nullptr,L"确认未显示准确的配置变更数");
            host.closeDialog(confirm,IDCANCEL);
            require(!store::load().active,L"取消仍然应用了更改");
            PostMessageW(apply,BM_CLICK,0,0);
            eventually([&]{return (confirm=host.window(L"确认应用布局"))!=nullptr;},L"未再次显示确认");
            host.closeDialog(confirm,IDOK);
            eventually([&]{return store::load().active;},L"确认后未应用布局");
            PostMessageW(apply,BM_CLICK,0,0);
            HWND notice{};eventually([&]{return (notice=host.window(L"应用布局设置"))!=nullptr;},L"零变更时没有弹出提示");
            eventually([&]{return IsWindowVisible(notice) && !IsWindowEnabled(host.main) && !host.window(L"确认应用布局");},L"零变更时未显示独立信息弹窗");
            host.closeDialog(notice,IDOK);
            PostMessageW(GetDlgItem(host.main,LAYOUTMENU),BM_CLICK,0,0);
            auto thread=GetWindowThreadProcessId(host.main,nullptr);
            HWND popup{};RECT undoRect{};
            eventually([&]{
                popup=ShellTestHost::windowForThread(thread,L"#32768");
                if(!popup || !IsWindowVisible(popup))return false;
                auto menu=reinterpret_cast<HMENU>(SendMessageW(popup,MN_GETHMENU,0,0));
                return menu && GetMenuItemRect(nullptr,menu,1,&undoRect);
            },L"布局菜单未显示撤销项");
            POINT prior{};GetCursorPos(&prior);
            struct RestorePoint{POINT p;~RestorePoint(){SetCursorPos(p.x,p.y);}} restore{prior};
            for(int row:{0,1}){
                auto menu=reinterpret_cast<HMENU>(SendMessageW(popup,MN_GETHMENU,0,0));
                RECT item{};require(GetMenuItemRect(nullptr,menu,row,&item)!=FALSE,L"读取布局菜单项失败");
                SetCursorPos((item.left+item.right)/2,(item.top+item.bottom)/2);
                eventually([&]{return tooltipContains(thread,row?L"恢复上次整理前的图标位置":L"暂停自动定位");},L"切换布局菜单项后未显示对应说明");
            }
            ShellTestHost::chooseOpenMenu(host.main,L"暂停固定");
            eventually([&]{return !store::load().active;},L"布局菜单没有暂停固定");
            auto pixels=[&]{
                auto frame=rect(host.main),buttonRect=rect(refresh);
                int width=frame.right-frame.left,height=frame.bottom-frame.top;
                BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
                info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;
                info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
                void* data{};HDC dc=CreateCompatibleDC(nullptr);
                auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
                auto old=SelectObject(dc,bitmap);
                bool drawn=PrintWindow(host.main,dc,PW_RENDERFULLCONTENT);GdiFlush();
                std::vector<DWORD> image;
                for(int y=buttonRect.top;y<buttonRect.bottom;++y){
                    auto line=static_cast<DWORD*>(data)+(y-frame.top)*width+buttonRect.left-frame.left;
                    image.insert(image.end(),line,line+buttonRect.right-buttonRect.left);
                }
                SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
                require(drawn && std::adjacent_find(image.begin(),image.end(),std::not_equal_to<DWORD>())!=image.end(),L"未能读取刷新图标像素");
                return image;
            };
            SetCursorPos(pane.left+2,pane.top+2);delay(220);
            auto before=pixels();
            SendMessageW(refresh,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(4,4));
            SendMessageW(refresh,WM_LBUTTONUP,0,MAKELPARAM(4,4));
            delay(220);
            require(before==pixels(),L"鼠标点击后图标残留选中或焦点边框");
        }else{
            require(IsWindowVisible(list) && SendMessageW(list,LB_GETITEMDATA,count-1,0)>0,L"容器列表末行无效");
        }
        if(!count){
            POINT saved{};GetCursorPos(&saved);
            SetCursorPos((add.left+add.right)/2,(add.top+add.bottom)/2);
            auto thread=GetWindowThreadProcessId(host.main,nullptr);
            bool found=false;
            for(int i=0;i<50 && !found;++i){
                delay(50);found=tooltipContains(thread,L"新建容器");
            }
            SetCursorPos(saved.x,saved.y);require(found,L"加号没有显示新建容器提示");
        }
        PostMessageW(button,BM_CLICK,0,0);
        HWND editor=nullptr;eventually([&]{return (editor=host.window(L"新建桌面容器"))!=nullptr;},L"新建入口未打开编辑器");
        host.closeDialog(editor,IDCANCEL);
    }
    passed("panel: header plus and tooltip, empty and populated list, apply confirmation/cancel/no changes, both menu tips, refresh focus pixels");
}
void updateHandoffUi(){
    store::save(defaults());
    ShellTestHost host;host.launch(L"--simulate-old-version",true);
    eventually([&]{host.main=host.window(L"桌面分组");return host.main && IsWindowVisible(host.main);},L"找不到更新测试窗口");
    host.selectMenu(MOREMENU,L"检查更新…");
    HWND prompt=nullptr;
    for(int i=0;i<450 && !prompt;++i){delay(100);prompt=host.window(L"DeskAnchor · 检查更新");}
    wchar_t state[160]{};
    SendDlgItemMessageW(host.main,STATUS,WM_GETTEXT,160,reinterpret_cast<LPARAM>(state));
    if(!prompt || wstring(state).find(L"发现新版本 ")!=0)throw Error{L"未出现可用更新："+wstring(state)};
    PostMessageW(prompt,TDM_CLICK_BUTTON,100,0);
    require(WaitForSingleObject(host.server,90000)==WAIT_OBJECT_0,L"更新未能退出应用并交接安装");
    require(GetFileAttributesW(store::path(L"DeskAnchor-update.msi").c_str())!=INVALID_FILE_ATTRIBUTES,L"下载的安装包缺失");
    DWORD installerPid=0;
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    PROCESSENTRY32W entry{sizeof(entry)};
    if(snapshot!=INVALID_HANDLE_VALUE){
        if(Process32FirstW(snapshot,&entry))do{
            if(entry.th32ParentProcessID==host.pid && !_wcsicmp(entry.szExeFile,L"msiexec.exe"))installerPid=entry.th32ProcessID;
        }while(Process32NextW(snapshot,&entry));
        CloseHandle(snapshot);
    }
    require(installerPid!=0,L"未找到测试进程启动的 Windows Installer");
    HANDLE process=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,installerPid);
    require(process!=nullptr,L"无法检查安装向导");
    HWND wizard{};
    auto byPid=[](HWND w,LPARAM arg)->BOOL{
        auto target=reinterpret_cast<std::pair<DWORD,HWND>*>(arg);DWORD pid=0;GetWindowThreadProcessId(w,&pid);
        if(pid==target->first && IsWindowVisible(w) && IsWindowEnabled(w)){target->second=w;return FALSE;}
        return TRUE;
    };
    std::pair<DWORD,HWND> window{installerPid,nullptr};
    eventually([&]{EnumWindows(byPid,reinterpret_cast<LPARAM>(&window));return (wizard=window.second)!=nullptr;},L"未显示安装向导");
    // Cancel at the welcome page without changing the installed application.
    for(int n=0;n<160 && WaitForSingleObject(process,100)==WAIT_TIMEOUT;++n){
        window.second=nullptr;EnumWindows(byPid,reinterpret_cast<LPARAM>(&window));
        if(window.second){
            HWND yes=GetDlgItem(window.second,IDYES);
            if(yes)PostMessageW(yes,BM_CLICK,0,0);
            else {
                auto clickCancelOrFinish=[](HWND child,LPARAM)->BOOL{
                    wchar_t cls[40]{},caption[128]{};GetClassNameW(child,cls,40);
                    if(wcscmp(cls,L"Button") || !IsWindowVisible(child) || !IsWindowEnabled(child))return TRUE;
                    DWORD_PTR length{};
                    SendMessageTimeoutW(child,WM_GETTEXT,128,reinterpret_cast<LPARAM>(caption),SMTO_ABORTIFHUNG,500,&length);
                    if(!wcsncmp(caption,L"是",1) || !wcsncmp(caption,L"完成",2) || !wcsncmp(caption,L"取消",2)){
                        PostMessageW(child,BM_CLICK,0,0);return FALSE;
                    }
                    return TRUE;
                };
                EnumChildWindows(window.second,clickCancelOrFinish,0);
            }
        }
    }
    DWORD code=0;GetExitCodeProcess(process,&code);CloseHandle(process);
    require(code==ERROR_INSTALL_USEREXIT,L"安装向导未按预期取消");
    DeleteFileW(store::path(L"DeskAnchor-update.msi").c_str());
    passed("update handoff: available release, user confirmation, native download, verified package, installer process started and app exited");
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
