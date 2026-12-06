#pragma once
#include "desktop.hpp"

struct LayoutChanges {
    size_t global=0,added=0,removed=0,properties=0,members=0;
    size_t total()const{return global+added+removed+properties+members;}
    wstring description()const{
        wstring text=L"本次将应用 "+std::to_wstring(total())+L" 项配置变更。";
        auto line=[&](const wchar_t* title,size_t count){if(count)text+=L"\n"+wstring(title)+L"："+std::to_wstring(count);};
        line(L"全局设置",global);line(L"新增容器",added);line(L"删除容器",removed);
        line(L"容器属性",properties);line(L"图标归属",members);
        return text;
    }
};
inline LayoutChanges layoutChanges(const Settings& saved,const Settings& next){
    LayoutChanges result;
    result.global=(saved.automatic!=next.automatic)+(saved.active!=next.active);
    if(saved.commonStyle && next.commonStyle){
        auto a=*saved.commonStyle,b=*next.commonStyle;
        result.global+=(a.border!=b.border)+(a.background!=b.background)+(a.transparency!=b.transparency)+(a.width!=b.width);
    }else result.global+=saved.commonStyle.has_value()!=next.commonStyle.has_value();
    std::map<int,const layout::Group*> previous;
    for(auto& g:saved.groups)previous.emplace(g.id,&g);
    for(auto& g:next.groups){
        auto it=previous.find(g.id);
        if(it==previous.end()){++result.added;continue;}
        auto& old=*it->second;
        result.properties+=(old.name!=g.name)+(old.monitor!=g.monitor)+(old.x!=g.x)+(old.y!=g.y)+
            (old.columns!=g.columns)+(old.rows!=g.rows)+(old.border!=g.border)+(old.background!=g.background)+
            (old.transparency!=g.transparency)+(old.borderWidth!=g.borderWidth)+(old.order!=g.order);
        if(old.columns==g.columns && old.rows==g.rows && old.explicitGrid!=g.explicitGrid)++result.properties;
        previous.erase(it);
    }
    result.removed=previous.size();
    for(auto& [key,id]:next.assigned){
        auto it=saved.assigned.find(key);
        result.members+=it==saved.assigned.end() || it->second!=id;
    }
    for(auto& [key,id]:saved.assigned)result.members+=!next.assigned.count(key);
    return result;
}
