#pragma once
#include "win.hpp"
#include "display_wait.hpp"
#include <cwctype>
namespace mwm {
struct PhysicalDisplay { displays::Screen geometry; HMONITOR monitor{}; std::wstring name; UINT dpiX=96,dpiY=96; };
namespace detail {
using GetDpiForMonitorFn=HRESULT(WINAPI*)(HMONITOR,int,UINT*,UINT*);
inline GetDpiForMonitorFn monitorDpiProc() noexcept {
 static const GetDpiForMonitorFn fn=[]() noexcept -> GetDpiForMonitorFn {
  HMODULE sh=GetModuleHandleW(L"shcore.dll");
  if(!sh)sh=LoadLibraryExW(L"shcore.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
  return sh?reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(sh,"GetDpiForMonitor")):nullptr;
 }();
 return fn;
}
inline std::vector<PhysicalDisplay> queryPhysicalDisplays(bool* allMonitors96=nullptr){
 std::vector<PhysicalDisplay> result;
 if(allMonitors96)*allMonitors96=GetDpiForSystem()==96;
 // Query the live display configuration, not the connected-but-inactive
 // device list. The target monitor path is stable across source renumbering.
 // Resolve fallback per source so one transient path does not degrade all IDs.
 struct Target {std::wstring path,name;};
 std::map<std::wstring,std::vector<Target>> targets;
 bool ccdAvailable=false;
 for(int retry=0;retry<3;++retry){
  UINT32 paths=0,modes=0;
  if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&paths,&modes)!=ERROR_SUCCESS)break;
  if(!paths){ccdAvailable=true;break;}
  std::vector<DISPLAYCONFIG_PATH_INFO> p(paths);std::vector<DISPLAYCONFIG_MODE_INFO> m(modes);
  const LONG status=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths,p.data(),&modes,m.data(),nullptr);
  if(status==ERROR_INSUFFICIENT_BUFFER)continue;
  if(status!=ERROR_SUCCESS)break;
  ccdAvailable=true;
  for(UINT32 i=0;i<paths;++i){
   const auto& path=p[i];DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
   source.header.type=DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;source.header.size=sizeof source;
   source.header.adapterId=path.sourceInfo.adapterId;source.header.id=path.sourceInfo.id;
   if(DisplayConfigGetDeviceInfo(&source.header)!=ERROR_SUCCESS||!source.viewGdiDeviceName[0])continue;
   auto& list=targets[source.viewGdiDeviceName];
   if(!path.targetInfo.targetAvailable)continue;
   DISPLAYCONFIG_TARGET_DEVICE_NAME target{};target.header.type=DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
   target.header.size=sizeof target;target.header.adapterId=path.targetInfo.adapterId;target.header.id=path.targetInfo.id;
   if(DisplayConfigGetDeviceInfo(&target.header)==ERROR_SUCCESS&&target.monitorDevicePath[0])
    list.push_back({target.monitorDevicePath,target.monitorFriendlyDeviceName});
  }
  break;
 }
 const auto dpiFn=monitorDpiProc();
 struct Context {std::vector<PhysicalDisplay>* result;const std::map<std::wstring,std::vector<Target>>* targets;GetDpiForMonitorFn dpiFn;bool ccdAvailable,all96{true},failed{};} context{&result,&targets,dpiFn,ccdAvailable,GetDpiForSystem()==96&&dpiFn!=nullptr};
 const auto ok=EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT,LPARAM data)->BOOL{
  auto& ctx=*reinterpret_cast<Context*>(data);
  try {
   MONITORINFOEXW mi{};mi.cbSize=sizeof mi;
   if(!GetMonitorInfoW(monitor,reinterpret_cast<MONITORINFO*>(&mi)))return TRUE;
   UINT dpiX=96,dpiY=96;
   if(ctx.dpiFn){
    if(FAILED(ctx.dpiFn(monitor,0,&dpiX,&dpiY))){dpiX=dpiY=GetDpiForSystem();ctx.all96=false;}
    else if(dpiX!=96||dpiY!=96)ctx.all96=false;
   }else ctx.all96=false;
   std::vector<Target> active;
   const auto found=ctx.targets->find(mi.szDevice);
   if(found!=ctx.targets->end()&&!found->second.empty()){
    active=found->second;
   }else{
    // Per-source fallback for virtual/indirect display drivers or remote sessions.
    for(DWORD i=0;;++i){DISPLAY_DEVICEW d{};d.cb=sizeof d;
     if(!EnumDisplayDevicesW(mi.szDevice,i,&d,EDD_GET_DEVICE_INTERFACE_NAME))break;
     if((d.StateFlags&DISPLAY_DEVICE_ACTIVE)&&d.DeviceID[0])active.push_back({d.DeviceID,d.DeviceString});
    }
    // Only fall back to volatile DISPLAYn names when CCD itself is unavailable
    // (such as RDP); during an active CCD transition, skip half-ready paths.
    if(active.empty()&&!ctx.ccdAvailable)active.push_back({mi.szDevice,mi.szDevice});
   }
   const auto& r=mi.rcMonitor;const auto& w=mi.rcWork;
   std::wstring source=mi.szDevice;const auto pos=source.find(L"DISPLAY");
   if(pos!=std::wstring::npos)source=source.substr(pos+7);
   // Cloned physical displays have separate identities but share the same
   // coordinates. Listing them individually also detects a missing clone.
   for(auto& d:active){
    for(auto& ch:d.path)ch=static_cast<wchar_t>(std::towlower(ch));
    const auto id=narrow(d.path);if(id.empty())continue;
    if(std::any_of(ctx.result->begin(),ctx.result->end(),[&](const auto& existing){return existing.geometry.id==id;}))continue;
    ctx.result->push_back({{id,static_cast<int>(r.left),static_cast<int>(r.top),static_cast<int>(r.right),static_cast<int>(r.bottom),static_cast<int>(w.left),static_cast<int>(w.top),static_cast<int>(w.right),static_cast<int>(w.bottom)},monitor,source+L" — "+(d.name.empty()?std::wstring(mi.szDevice):d.name),dpiX,dpiY});
   }
  }catch(...){ctx.failed=true;return FALSE;}
  return TRUE;
 },reinterpret_cast<LPARAM>(&context));
 if(!ok||context.failed){if(allMonitors96)*allMonitors96=false;return {};}
 if(allMonitors96)*allMonitors96=!result.empty()&&context.all96;
 std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.geometry.id<b.geometry.id;});
 return result;
}
struct DisplaySnapshotCache {
 std::vector<PhysicalDisplay> displays;
 displays::Layout layout;
 uint64_t readAt{};
 bool uniform96{},dirty{true};
};
inline DisplaySnapshotCache& displayCache() noexcept {
 static thread_local DisplaySnapshotCache cache;
 return cache;
}
}
inline void invalidateDisplayCache() noexcept {detail::displayCache().dirty=true;}
inline const detail::DisplaySnapshotCache& cachedDisplaySnapshot(bool force=false){
 auto& cache=detail::displayCache();
 const uint64_t now=GetTickCount64();
 if(force||cache.dirty||cache.displays.empty()||now-cache.readAt>=500){
  bool all96=false;
  auto fresh=detail::queryPhysicalDisplays(&all96);
  displays::Layout layout;layout.reserve(fresh.size());
  for(const auto& d:fresh)layout.push_back(d.geometry);
  cache.displays=std::move(fresh);
  cache.layout=std::move(layout);
  cache.uniform96=all96;
  cache.readAt=now;
  cache.dirty=false;
 }
 return cache;
}
inline std::vector<PhysicalDisplay> physicalDisplays(bool force=false){return cachedDisplaySnapshot(force).displays;}
inline displays::Layout currentDisplayLayout(bool force=false){return cachedDisplaySnapshot(force).layout;}
inline bool displaysUniform96(bool force=false){return cachedDisplaySnapshot(force).uniform96;}
inline std::optional<displays::Screen> selectedDisplayById(std::string_view id){
 if(id.empty())return {};
 for(const auto& d:cachedDisplaySnapshot(false).displays)if(d.geometry.id==id)return d.geometry;
 return {};
}
inline const PhysicalDisplay* selectedPhysicalDisplayById(std::string_view id){
 if(id.empty())return nullptr;
 for(const auto& d:cachedDisplaySnapshot(false).displays)if(d.geometry.id==id)return &d;
 return nullptr;
}
inline std::optional<displays::Screen> selectedDisplay(const Fields& rule){
 return selectedDisplayById(get(rule,"mwmDisplay"));
}
inline bool explicitDisplay(const Fields& r){return num(r,"moveto")&&!get(r,"mwmDisplay").empty();}
inline bool displayMissing(const Fields& r){return explicitDisplay(r)&&!selectedDisplay(r);}
inline bool rememberDisplayPosition(Fields& r,int x,int y){
 if(explicitDisplay(r)){
  const auto display=selectedDisplay(r);
  if(!display||x<display->x||x>=display->right||y<display->y||y>=display->bottom)return false;
  x-=display->x;y-=display->y;
 }
 const auto sx=std::to_string(x),sy=std::to_string(y);
 if(get(r,"x")==sx&&get(r,"y")==sy)return false;
 r["x"]=sx;r["y"]=sy;return true;
}
// Captures stay in global coordinates for legacy/automatic rules, and use
// the actual monitor identity and local coordinates for explicitly bound rules.
inline void captureDisplayPosition(Fields& rule,const Fields& captured){
 if(get(rule,"mwmDisplay").empty())return;
 POINT p{num(captured,"x"),num(captured,"y")};
 const auto monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
 for(const auto& d:cachedDisplaySnapshot(false).displays)if(d.monitor==monitor){rule["mwmDisplay"]=d.geometry.id;rule["x"]=std::to_string(int(p.x)-d.geometry.x);rule["y"]=std::to_string(int(p.y)-d.geometry.y);return;}
}
}
