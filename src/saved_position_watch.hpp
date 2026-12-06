#pragma once
#include "win.hpp"
#include <array>
#include <mutex>

namespace mwm {
// Reconcile one confirmed rectangle while its rule is active.
class SavedPositionWatch {
    std::mutex mutex;
    HKEY key{};
    HANDLE changed{};
    PTP_WAIT wait{};
    std::wstring prefix;
    std::wstring path;
    RECT target{};
    bool watching=false;

    bool arm() const {
        return RegNotifyChangeKeyValue(key,FALSE,REG_NOTIFY_CHANGE_LAST_SET|REG_NOTIFY_THREAD_AGNOSTIC,changed,TRUE)==ERROR_SUCCESS;
    }
    void update() const {
        constexpr std::array suffixes{L".left",L".top",L".right",L".bottom"};
        const std::array desired{target.left,target.top,target.right,target.bottom};
        std::array<DWORD,4> old{};
        std::array<std::wstring,4> names;
        for(size_t i=0;i<names.size();++i){
            names[i]=prefix.empty()?suffixes[i]+1:prefix+suffixes[i];
            DWORD size=sizeof(DWORD);
            if(RegGetValueW(key,nullptr,names[i].c_str(),RRF_RT_REG_DWORD,nullptr,&old[i],&size)!=ERROR_SUCCESS)return;
        }
        for(size_t i=0;i<names.size();++i){
            const auto value=static_cast<DWORD>(desired[i]);
            if(old[i]!=value)RegSetValueExW(key,names[i].c_str(),0,REG_DWORD,reinterpret_cast<const BYTE*>(&value),sizeof value);
        }
    }
    static void CALLBACK onChange(PTP_CALLBACK_INSTANCE,void* context,PTP_WAIT,TP_WAIT_RESULT){
        auto& self=*static_cast<SavedPositionWatch*>(context);
        std::lock_guard lock(self.mutex);
        if(!self.watching)return;
        // Rearm before reading so writes during the update trigger another pass.
        self.watching=self.arm();
        try{self.update();}catch(const std::exception&){}
        if(self.watching)SetThreadpoolWait(self.wait,self.changed,nullptr);
    }
public:
    void stop(){
        {
            std::lock_guard lock(mutex);
            watching=false;
            if(wait)SetThreadpoolWait(wait,nullptr,nullptr);
        }
        if(wait){WaitForThreadpoolWaitCallbacks(wait,TRUE);CloseThreadpoolWait(wait);wait=nullptr;}
        if(changed){CloseHandle(changed);changed=nullptr;}
        if(key){RegCloseKey(key);key=nullptr;}
        prefix.clear();
        path.clear();
    }
    ~SavedPositionWatch(){stop();}

    void enforce(const std::wstring& keyPath,std::wstring name,const RECT& rectangle){
        {
            std::lock_guard lock(mutex);
            if(watching&&path==keyPath&&prefix==name&&EqualRect(&target,&rectangle))return;
        }
        stop();
        if(RegOpenKeyExW(HKEY_CURRENT_USER,keyPath.c_str(),0,KEY_QUERY_VALUE|KEY_SET_VALUE|KEY_NOTIFY,&key)!=ERROR_SUCCESS)return;
        path=keyPath;
        prefix=std::move(name);
        target=rectangle;
        changed=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(changed)wait=CreateThreadpoolWait(onChange,this,nullptr);
        if(!wait||!arm()){stop();return;}
        watching=true;
        update();
        SetThreadpoolWait(wait,changed,nullptr);
    }
    bool active(){std::lock_guard lock(mutex);return watching;}
};
}
