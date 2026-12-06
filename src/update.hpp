#pragma once
#include <windows.h>
#include <winhttp.h>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace updates {
using Version = std::array<unsigned,3>;
inline constexpr Version installed{DA_MAJOR,DA_MINOR,DA_PATCH};
inline constexpr wchar_t origin[]=L"https://github.com";
inline constexpr wchar_t releases[]=L"/Xzillion/DeskAnchor/releases";
inline std::wstring label(Version v) {
    return std::to_wstring(v[0])+L"."+std::to_wstring(v[1])+L"."+std::to_wstring(v[2]);
}
inline std::optional<Version> parseTag(std::wstring_view s) {
    if(s.empty() || s.front()!=L'v')return {};
    s.remove_prefix(1);
    Version version{},limits{255,255,65535};
    for(size_t i=0;i<version.size();++i){
        auto dot=s.find(L'.');
        if((dot==s.npos)!=(i==2))return {};
        auto part=s.substr(0,dot);
        if(part.empty() || (part.size()>1 && part.front()==L'0'))return {};
        for(wchar_t c:part){
            if(c<L'0' || c>L'9')return {};
            version[i]=version[i]*10+(c-L'0');
            if(version[i]>limits[i])return {};
        }
        if(dot!=s.npos)s.remove_prefix(dot+1);
    }
    return version;
}
enum class State { error, current, ahead, available, releasePage, noRelease };
struct Result {
    State state=State::error;
    std::wstring version;
    std::wstring url=std::wstring(origin)+releases;
};
struct Response { DWORD status=0;std::wstring location; };
inline bool redirected(DWORD code){return code==301 || code==302 || code==303 || code==307 || code==308;}

// GitHub's public /releases/latest redirects directly to the latest stable tag.
// Build outbound URLs from the verified numeric version and fixed repository.
template<class Head> Result check(Version local,Head head) {
    std::wstring root=releases;
    auto latest=head(root+L"/latest",true);
    if(!redirected(latest.status))return {};
    std::wstring_view path=latest.location;
    if(path.substr(0,std::wstring_view(origin).size())==origin)path.remove_prefix(std::wstring_view(origin).size());
    if(path==root)return {State::noRelease,{}};
    auto prefix=root+L"/tag/";
    if(path.substr(0,prefix.size())!=prefix)return {};
    auto remote=parseTag(path.substr(prefix.size()));
    if(!remote)return {};
    auto version=label(*remote);
    if(*remote<=local)return {*remote==local?State::current:State::ahead,version};
    auto asset=root+L"/download/v"+version+L"/DeskAnchor-"+version+L"-windows-x64.msi";
    auto response=head(asset,false);
    if(response.status==200 || redirected(response.status))return {State::available,version,origin+asset};
    return {State::releasePage,version,origin+prefix+L"v"+version};
}
inline Result fetch(Version local=installed) {
    using Handle=std::unique_ptr<void,decltype(&WinHttpCloseHandle)>;
    Handle session(WinHttpOpen(L"DeskAnchor Update",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0),WinHttpCloseHandle);
    if(!session || !WinHttpSetTimeouts(session.get(),5000,6000,6000,8000))return {};
    Handle host(WinHttpConnect(session.get(),L"github.com",INTERNET_DEFAULT_HTTPS_PORT,0),WinHttpCloseHandle);
    if(!host)return {};
    return check(local,[&](const std::wstring& path,bool readLocation)->Response{
        Handle request(WinHttpOpenRequest(host.get(),L"HEAD",path.c_str(),nullptr,WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE|WINHTTP_FLAG_REFRESH),WinHttpCloseHandle);
        DWORD disabled=WINHTTP_DISABLE_REDIRECTS;
        if(!request || !WinHttpSetOption(request.get(),WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled)) ||
           !WinHttpSendRequest(request.get(),WINHTTP_NO_ADDITIONAL_HEADERS,0,nullptr,0,0,0) ||
           !WinHttpReceiveResponse(request.get(),nullptr))return {};
        Response response;DWORD size=sizeof(response.status);
        if(!WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,&response.status,&size,WINHTTP_NO_HEADER_INDEX))return {};
        if(readLocation && redirected(response.status)){
            wchar_t location[2048]{};size=sizeof(location);
            if(!WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_LOCATION,WINHTTP_HEADER_NAME_BY_INDEX,
                location,&size,WINHTTP_NO_HEADER_INDEX))return {};
            response.location=location;
        }
        return response;
    });
}
}
