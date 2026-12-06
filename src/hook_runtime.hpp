#pragma once
#include "placement_shared.hpp"
#include <objbase.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace mwm::pre {
#ifdef _WIN64
inline constexpr wchar_t hookCachePrefix[]=L"miniWindowManager-hook-";
inline constexpr wchar_t hookImageName[]=L"miniWindowManagerHook.dll";
#else
inline constexpr wchar_t hookCachePrefix[]=L"miniWindowManager-hook32-";
inline constexpr wchar_t hookImageName[]=L"miniWindowManagerHook32.dll";
#endif
inline constexpr wchar_t hookHelperName[]=L"miniWindowManagerHookHost32.exe";
inline std::wstring hookStopName(DWORD pid){return L"Local\\miniWindowManager.Hook32.Stop."+std::to_wstring(pid);}

inline HOOKPROC cbtExport(HMODULE module){
#ifdef _WIN64
 return reinterpret_cast<HOOKPROC>(GetProcAddress(module,"PlacementCbtProc"));
#else
 return reinterpret_cast<HOOKPROC>(GetProcAddress(module,"_PlacementCbtProc@12"));
#endif
}
inline HOOKPROC messageExport(HMODULE module){
#ifdef _WIN64
 return reinterpret_cast<HOOKPROC>(GetProcAddress(module,"PlacementMessageProc"));
#else
 return reinterpret_cast<HOOKPROC>(GetProcAddress(module,"_PlacementMessageProc@12"));
#endif
}
struct RuntimeHooks {
 HMODULE module{};
 HHOOK cbt{},messages{};
 std::filesystem::path directory;
 DWORD error{};
 bool complete() const{return cbt&&messages;}
};
inline std::filesystem::path hookTempRoot(){
 wchar_t path[32768]{};auto n=GetTempPathW(static_cast<DWORD>(std::size(path)),path);
 return n&&n<std::size(path)?std::filesystem::path(path):std::filesystem::path{};
}
inline bool sameHookImage(const std::filesystem::path& path,const std::vector<char>& source){
 std::ifstream file(path,std::ios::binary|std::ios::ate);
 if(!file||file.tellg()!=static_cast<std::streamoff>(source.size()))return false;
 file.seekg(0);std::vector<char> bytes(source.size());
 return file.read(bytes.data(),static_cast<std::streamsize>(bytes.size()))&&bytes==source;
}
inline RuntimeHooks installRuntimeHooks(const std::filesystem::path& source){
 RuntimeHooks result;auto root=hookTempRoot();
 if(root.empty()){result.error=ERROR_PATH_NOT_FOUND;return result;}
 std::ifstream input(source,std::ios::binary|std::ios::ate);
 if(!input){result.error=ERROR_FILE_NOT_FOUND;return result;}
 auto size=input.tellg();if(size<=0||size>32*1024*1024){result.error=ERROR_BAD_EXE_FORMAT;return result;}
 input.seekg(0);std::vector<char> bytes(static_cast<size_t>(size));
 if(!input.read(bytes.data(),static_cast<std::streamsize>(bytes.size()))){result.error=ERROR_READ_FAULT;return result;}
 std::vector<std::filesystem::path> candidates;
 WIN32_FIND_DATAW data{};auto pattern=root/(std::wstring(hookCachePrefix)+L"*");
 auto find=FindFirstFileW(pattern.c_str(),&data);
 if(find!=INVALID_HANDLE_VALUE){
  do{
   std::wstring name=data.cFileName;constexpr size_t prefix=std::size(hookCachePrefix)-1;
   if(name.size()!=prefix+38||name.compare(0,prefix,hookCachePrefix)!=0||name[prefix]!=L'{'||name.back()!=L'}'||
      !(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||(data.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))continue;
   GUID id{};if(SUCCEEDED(CLSIDFromString(name.c_str()+prefix,&id)))candidates.push_back(root/name);
  }while(FindNextFileW(find,&data));
  FindClose(find);
 }
 // Windows has a session-wide table of hook module paths. Allocating a new
 // GUID path on every start eventually exhausts it (SetWindowsHookEx: 126).
 // Reuse cached paths, including those from previous releases. CopyFile refuses
 // to overwrite an image still mapped by another process; never force an unload.
 for(size_t index=0;index<=candidates.size();++index){
  const bool fresh=index==candidates.size();std::filesystem::path dir;
  if(fresh){
   GUID id{};wchar_t text[40]{};
   if(FAILED(CoCreateGuid(&id))||!StringFromGUID2(id,text,40)){result.error=ERROR_GEN_FAILURE;break;}
   dir=root/(std::wstring(hookCachePrefix)+text);
   if(!CreateDirectoryW(dir.c_str(),nullptr)){result.error=GetLastError();break;}
  }else dir=candidates[index];
  auto path=dir/hookImageName;auto attrs=GetFileAttributesW(path.c_str());
  if(attrs!=INVALID_FILE_ATTRIBUTES&&(attrs&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))continue;
  if(!sameHookImage(path,bytes)&&!CopyFileW(source.c_str(),path.c_str(),fresh?TRUE:FALSE)){result.error=GetLastError();continue;}
  auto module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
  if(!module){result.error=GetLastError();continue;}
  auto cbtProc=cbtExport(module);
  auto messageProc=messageExport(module);
  if(!cbtProc||!messageProc){result.error=ERROR_PROC_NOT_FOUND;FreeLibrary(module);continue;}
  auto cbt=SetWindowsHookExW(WH_CBT,cbtProc,module,0);
  if(!cbt){result.error=GetLastError();FreeLibrary(module);continue;}
  auto messages=SetWindowsHookExW(WH_CALLWNDPROCRET,messageProc,module,0);
  if(messages)return {module,cbt,messages,dir,0};
  result.error=GetLastError();
  // Keep the module referenced if unhooking fails. The host can retry cleanup.
  if(!UnhookWindowsHookEx(cbt))return {module,cbt,nullptr,dir,result.error};
  FreeLibrary(module);
 }
 return result;
}
}
