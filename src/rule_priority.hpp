#pragma once
#include "core.hpp"
#include "secondary_window.hpp"

namespace mwm::matching {
// Negated/empty fields restrict a match, but do not identify a target.
inline int positiveMode(const Fields& f,const char* mode,const char* negate,const char* value){
    const int m=num(f,mode);
    if(m<1||m>4||num(f,negate))return 0;
    const auto it=f.find(value);
    return it!=f.end()&&!it->second.empty()?m:0;
}
inline Selectors selectors(const Fields& f){
    return {positiveMode(f,"cmpcaption","notcaption","caption"),
            positiveMode(f,"cmpwndclss","notwndclss","wndclss"),
            positiveMode(f,"cmpprogram","notprogram","program")};
}
enum class MatchResult { Yes, Invalid, NoSelector, Class, Program, Secondary, Title, State, Desktop };
template<class Compare>
inline MatchResult identify(const Fields& f,Role role,const std::wstring& title,
                            const std::wstring& cls,const std::wstring& path,Compare compare){
 using R=MatchResult;
 if(!num(f,"cmpcaption")&&!num(f,"cmpwndclss")&&!num(f,"cmpprogram"))return R::NoSelector;
 if(!compare(f,"wndclss","cmpwndclss","notwndclss",cls))return R::Class;
 if(!(get(f,"mwmImported")=="1"&&get(f,"program").empty())&&
    !compare(f,"program","cmpprogram","notprogram",path))return R::Program;
 if(role!=matching::Role::Main&&!selectors(f).accepts(role))return R::Secondary;
 if(!compare(f,"caption","cmpcaption","notcaption",title))return R::Title;
 return R::Yes;
}
struct RankedRule {
    size_t index;
    Selectors fields;
};
// Only sort indices. Profile order breaks ties and remains the storage order
// for categories, saved geometry, first-window limits and edit operations.
inline std::vector<RankedRule> priorityOrder(const std::vector<Fields>& rules){
    std::vector<RankedRule> order;
    order.reserve(rules.size());
    for(size_t i=0;i<rules.size();++i)order.push_back({i,selectors(rules[i])});
    std::stable_sort(order.begin(),order.end(),[](auto a,auto b){
        return a.fields.rank()>b.fields.rank();
    });
    return order;
}
}
