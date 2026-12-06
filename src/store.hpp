#pragma once
#include "desktop.hpp"
#include <cstring>
#include <set>

namespace store {
inline wstring directoryName=L"DeskAnchor";
inline wstring path(const wchar_t* file) {
    PWSTR p=nullptr;
    check(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&p),L"读取配置目录失败");
    wstring dir=wstring(p)+L"\\"+directoryName; CoTaskMemFree(p);
    if(!CreateDirectoryW(dir.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)
        throw Error{L"无法创建配置目录"};
    return dir+L"\\"+file;
}
struct Bytes {
    vector<unsigned char> data;
    size_t pos=0;
    void put(int value) {
        auto* p=reinterpret_cast<const unsigned char*>(&value);
        data.insert(data.end(),p,p+4);
    }
    void put(const wstring& value) {
        put(static_cast<int>(value.size()));
        auto* p=reinterpret_cast<const unsigned char*>(value.data());
        data.insert(data.end(),p,p+value.size()*sizeof(wchar_t));
    }
    void need(size_t n) {
        if(n>data.size()-pos) throw Error{L"布局文件不完整"};
    }
    int get(int min=INT_MIN,int max=INT_MAX) {
        need(4); int v; std::memcpy(&v,data.data()+pos,4); pos+=4;
        if(v<min || v>max) throw Error{L"布局文件数据无效"};
        return v;
    }
    wstring str() {
        size_t n=get(0,32768);
        need(n*sizeof(wchar_t)); wstring s(n,L'\0');
        std::memcpy(s.data(),data.data()+pos,n*sizeof(wchar_t)); pos+=n*sizeof(wchar_t);
        return s;
    }
    bool load(const wchar_t* name) {
        auto file=path(name);
        HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        if(h==INVALID_HANDLE_VALUE) {
            if(GetLastError()==ERROR_FILE_NOT_FOUND) return false;
            throw Error{L"无法读取布局文件"};
        }
        LARGE_INTEGER size{};
        if(!GetFileSizeEx(h,&size) || size.QuadPart<=0 || size.QuadPart>32*1024*1024) {
            CloseHandle(h); throw Error{L"布局文件大小无效"};
        }
        data.resize(static_cast<size_t>(size.QuadPart));
        DWORD count=0; BOOL ok=ReadFile(h,data.data(),static_cast<DWORD>(data.size()),&count,nullptr);
        CloseHandle(h);
        if(!ok || count!=data.size()) throw Error{L"读取布局文件失败"};
        return true;
    }
    void save(const wchar_t* name) const {
        auto file=path(name),tmp=file+L".tmp";
        HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE) throw Error{L"无法写入布局文件"};
        DWORD count=0;
        bool ok=WriteFile(h,data.data(),static_cast<DWORD>(data.size()),&count,nullptr) && count==data.size() && FlushFileBuffers(h);
        CloseHandle(h);
        if(!ok || !MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp.c_str()); throw Error{L"保存布局失败，请检查可用空间"};
        }
    }
};
inline void save(const Settings& s,const wchar_t* filename=L"layout.bin") {
    Bytes b; b.put(0x33415344); b.put(s.active); b.put(s.automatic); b.put(static_cast<int>(s.groups.size()));
    for(auto& g:s.groups) {
        b.put(g.id); b.put(g.name); b.put(g.monitor); b.put(g.x); b.put(g.y); b.put(g.columns);
        b.put(g.border); b.put(g.background); b.put(g.transparency); b.put(g.borderWidth);
        b.put(static_cast<int>(g.order.size()));
        for(auto& key:g.order) b.put(key);
        b.put(g.rows);b.put(g.explicitGrid);
    }
    b.put(static_cast<int>(s.assigned.size()));
    for(auto& entry:s.assigned) { b.put(entry.first); b.put(entry.second); }
    b.put(s.commonStyle.has_value());
    if(s.commonStyle){auto a=*s.commonStyle;b.put(a.border);b.put(a.background);b.put(a.transparency);b.put(a.width);}
    b.save(filename);
}
inline Settings load(const wchar_t* filename=L"layout.bin") {
    Bytes b;
    if(!b.load(filename)) return defaults();
    int version=b.get();
    if(version!=0x31415344 && version!=0x32415344 && version!=0x33415344) throw Error{L"配置版本不受支持"};
    Settings s; s.active=b.get(0,1); s.automatic=b.get(0,1);
    std::set<int> ids{0};
    int n=b.get(0,10000);
    for(int i=0;i<n;++i) {
        layout::Group g{b.get(1,1000000000),b.str(),b.str(),b.get(0,10000),b.get(0,10000),b.get(1,32)};
        g.border=b.get(0,0xffffff); g.background=b.get(0,0xffffff);
        g.transparency=b.get(0,100); g.borderWidth=b.get(0,8);
        if(version!=0x31415344) {
            int length=b.get(0,100000);
            for(int j=0;j<length;++j) g.order.push_back(b.str());
        }
        if(version==0x33415344){g.rows=b.get(1,32);g.explicitGrid=b.get(0,1);}
        if(!ids.insert(g.id).second || g.name.empty()) throw Error{L"分组配置无效"};
        s.groups.push_back(g);
    }
    if(version!=0x33415344)for(int i=1;i<=9;++i) if(!ids.count(i)) throw Error{L"缺少内置分组"};
    int count=b.get(0,100000);
    for(int i=0;i<count;++i) {
        auto key=b.str(); int id=b.get();
        if(!ids.count(id)) throw Error{L"图标所属分组无效"};
        s.assigned.emplace(key,id);
    }
    if(version==0x33415344 && b.get(0,1))
        s.commonStyle=Appearance{b.get(0,0xffffff),b.get(0,0xffffff),b.get(0,100),b.get(0,8)};
    if(b.pos!=b.data.size()) throw Error{L"配置版本不受支持"};
    return s;
}
constexpr DWORD gridFlags=FWF_AUTOARRANGE|FWF_SNAPTOGRID;
inline void backup(const Desktop& d,DWORD flags,const wchar_t* filename=L"previous.bin") {
    Bytes b; b.put(0x31425344); b.put(flags & gridFlags); b.put(static_cast<int>(d.icons.size()));
    for(auto& i:d.icons) { b.put(i.key); b.put(i.current.x); b.put(i.current.y); }
    b.save(filename);
}
inline void restore(Desktop& d,const wchar_t* filename=L"previous.bin") {
    Bytes b;
    if(!b.load(filename)) throw Error{L"还没有可撤销的整理记录"};
    b.get(0x31425344,0x31425344);
    DWORD flags=b.get(0,gridFlags);
    std::map<wstring,layout::Point> saved;
    int n=b.get(0,100000);
    for(int i=0;i<n;++i) { auto key=b.str(); saved[key]={b.get(),b.get()}; }
    vector<layout::Move> moves;
    for(size_t i=0;i<d.icons.size();++i) {
        auto it=saved.find(d.icons[i].key);
        if(it==saved.end()) continue;
        auto p=it->second;
        bool visible=false;
        for(auto& s:d.screens) if(p.x>=s.area.x && p.x<s.area.x+s.area.w && p.y>=s.area.y && p.y<s.area.y+s.area.h) visible=true;
        if(!visible) throw Error{L"请切回上次应用布局时的显示器排列，再撤销整理"};
        moves.push_back({i,p});
    }
    DWORD current=0; check(d.view->GetCurrentFolderFlags(&current),L"读取桌面排列选项失败");
    check(d.view->SetCurrentFolderFlags(gridFlags,0),L"切换桌面排列选项失败");
    try { d.move(moves); } catch(...) { d.view->SetCurrentFolderFlags(gridFlags,current&gridFlags); throw; }
    check(d.view->SetCurrentFolderFlags(gridFlags,flags),L"还原桌面排列选项失败");
}
}
