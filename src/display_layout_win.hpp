#pragma once
#include "display_wait.hpp"
#include <windows.h>
#include <tuple>

namespace mwm::display_wait {
// Query active CCD paths, not just HMONITOR count: two different monitors can
// have the same count and GDI display names can be renumbered after reconnect.
inline Layout readLayout(){
    for(int attempt=0;attempt<3;++attempt){
        UINT32 pathCount=0,modeCount=0;
        if(GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS,&pathCount,&modeCount)!=ERROR_SUCCESS||!pathCount||pathCount>256||modeCount>1024)return {};
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        const LONG result=QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&pathCount,paths.data(),&modeCount,modes.data(),nullptr);
        if(result==ERROR_INSUFFICIENT_BUFFER)continue;
        if(result!=ERROR_SUCCESS)return {};
        Layout layout;layout.reserve(pathCount);
        for(UINT32 i=0;i<pathCount;++i){
            const auto& path=paths[i];
            if(!path.targetInfo.targetAvailable||path.sourceInfo.modeInfoIdx>=modeCount)return {};
            const auto& mode=modes[path.sourceInfo.modeInfoIdx];
            if(mode.infoType!=DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE||!mode.sourceMode.width||!mode.sourceMode.height)return {};
            DISPLAYCONFIG_TARGET_DEVICE_NAME target{};
            target.header.type=DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
            target.header.size=sizeof target;
            target.header.adapterId=path.targetInfo.adapterId;
            target.header.id=path.targetInfo.id;
            std::wstring id;
            if(DisplayConfigGetDeviceInfo(&target.header)==ERROR_SUCCESS&&target.monitorDevicePath[0])id=target.monitorDevicePath;
            else id=L"adapter:"+std::to_wstring(path.targetInfo.adapterId.HighPart)+L":"+std::to_wstring(path.targetInfo.adapterId.LowPart)+L":"+std::to_wstring(path.targetInfo.id);
            const auto& source=mode.sourceMode;
            layout.push_back({std::move(id),static_cast<int>(source.position.x),static_cast<int>(source.position.y),static_cast<int>(source.width),static_cast<int>(source.height),static_cast<int>(path.targetInfo.rotation)});
        }
        std::sort(layout.begin(),layout.end(),[](const Monitor& a,const Monitor& b){return std::tie(a.id,a.x,a.y,a.width,a.height,a.rotation)<std::tie(b.id,b.x,b.y,b.width,b.height,b.rotation);});
        return layout;
    }
    return {};
}
}
