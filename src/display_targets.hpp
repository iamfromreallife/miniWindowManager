#pragma once
#include "win.hpp"
#include "display_wait.hpp"
#include <cwctype>
namespace mwm {
struct PhysicalDisplay { displays::Screen geometry; HMONITOR monitor{}; std::wstring name; };
// Monitor interface names identify the physical targets rather than the
// volatile DISPLAY1 / DISPLAY2 source numbering. Cloned outputs share a
// desktop surface, so collect every active target for the source.
inline std::vector<PhysicalDisplay> physicalDisplays(){
 std::vector<PhysicalDisplay> result;
 // Query the live display configuration, not the connected-but-inactive
 // device list. The target monitor path is stable across source renumbering.
 struct Target {std::wstring path,name;};
 std::map<std::wstring,std::vector<Target>> targets;
 bool topologyKnown=false;
 for(int retry=0;retry<3;++retry){
  UINT32 paths=0,modes=0;
  if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&paths,&modes)!=ERROR_SUCCESS)break;
  std::vector<DISPLAYCONFIG_PATH_INFO> p(paths);std::vector<DISPLAYCONFIG_MODE_INFO> m(modes);
  const LONG status=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&paths,p.data(),&modes,m.data(),nullptr);
  if(status==ERROR_INSUFFICIENT_BUFFER)continue;
  if(status!=ERROR_SUCCESS)break;
  topologyKnown=true;
  for(UINT32 i=0;i<paths;++i){
   const auto& path=p[i];DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
   source.header.type=DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;source.header.size=sizeof source;
   source.header.adapterId=path.sourceInfo.adapterId;source.header.id=path.sourceInfo.id;
   if(DisplayConfigGetDeviceInfo(&source.header)!=ERROR_SUCCESS){topologyKnown=false;break;}
   auto& list=targets[source.viewGdiDeviceName];
   if(!path.targetInfo.targetAvailable)continue;
   DISPLAYCONFIG_TARGET_DEVICE_NAME target{};target.header.type=DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
   target.header.size=sizeof target;target.header.adapterId=path.targetInfo.adapterId;target.header.id=path.targetInfo.id;
   if(DisplayConfigGetDeviceInfo(&target.header)!=ERROR_SUCCESS||!target.monitorDevicePath[0]){topologyKnown=false;break;}
   list.push_back({target.monitorDevicePath,target.monitorFriendlyDeviceName});
  }
  break;
 }
 struct Context {std::vector<PhysicalDisplay>* result;const std::map<std::wstring,std::vector<Target>>* targets;bool known,failed{};} context{&result,&targets,topologyKnown};
 const auto ok=EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT,LPARAM data)->BOOL{
  auto& ctx=*reinterpret_cast<Context*>(data);
  try {
   MONITORINFOEXW mi{};mi.cbSize=sizeof mi;
   if(!GetMonitorInfoW(monitor,reinterpret_cast<MONITORINFO*>(&mi)))return TRUE;
   std::vector<Target> active;
   if(ctx.known){
    const auto found=ctx.targets->find(mi.szDevice);
    if(found==ctx.targets->end()||found->second.empty())return TRUE;
    active=found->second;
   }else{
    // Remote sessions and some virtual display drivers cannot expose CCD.
    for(DWORD i=0;;++i){DISPLAY_DEVICEW d{};d.cb=sizeof d;
     if(!EnumDisplayDevicesW(mi.szDevice,i,&d,EDD_GET_DEVICE_INTERFACE_NAME))break;
     if((d.StateFlags&DISPLAY_DEVICE_ACTIVE)&&d.DeviceID[0])active.push_back({d.DeviceID,d.DeviceString});
    }
    if(active.empty())active.push_back({mi.szDevice,mi.szDevice});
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
    ctx.result->push_back({{id,static_cast<int>(r.left),static_cast<int>(r.top),static_cast<int>(r.right),static_cast<int>(r.bottom),static_cast<int>(w.left),static_cast<int>(w.top),static_cast<int>(w.right),static_cast<int>(w.bottom)},monitor,source+L" — "+(d.name.empty()?std::wstring(mi.szDevice):d.name)});
   }
  }catch(...){ctx.failed=true;return FALSE;}
  return TRUE;
 },reinterpret_cast<LPARAM>(&context));
 if(!ok||context.failed)return {};
 std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.geometry.id<b.geometry.id;});return result;
}
inline displays::Layout currentDisplayLayout(){displays::Layout layout;for(auto& d:physicalDisplays())layout.push_back(std::move(d.geometry));return layout;}
inline std::optional<displays::Screen> selectedDisplay(const Fields& rule){
 const auto id=get(rule,"mwmDisplay");if(id.empty())return {};
 for(const auto& d:physicalDisplays())if(d.geometry.id==id)return d.geometry;return {};
}
inline bool explicitDisplay(const Fields& r){return num(r,"moveto")&&!get(r,"mwmDisplay").empty();}
inline bool displayMissing(const Fields& r){return explicitDisplay(r)&&!selectedDisplay(r);}
inline bool rememberDisplayPosition(Fields& r,int x,int y){
 if(explicitDisplay(r)){
  const auto display=selectedDisplay(r);
  if(!display||x<display->x||x>=display->right||y<display->y||y>=display->bottom)return false;
  x-=display->x;y-=display->y;
 }
 r["x"]=std::to_string(x);r["y"]=std::to_string(y);return true;
}
// Captures stay in global coordinates for legacy/automatic rules, and use
// the actual monitor identity and local coordinates for explicitly bound rules.
inline void captureDisplayPosition(Fields& rule,const Fields& captured){
 if(get(rule,"mwmDisplay").empty())return;
 POINT p{num(captured,"x"),num(captured,"y")};
 const auto monitor=MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST);
 for(const auto& d:physicalDisplays())if(d.monitor==monitor){rule["mwmDisplay"]=d.geometry.id;rule["x"]=std::to_string(int(p.x)-d.geometry.x);rule["y"]=std::to_string(int(p.y)-d.geometry.y);return;}
}
}
