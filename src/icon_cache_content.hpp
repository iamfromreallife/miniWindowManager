#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include "icon_cache_names.hpp"
#include <map>
#include <optional>
#include <string>
#include <vector>
#include <cwctype>
#include <span>
#include <string_view>
#include <cstring>
#include "core.hpp"

namespace mwm::icon_cache {
namespace fs=std::filesystem;
// Size is a fast rejection, not proof of identity. Hash buckets reduce disk
// reads, but a full byte comparison is always required before sharing a file.
struct Fingerprint {
    std::uintmax_t size{};
    std::uint64_t hash{};
    bool operator<(const Fingerprint& b)const{return size<b.size||(size==b.size&&hash<b.hash);}
};
inline std::optional<Fingerprint> fingerprint(const fs::path& path){
    std::error_code ec;
    const auto size=fs::file_size(path,ec);
    if(ec||size==0)return {};
    std::ifstream in(path,std::ios::binary);if(!in)return {};
    std::array<char,16384> buf{};
    std::uint64_t hash=14695981039346656037ull;std::uintmax_t total=0;
    while(in.read(buf.data(),static_cast<std::streamsize>(buf.size()))||in.gcount()){
        const auto n=in.gcount();total+=static_cast<std::uintmax_t>(n);
        for(std::streamsize i=0;i<n;++i){hash^=static_cast<unsigned char>(buf[static_cast<std::size_t>(i)]);hash*=1099511628211ull;}
    }
    if(in.bad()||!in.eof()||total!=size)return {};
    return Fingerprint{size,hash};
}
inline bool identical(const fs::path& a,const fs::path& b){
    std::error_code ec;const auto size=fs::file_size(a,ec);if(ec||!size)return false;
    if(fs::file_size(b,ec)!=size||ec)return false;
    std::ifstream left(a,std::ios::binary),right(b,std::ios::binary);if(!left||!right)return false;
    std::array<char,16384> x{},y{};std::uintmax_t remaining=size;
    while(remaining){
        const auto n=static_cast<std::streamsize>(std::min<std::uintmax_t>(remaining,x.size()));
        if(!left.read(x.data(),n)||!right.read(y.data(),n)||!std::equal(x.data(),x.data()+n,y.data()))return false;
        remaining-=static_cast<std::uintmax_t>(n);
    }
    return left.peek()==std::char_traits<char>::eof()&&right.peek()==std::char_traits<char>::eof()&&!left.bad()&&!right.bad();
}
inline bool icoExtension(const fs::path& path){
    auto ext=path.extension().wstring();for(auto& c:ext)c=static_cast<wchar_t>(std::towlower(c));return ext==L".ico";
}
// Old automatic cache collision suffixes are not separate icon identities.
// Strip every trailing " (N)" with N >= 2, but not ordinary parenthetical names.
inline std::optional<fs::path> numberedOriginal(const fs::path& path){
    if(path.has_parent_path()||!icoExtension(path))return {};
    auto stem=path.stem().wstring();bool changed=false;
    while(!stem.empty()&&stem.back()==L')'){
        const auto start=stem.rfind(L" (");if(start==std::wstring::npos||start==0)break;
        auto n=std::wstring_view(stem).substr(start+2,stem.size()-start-3);
        if(n.empty()||n.front()==L'0'||!std::all_of(n.begin(),n.end(),[](wchar_t ch){return ch>=L'0'&&ch<=L'9';})||(n.size()==1&&n.front()<L'2'))break;
        stem.resize(start);changed=true;
    }
    if(!changed)return {};
    return fs::path(stem+L".ico");
}
inline std::wstring automaticName(const std::wstring& title){
    auto name=filename(title);auto base=numberedOriginal(fs::path(name));return base?base->wstring():name;
}
inline bool customFile(const fs::path& path){return path.parent_path()==fs::path(L"Custom");}
inline bool customName(const fs::path& file){
    const auto name=file.filename().wstring();std::string ascii;ascii.reserve(name.size());
    for(auto ch:name){if(static_cast<unsigned long>(ch)>127)return false;ascii.push_back(static_cast<char>(ch));}
    return validCustomIconName(ascii);
}
inline std::vector<fs::path> files(const fs::path& root,bool customOnly=false){
    std::vector<fs::path> result;
    auto add=[&](const fs::path& relative){
        std::error_code ec;
        if(!relative.empty()&&!fs::is_directory(fs::symlink_status(root/relative,ec)))return;
        if(ec)return;
        for(fs::directory_iterator it(root/relative,ec),end;!ec&&it!=end;it.increment(ec)){
            std::error_code statusError;
            if(!fs::is_regular_file(it->symlink_status(statusError))||statusError||!icoExtension(it->path()))continue;
            // Custom files have strict GUID names. Do not repurpose arbitrary user files there.
            if(!relative.empty()&&!customName(it->path()))continue;
            result.push_back(relative/it->path().filename());
        }
    };
    add(L"Custom");if(!customOnly)add(fs::path{});
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){
        if(customFile(a)!=customFile(b))return !customFile(a);
        if(bool(numberedOriginal(a))!=bool(numberedOriginal(b)))return !numberedOriginal(a);
        // Prefer readable unsuffixed names over old GUID-suffixed duplicates.
        const auto an=a.filename().wstring(),bn=b.filename().wstring();
        if(an.size()!=bn.size())return an.size()<bn.size();
        return an<bn;
    });
    return result;
}
// Compare the exact serialized ICO bytes before allocating a filename.
// A different file size is sufficient to reject a candidate, never to accept one.
inline bool identicalBytes(const fs::path& path,std::span<const std::uint8_t> bytes){
    if(bytes.empty())return false;
    std::error_code ec;
    if(fs::file_size(path,ec)!=bytes.size()||ec)return false;
    std::ifstream in(path,std::ios::binary);if(!in)return false;
    std::array<char,16384> buf{};
    for(std::size_t offset=0;offset<bytes.size();){
        const auto n=std::min(buf.size(),bytes.size()-offset);
        if(!in.read(buf.data(),static_cast<std::streamsize>(n))||std::memcmp(buf.data(),bytes.data()+offset,n)!=0)return false;
        offset+=n;
    }
    return in.peek()==std::char_traits<char>::eof()&&!in.bad();
}
inline std::optional<fs::path> findIdentical(const fs::path& root,std::span<const std::uint8_t> bytes){
    if(bytes.empty())return {};
    for(const auto& file:files(root))if(!numberedOriginal(file)&&identicalBytes(root/file,bytes))return file;
    return {};
}
// Legacy custom values are GUID filenames under Custom. New custom references
// may point directly to a shared ICO in the root, with an explicit cache: prefix.
inline std::optional<fs::path> customRefPath(std::string_view value){
    if(validCustomIconName(value))return fs::path(L"Custom")/fs::path(value);
    constexpr std::string_view prefix="cache:";
    if(!value.starts_with(prefix))return {};
    const auto name=value.substr(prefix.size());
    if(name.empty()||name.size()>1024||name.find_first_of("/\\:<>\"|?*")!=std::string_view::npos)return {};
    for(unsigned char c:name)if(c<32)return {};
    try{
        auto path=fs::path(std::u8string(name.begin(),name.end()));
        if(path.has_root_path()||path.filename()!=path||!icoExtension(path)||path.stem().empty())return {};
        return path;
    }catch(...){return {};}
}
inline std::string customRefValue(const fs::path& path){
    if(customFile(path)&&customName(path))return path.filename().string();
    if(path.has_root_path()||path.filename()!=path||!icoExtension(path))return {};
    const auto name=path.u8string();
    std::string value="cache:";value.append(reinterpret_cast<const char*>(name.data()),name.size());
    return customRefPath(value)?value:std::string{};
}
template<class Less=std::less<>> using Aliases=std::map<std::wstring,std::wstring,Less>;
// Numbered legacy files intentionally use the unsuffixed original, even if
// the old icon was captured at another resolution. For an orphaned numbered
// file, first publish an unnumbered copy. Never remove a file at this stage.
template<class Less=std::less<>,class Usable,class Publish>
Aliases<Less> numberedAliases(const fs::path& root,Usable usable,Publish publish){
    Aliases<Less> aliases;
    for(const auto& file:files(root)){
        auto original=numberedOriginal(file);if(!original)continue;
        std::error_code ec;
        if(!fs::exists(root/ *original,ec)&&!ec&&usable(root/file))publish(root/file,root/ *original);
        if(usable(root/ *original))aliases.emplace(file.wstring(),original->wstring());
    }
    return aliases;
}
// Preserve every index record, including inactive-profile rules. Refuse to
// rewrite a malformed index, so cleanup cannot silently discard references.
struct IndexRecord {std::string id,file,executable;};
inline bool readIndex(std::istream& in,std::vector<IndexRecord>& records){
    std::string header;if(!std::getline(in,header)||header!="MWM_ICON_CACHE_2")return false;
    std::vector<IndexRecord> parsed;
    for(;;){in>>std::ws;if(in.eof())break;if(!in)return false;
        IndexRecord r;if(!(in>>std::quoted(r.id)>>std::quoted(r.file)>>std::quoted(r.executable)))return false;
        parsed.push_back(std::move(r));
    }
    if(in.bad())return false;records=std::move(parsed);return true;
}
inline std::string writeIndex(const std::vector<IndexRecord>& records){
    std::ostringstream out;out<<"MWM_ICON_CACHE_2\n";
    for(const auto& r:records)out<<std::quoted(r.id)<<' '<<std::quoted(r.file)<<' '<<std::quoted(r.executable)<<'\n';
    return out.str();
}
template<class Less=std::less<>> Aliases<Less> duplicates(const fs::path& root,bool customOnly=false){
    Aliases<Less> aliases;
    std::map<Fingerprint,std::vector<fs::path>> groups;
    for(const auto& file:files(root,customOnly)){
        auto key=fingerprint(root/file);if(!key)continue;
        auto& candidates=groups[*key];
        auto match=std::find_if(candidates.begin(),candidates.end(),[&](const auto& candidate){return identical(root/file,root/candidate);});
        if(match!=candidates.end())aliases.emplace(file.wstring(),match->wstring());else candidates.push_back(file);
    }
    return aliases;
}
template<class Less> void verifyAliases(const fs::path& root,Aliases<Less>& aliases){
    for(auto it=aliases.begin();it!=aliases.end();){
        if(!identical(root/it->first,root/it->second))it=aliases.erase(it);else ++it;
    }
}
template<class Less> std::wstring canonicalName(const Aliases<Less>& aliases,const std::wstring& name){
    const auto found=aliases.find(name);return found==aliases.end()?name:found->second;
}
// All persisted sources of custom overrides, including new-rule defaults and templates.
template<class ConfigType,class Callback> void visitCustomRefs(ConfigType& c,Callback&& cb){
    auto visit=[&](auto& fields){for(auto& [key,value]:fields)if(key=="mwmCustomIcon"||key=="default.mwmCustomIcon")cb(value);};
    visit(c.options);
    for(auto& profile:c.profiles){visit(profile.options);visit(profile.extra);for(auto& rule:profile.rules)visit(rule);for(auto& rule:profile.templates)visit(rule);}
}
// Commit all custom references before any redundant file can be removed.
template<class Less> bool remapCustomRefs(Config& c,const Aliases<Less>& aliases){
    bool changed=false;
    visitCustomRefs(c,[&](std::string& value){
        auto relative=customRefPath(value);if(!relative)return;
        auto found=aliases.find(relative->wstring());
        if(found==aliases.end())return;
        auto canonical=customRefValue(fs::path(found->second));
        if(canonical.empty()||canonical==value)return;
        value=std::move(canonical);changed=true;
    });
    return changed;
}

}
