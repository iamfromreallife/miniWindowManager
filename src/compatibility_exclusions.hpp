#pragma once
#include <string_view>
#include <string>
#include <vector>
#include <algorithm>
#include "startup_policy.hpp"
namespace mwm::compatibility {
inline constexpr unsigned capacity=128, nameChars=256;
inline constexpr char optionKey[]="compatibilityExclusions";
inline constexpr std::wstring_view builtIns[]={L"WizTree.exe",L"WizTree64.exe",L"AudioExtractor.exe",L"AudioExtractor64.exe"};
constexpr std::wstring_view basename(std::wstring_view path){const auto i=path.find_last_of(L"\\/");return i==path.npos?path:path.substr(i+1);}
constexpr bool asciiEqual(std::wstring_view a,std::wstring_view b){if(a.size()!=b.size())return false;for(size_t i=0;i<a.size();++i){auto lower=[](wchar_t c){return c>=L'A'&&c<=L'Z'?wchar_t(c+32):c;};if(lower(a[i])!=lower(b[i]))return false;}return true;}
constexpr bool validName(std::wstring_view name){return name.size()>4&&name.size()<nameChars&&asciiEqual(name.substr(name.size()-4),L".exe")&&name.find_first_of(L"\\/:*?\"<>|\r\n")==name.npos&&name.find(L'\0')==name.npos;}
template<class Equal> bool contains(const std::vector<std::wstring>& names,std::wstring_view path,Equal equal){const auto name=basename(path);return std::any_of(names.begin(),names.end(),[&](const auto& n){return equal(n,name);});}
template<class Equal> bool add(std::vector<std::wstring>& names,std::wstring_view name,Equal equal){if(!validName(name)||startup::unmanagedExecutable(name)||names.size()>=capacity||contains(names,name,equal))return false;names.emplace_back(name);return true;}
template<class Equal> std::vector<std::wstring> parse(std::wstring_view text,Equal equal){std::vector<std::wstring> names;while(!text.empty()&&names.size()<capacity){const auto end=text.find(L'\n');add(names,text.substr(0,end),equal);if(end==text.npos)break;text.remove_prefix(end+1);}return names;}
inline std::wstring serialize(const std::vector<std::wstring>& names){std::wstring text;for(const auto& name:names){if(!text.empty())text+=L'\n';text+=name;}return text;}
}
