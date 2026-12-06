#pragma once
#include <algorithm>
#include <cwctype>
#include <map>
#include <set>
#include <string>
#include <string_view>
namespace mwm::icon_cache {
inline std::wstring folded(std::wstring text){
    for(auto& ch:text)ch=static_cast<wchar_t>(std::towlower(ch));
    return text;
}
inline std::wstring filename(std::wstring name){
    for(auto& ch:name)if(ch<32||std::wstring_view(L"<>:\"/\\|?*").find(ch)!=std::wstring_view::npos)ch=L'_';
    if(name.size()>180)name.resize(180);
    // Avoid ending a truncated UTF-16 filename on an unmatched high surrogate.
    if(!name.empty()&&name.back()>=0xd800&&name.back()<=0xdbff)name.pop_back();
    while(!name.empty()&&(name.back()==L'.'||name.back()==L' '))name.pop_back();
    if(name.empty())name=L"Rule";
    auto stem=folded(name.substr(0,name.find(L'.')));
    while(!stem.empty()&&stem.back()==L' ')stem.pop_back();
    if(stem==L"con"||stem==L"prn"||stem==L"aux"||stem==L"nul"||stem==L"conin$"||stem==L"conout$"||
       (stem.size()==4&&(stem.starts_with(L"com")||stem.starts_with(L"lpt"))&&
        std::wstring_view(L"123456789\u00b9\u00b2\u00b3").find(stem[3])!=std::wstring_view::npos))name.insert(name.begin(),L'_');
    return name+L".ico";
}
// Do not overwrite another rule's old cache file during a migration or rename.
// IDs are stable across visual sorting, reordering and category moves.
template<class Less=std::less<>> struct Names {
    std::map<std::wstring,std::wstring,Less> owners;
    std::set<std::wstring,Less> used;
    void reserve(const std::wstring& file,const std::wstring& id){if(!file.empty())owners.try_emplace(folded(file),id);}
    std::wstring claim(const std::wstring& name,const std::wstring& id){
        auto available=[&](const std::wstring& file){
            auto key=folded(file);auto owner=owners.find(key);
            return (owner==owners.end()||owner->second==id)&&used.insert(key).second;
        };
        auto file=filename(name);if(available(file))return file;
        auto base=name.substr(0,100)+L" ("+id.substr(0,48)+L")";
        file=filename(base);if(available(file))return file;
        for(unsigned n=2;;++n){file=filename(base+L"-"+std::to_wstring(n));if(available(file))return file;}
    }
};
}
