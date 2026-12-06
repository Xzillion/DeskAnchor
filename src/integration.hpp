#pragma once
#include "desktop.hpp"

// All integration is per user. Tests can supply a private registry root and
// shortcut directory and exercise the same implementation.
struct Integration {
    HKEY root=HKEY_CURRENT_USER;
    wstring startupDirectory;
    static constexpr auto verb=L"Software\\Classes\\DesktopBackground\\shell\\DeskAnchor.NewContainer";
    static constexpr auto preferences=L"Software\\DeskAnchor";
    static wstring executable() {
        wstring path(32768,L'\0');
        DWORD n=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
        if(!n || n>=path.size())throw Error{L"无法读取程序位置"};
        path.resize(n);return path;
    }
    wstring shortcut() const {
        wstring dir=startupDirectory;
        if(dir.empty()){
            PWSTR p=nullptr;check(SHGetKnownFolderPath(FOLDERID_Startup,KF_FLAG_CREATE,nullptr,&p),L"打开当前用户启动文件夹失败");
            dir=p;CoTaskMemFree(p);
        }
        return dir+L"\\DeskAnchor.lnk";
    }
    static void registry(LSTATUS result) {
        if(result!=ERROR_SUCCESS)check(HRESULT_FROM_WIN32(result),L"更新当前用户系统设置失败");
    }
    wstring startupTarget() const {
        auto path=shortcut();
        if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES){
            auto error=GetLastError();
            if(error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND)registry(error);
            return {};
        }
        ComPtr<IShellLinkW> link;ComPtr<IPersistFile> file;
        check(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)),L"读取自启快捷方式失败");
        check(link.As(&file),L"打开自启快捷方式失败");
        if(FAILED(file->Load(path.c_str(),STGM_READ)))return {};
        wchar_t target[32768]{},args[64]{};
        if(FAILED(link->GetPath(target,32768,nullptr,SLGP_RAWPATH)) ||
           FAILED(link->GetArguments(args,64)) || wcscmp(args,L"--tray"))return {};
        return target;
    }
    bool startup() const {return !_wcsicmp(startupTarget().c_str(),executable().c_str());}
    void startup(bool enable) const {
        auto path=shortcut();
        if(!enable){if(!DeleteFileW(path.c_str()) && GetLastError()!=ERROR_FILE_NOT_FOUND)throw Error{L"移除自启快捷方式失败"};return;}
        ComPtr<IShellLinkW> link;ComPtr<IPersistFile> file;
        check(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link)),L"创建自启快捷方式失败");
        check(link->SetPath(executable().c_str()),L"设置自启程序失败");
        check(link->SetArguments(L"--tray"),L"设置后台启动参数失败");
        check(link.As(&file),L"写入自启快捷方式失败");
        auto tmp=path+L".tmp.lnk";check(file->Save(tmp.c_str(),TRUE),L"保存自启快捷方式失败");
        if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
            DeleteFileW(tmp.c_str());throw Error{L"替换自启快捷方式失败"};
        }
    }
    wstring command() const{return L"\""+executable()+L"\" --new-container";}
    wstring menuCommand() const {
        wchar_t buf[32768]{};DWORD size=sizeof(buf);
        auto result=RegGetValueW(root,(wstring(verb)+L"\\command").c_str(),nullptr,RRF_RT_REG_SZ,nullptr,buf,&size);
        if(result==ERROR_FILE_NOT_FOUND || result==ERROR_PATH_NOT_FOUND || result==ERROR_UNSUPPORTED_TYPE)return {};
        registry(result);return buf;
    }
    bool menu() const {return command()==menuCommand();}
    void menu(bool enable) const {
        if(enable){
            auto write=[&](const wstring& key,const wchar_t* name,const wstring& value){
                registry(RegSetKeyValueW(root,key.c_str(),name,REG_SZ,value.c_str(),static_cast<DWORD>((value.size()+1)*sizeof(wchar_t))));
            };
            write(verb,L"MUIVerb",L"新建桌面容器");
            write(verb,L"Icon",L"\""+executable()+L"\",0");
            write(wstring(verb)+L"\\command",nullptr,command());
        }else{
            auto code=RegDeleteTreeW(root,verb);
            if(code!=ERROR_FILE_NOT_FOUND && code!=ERROR_PATH_NOT_FOUND)registry(code);
        }
        if(root==HKEY_CURRENT_USER)SHChangeNotify(SHCNE_ASSOCCHANGED,SHCNF_IDLIST,nullptr,nullptr);
    }
    void migrateInstalledEntries() const {
        // Use the stored path even when the old executable has already been removed.
        auto target=startupTarget();
        if(!_wcsicmp(PathFindFileNameW(target.c_str()),L"DeskAnchor.exe") &&
           _wcsicmp(target.c_str(),executable().c_str()))startup(true);

        auto value=menuCommand();
        if(value.empty())return;
        int count=0;
        auto args=CommandLineToArgvW(value.c_str(),&count);
        if(!args)throw Error{L"读取桌面菜单命令失败"};
        bool owned=count==2 && !_wcsicmp(PathFindFileNameW(args[0]),L"DeskAnchor.exe") &&
                   !wcscmp(args[1],L"--new-container");
        LocalFree(args);
        if(owned)menu(true); // Refresh both the command and its icon.
    }
    bool background() const {
        DWORD value=1,n=sizeof(value);
        auto rc=RegGetValueW(root,preferences,L"CloseToTray",RRF_RT_REG_DWORD,nullptr,&value,&n);
        return rc!=ERROR_SUCCESS || value!=0;
    }
    void background(bool enable) const {
        DWORD value=enable;registry(RegSetKeyValueW(root,preferences,L"CloseToTray",REG_DWORD,&value,sizeof(value)));
    }
};
