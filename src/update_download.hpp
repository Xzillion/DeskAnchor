#pragma once
#include "update.hpp"
#include "desktop.hpp"
#include <wincrypt.h>
#include <atomic>

namespace updates {
using InternetHandle=std::unique_ptr<void,decltype(&WinHttpCloseHandle)>;
struct DownloadProgress {
    std::atomic<bool> cancel{false};
    std::atomic<DWORD> bytes{0},total{0};
    void checkCancel() const {if(cancel.load())throw Error{L"已取消更新。"};}
};

template<class Sink> void readAsset(HINTERNET host,const wstring& path,DWORD limit,DownloadProgress& progress,bool report,Sink sink){
    progress.checkCancel();
    InternetHandle request(WinHttpOpenRequest(host,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH),WinHttpCloseHandle);
    if(!request || !WinHttpSendRequest(request.get(),WINHTTP_NO_ADDITIONAL_HEADERS,0,nullptr,0,0,0) ||
       !WinHttpReceiveResponse(request.get(),nullptr))throw Error{L"连接 GitHub 失败，请检查网络后重试。"};
    DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
       WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX) || status!=200)
        throw Error{L"无法获取更新文件，请稍后重试。"};
    DWORD length=0;size=sizeof(length);
    bool known=WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_CONTENT_LENGTH|WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,&length,&size,WINHTTP_NO_HEADER_INDEX);
    if(known && length>limit)throw Error{L"更新文件大小异常。"};
    if(report && known)progress.total=length;
    std::array<BYTE,32768> buffer;
    DWORD received=0;
    for(;;){
        progress.checkCancel();
        DWORD count=0;
        if(!WinHttpReadData(request.get(),buffer.data(),buffer.size(),&count))throw Error{L"下载中断，请重试。"};
        if(!count)break;
        if(count>limit-received)throw Error{L"更新文件超出大小限制。"};
        sink(buffer.data(),count);received+=count;
        if(report)progress.bytes=received;
    }
    if(!received || (known && length!=received))throw Error{L"更新文件下载不完整，请重试。"};
}

struct PackageWriter {
    wstring part;
    HANDLE file=INVALID_HANDLE_VALUE;
    HCRYPTPROV provider=0;
    HCRYPTHASH hash=0;
    explicit PackageWriter(const wstring& target):part(target+L"."+std::to_wstring(GetCurrentProcessId())+L".part"){}
    ~PackageWriter(){
        if(hash)CryptDestroyHash(hash);
        if(provider)CryptReleaseContext(provider,0);
        if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
        if(!part.empty())DeleteFileW(part.c_str());
    }
    void open(){
        file=CreateFileW(part.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)throw Error{L"无法写入更新文件。"};
        if(!CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT) ||
           !CryptCreateHash(provider,CALG_SHA_256,0,0,&hash))throw Error{L"无法初始化 SHA-256 校验。"};
    }
    void append(const BYTE* bytes,DWORD size){
        DWORD written=0;
        if(!WriteFile(file,bytes,size,&written,nullptr) || written!=size)throw Error{L"保存安装包失败，请检查可用磁盘空间。"};
        if(!CryptHashData(hash,bytes,size,0))throw Error{L"计算安装包校验值失败。"};
    }
    void finish(const wstring& target,const std::string& checksum,const std::string& filename){
        BYTE digest[32];DWORD size=sizeof(digest);
        if(!CryptGetHashParam(hash,HP_HASHVAL,digest,&size,0) || size!=sizeof(digest))throw Error{L"读取安装包校验值失败。"};
        std::string expected;
        constexpr char hex[]="0123456789abcdef";
        for(auto b:digest){expected+=hex[b>>4];expected+=hex[b&15];}
        expected+="  "+filename;
        if(checksum!=expected && checksum!=expected+"\n" && checksum!=expected+"\r\n")throw Error{L"安装包 SHA-256 校验失败，请重新下载。"};
        if(!FlushFileBuffers(file))throw Error{L"写入安装包失败。"};
        CloseHandle(file);file=INVALID_HANDLE_VALUE;
        if(!MoveFileExW(part.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw Error{L"无法保存已校验的安装包。"};
        part.clear();
    }
};

inline void download(const wstring& version,const wstring& target,DownloadProgress& progress){
    if(!parseTag(L"v"+version))throw Error{L"无效的更新版本号。"};
    auto name=L"DeskAnchor-"+version+L"-windows-x64.msi";
    auto path=wstring(releases)+L"/download/v"+version+L"/"+name;
    InternetHandle session(WinHttpOpen(L"DeskAnchor Update",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0),WinHttpCloseHandle);
    if(!session || !WinHttpSetTimeouts(session.get(),5000,6000,8000,10000))throw Error{L"无法初始化下载。"};
    InternetHandle host(WinHttpConnect(session.get(),L"github.com",INTERNET_DEFAULT_HTTPS_PORT,0),WinHttpCloseHandle);
    if(!host)throw Error{L"无法连接 GitHub。"};
    std::string checksum;
    readAsset(host.get(),path+L".sha256",512,progress,false,[&](const BYTE* data,DWORD n){checksum.append(reinterpret_cast<const char*>(data),n);});
    PackageWriter package(target);package.open();
    readAsset(host.get(),path,256*1024*1024,progress,true,[&](const BYTE* data,DWORD n){package.append(data,n);});
    progress.checkCancel();
    package.finish(target,checksum,std::string(name.begin(),name.end()));
}
inline DWORD launchInstaller(const wstring& file){
    wchar_t system[MAX_PATH]{};
    auto n=GetSystemDirectoryW(system,MAX_PATH);
    if(!n || n>=MAX_PATH)throw Error{L"无法定位 Windows Installer。"};
    wstring exe=wstring(system)+L"\\msiexec.exe";
    wstring args=L"\""+exe+L"\" /i \""+file+L"\" /norestart";
    STARTUPINFOW start{sizeof(start)};PROCESS_INFORMATION process{};
    if(!CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&process))
        throw Error{L"启动 Windows Installer 失败，请重试。"};
    CloseHandle(process.hThread);CloseHandle(process.hProcess);return process.dwProcessId;
}
}
