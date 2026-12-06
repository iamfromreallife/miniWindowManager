#pragma once
#include <string_view>
#include <cstddef>

namespace mwm::matching {
// Single pipe is AND, single comma is OR. Doubled separators are literals.
// AND binds more tightly than OR. Unseparated fields retain exact whitespace.
constexpr bool separator(wchar_t c) noexcept {return c==L'|'||c==L',';}
constexpr bool space(wchar_t c) noexcept {
    return c==L' '||c==L'\t'||c==L'\r'||c==L'\n'||c==L'\v'||c==L'\f';
}
inline std::wstring_view trim(std::wstring_view s) noexcept {
    while(!s.empty()&&space(s.front()))s.remove_prefix(1);
    while(!s.empty()&&space(s.back()))s.remove_suffix(1);
    return s;
}
// Caller-owned scratch keeps the native hook allocation-free. Validate every
// term, even after an OR group succeeds or an AND group fails: a malformed
// expression must not become a broad match, including under negation.
template<class LiteralMatch>
inline bool expression(int mode,bool negate,std::wstring_view pattern,
                       wchar_t* scratch,std::size_t scratchSize,LiteralMatch literalMatch){
    if(!mode)return true;
    if(mode<1||mode>4)return false;
    if(pattern.find_first_of(L"|,")==std::wstring_view::npos)return literalMatch(pattern)!=negate;
    bool compound=false;
    for(std::size_t i=0;i<pattern.size();++i)if(separator(pattern[i])){
        if(i+1<pattern.size()&&pattern[i+1]==pattern[i])++i;
        else compound=true;
    }
    bool any=false,all=true;
    std::size_t start=0;
    for(std::size_t i=0;;){
        if(i<pattern.size()&&!separator(pattern[i])){++i;continue;}
        if(i+1<pattern.size()&&pattern[i+1]==pattern[i]){i+=2;continue;}
        auto term=pattern.substr(start,i-start);
        if(compound){term=trim(term);if(term.empty())return false;}
        if(!any&&all){
            if(term.find(L"||")!=std::wstring_view::npos||term.find(L",,")!=std::wstring_view::npos){
                if(!scratch||scratchSize<term.size())return false;
                std::size_t n=0;
                for(std::size_t j=0;j<term.size();++j){
                    scratch[n++]=term[j];
                    if(separator(term[j])&&j+1<term.size()&&term[j+1]==term[j])++j;
                }
                term={scratch,n};
            }
            all=literalMatch(term);
        }
        if(i==pattern.size())break;
        if(pattern[i]==L','){any=any||all;all=true;}
        start=++i;
    }
    return (any||all)!=negate;
}
}
