#include "win.hpp"
#include "placement_shared.hpp"
#include <servprov.h>
#include <objectarray.h>
#include <cwchar>
namespace mwm { namespace {
using Microsoft::WRL::ComPtr;
GUID guid(const wchar_t* text){GUID id{};CLSIDFromString(text,&id);return id;}
struct Desktop: IUnknown {
    virtual HRESULT STDMETHODCALLTYPE IsViewVisible(IUnknown*,BOOL*)=0;
    virtual HRESULT STDMETHODCALLTYPE GetId(GUID*)=0;
};
struct DesktopManager: IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetCount(UINT*)=0;
    virtual HRESULT STDMETHODCALLTYPE MoveViewToDesktop(IUnknown*,Desktop*)=0;
    virtual HRESULT STDMETHODCALLTYPE CanViewMoveDesktops(IUnknown*,BOOL*)=0;
    virtual HRESULT STDMETHODCALLTYPE GetCurrentDesktop(Desktop**)=0;
    virtual HRESULT STDMETHODCALLTYPE GetDesktops(IObjectArray**)=0;
    virtual HRESULT STDMETHODCALLTYPE GetAdjacentDesktop(Desktop*,UINT,Desktop**)=0;
    virtual HRESULT STDMETHODCALLTYPE SwitchDesktop(Desktop*)=0;
};
struct ViewCollection: IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetViews(IObjectArray**)=0;
    virtual HRESULT STDMETHODCALLTYPE GetViewsByZOrder(IObjectArray**)=0;
    virtual HRESULT STDMETHODCALLTYPE GetViewsByAppUserModelId(PCWSTR,IObjectArray**)=0;
    virtual HRESULT STDMETHODCALLTYPE GetViewForHwnd(HWND,IUnknown**)=0;
};
struct PinnedViews: IUnknown {
    virtual HRESULT STDMETHODCALLTYPE IsAppIdPinned(PCWSTR,BOOL*)=0;
    virtual HRESULT STDMETHODCALLTYPE PinAppId(PCWSTR)=0;
    virtual HRESULT STDMETHODCALLTYPE UnpinAppId(PCWSTR)=0;
    virtual HRESULT STDMETHODCALLTYPE IsViewPinned(IUnknown*,BOOL*)=0;
    virtual HRESULT STDMETHODCALLTYPE PinView(IUnknown*)=0;
    virtual HRESULT STDMETHODCALLTYPE UnpinView(IUnknown*)=0;
};
constexpr GUID windowOnAllDesktops{0xC2DDEA68,0x66F2,0x4CF9,{0x82,0x64,0x1B,0xFD,0x00,0xFB,0xBB,0xAC}};
bool shellDisconnected(HRESULT hr){return hr==RPC_E_DISCONNECTED||hr==HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE);}
DWORD buildNumber(){using Fn=LONG(WINAPI*)(OSVERSIONINFOW*);auto fn=reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));OSVERSIONINFOW v{};v.dwOSVersionInfoSize=sizeof v;return fn&&fn(&v)==0?v.dwBuildNumber:0;}
struct Api {
    ComPtr<IVirtualDesktopManager> publicManager;
    ComPtr<IServiceProvider> shell;
    ComPtr<DesktopManager> manager;
    ComPtr<ViewCollection> views;
    ComPtr<PinnedViews> pinnedViews;
    GUID desktopIid{};
    ULONGLONG nextConnect{}, lastRead{};
    HRESULT lastResult=E_PENDING, viewResult=E_PENDING, moveResult=E_PENDING, pinResult=E_PENDING;
    HRESULT lookupResult=E_PENDING, canMoveResult=E_PENDING, internalMoveResult=E_PENDING, publicMoveResult=E_PENDING;
    std::wstring stage=L"not attempted";
    std::vector<ComPtr<Desktop>> objects;
    std::vector<GUID> ids;
    HRESULT connectShell(){
        if(shell)return S_OK;
        const auto clsid=guid(L"{C2F03A33-21F5-47FA-B4BB-156362A2F239}");
        return CoCreateInstance(clsid,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(shell.ReleaseAndGetAddressOf()));
    }
    bool connect(){
        if(manager)return true;
        auto now=GetTickCount64();if(now<nextConnect)return false;nextConnect=now+1000;
        auto build=buildNumber();GUID managerIid{};
        if(build>=26100){managerIid=guid(L"{53F5CA0B-158F-4124-900C-057158060B27}");desktopIid=guid(L"{3F07F4BE-B107-441A-AF0F-39D82529072C}");}
        else if(build>=19041&&build<=19045){managerIid=guid(L"{F31574D6-B682-4CDC-BD56-1827860ABEC6}");desktopIid=guid(L"{FF72FFDD-BE7E-43FC-9C03-AD81681E88E4}");}
        else {lastResult=E_NOTIMPL;return false;}
        // Request the exact known interface IID, never call a guessed alternative vtable.
        auto service=guid(L"{C5E0CDCA-7B6E-41B2-9FC4-D93975CC467B}");
        lastResult=connectShell();
        if(FAILED(lastResult)||!shell)return false;
        lastResult=shell->QueryService(service,managerIid,reinterpret_cast<void**>(manager.ReleaseAndGetAddressOf()));
        return SUCCEEDED(lastResult)&&manager;
    }
    void reset(){objects.clear();ids.clear();pinnedViews.Reset();views.Reset();manager.Reset();shell.Reset();publicManager.Reset();nextConnect=0;lastRead=0;}
    bool publicReady(){return publicManager||SUCCEEDED(CoCreateInstance(CLSID_VirtualDesktopManager,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(publicManager.ReleaseAndGetAddressOf())));}
    bool windowId(HWND h,GUID& id){if(!publicReady()||!publicManager)return false;auto hr=publicManager->GetWindowDesktopId(h,&id);if(SUCCEEDED(hr))return true;if(hr==RPC_E_DISCONNECTED||hr==HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE))publicManager.Reset();return false;}
    bool refresh(bool force=false){
        auto now=GetTickCount64();if(!force&&lastRead&&now-lastRead<250)return !ids.empty();
        lastRead=now;
        if(!connect()){ids.clear();objects.clear();return false;}
        // The live Shell object array, not the persisted registry, defines order and count.
        ComPtr<IObjectArray> array;UINT actual=0;
        lastResult=manager->GetDesktops(array.GetAddressOf());
        if(FAILED(lastResult)||!array){auto hr=lastResult;reset();lastResult=FAILED(hr)?hr:E_UNEXPECTED;return false;}
        lastResult=array->GetCount(&actual);
        if(SUCCEEDED(lastResult)){UINT reported=0;auto hr=manager->GetCount(&reported);if(SUCCEEDED(hr)&&reported!=actual){ids.clear();objects.clear();lastResult=E_UNEXPECTED;return false;}}
        if(FAILED(lastResult)||!actual||actual>254){ids.clear();objects.clear();if(SUCCEEDED(lastResult))lastResult=E_UNEXPECTED;return false;}
        std::vector<ComPtr<Desktop>> nextObjects;std::vector<GUID> nextIds;nextObjects.reserve(actual);nextIds.reserve(actual);
        for(UINT i=0;i<actual;++i){ComPtr<Desktop> d;GUID id{};lastResult=array->GetAt(i,desktopIid,reinterpret_cast<void**>(d.GetAddressOf()));if(FAILED(lastResult)||!d){ids.clear();objects.clear();return false;}lastResult=d->GetId(&id);if(FAILED(lastResult)||IsEqualGUID(id,GUID_NULL)){ids.clear();objects.clear();return false;}for(auto& prior:nextIds)if(IsEqualGUID(id,prior)){ids.clear();objects.clear();lastResult=E_UNEXPECTED;return false;}nextIds.push_back(id);nextObjects.push_back(std::move(d));}
        ids=std::move(nextIds);objects=std::move(nextObjects);lastResult=S_OK;return true;
    }
    bool viewReady(){if(views)return true;viewResult=connectShell();if(FAILED(viewResult))return false;auto iid=guid(L"{1841C6D7-4F9D-42C0-AF41-8747538F10E5}");viewResult=shell->QueryService(iid,iid,reinterpret_cast<void**>(views.ReleaseAndGetAddressOf()));return SUCCEEDED(viewResult)&&views;}
    HRESULT getPinnedViews(){
        if(pinnedViews)return S_OK;
        const auto service=guid(L"{B5A399E7-1C87-46B8-88E9-FC5747B171BD}");
        const auto iid=guid(L"{4CE81583-1E4C-4632-A621-07A53543148F}");
        return shell->QueryService(service,iid,reinterpret_cast<void**>(pinnedViews.ReleaseAndGetAddressOf()));
    }
};
Api& api(){static Api a;return a;}
std::wstring hrText(HRESULT hr){wchar_t text[16]{};swprintf_s(text,L"0x%08lX",static_cast<unsigned long>(hr));return text;}
}
void resetVirtualDesktops(){api().reset();}
std::wstring virtualDesktopLastMove(){auto& a=api();return a.stage+L"; view="+hrText(a.lookupResult)+L"; canMove="+hrText(a.canMoveResult)+L"; internal="+hrText(a.internalMoveResult)+L"; public="+hrText(a.publicMoveResult);}
int virtualDesktopCount(){auto& a=api();return a.refresh(true)?static_cast<int>(a.ids.size()):0;}
std::vector<GUID> virtualDesktopIds(){auto& a=api();return a.refresh()?a.ids:std::vector<GUID>{};}
int windowDesktopTarget(HWND h){auto& a=api();GUID id{};if(!a.windowId(h,id))return -1;if(IsEqualGUID(id,windowOnAllDesktops))return desktopPinTarget;if(!a.refresh())return -1;for(size_t i=0;i<a.ids.size();++i)if(IsEqualGUID(id,a.ids[i]))return static_cast<int>(i);return -1;}
int windowDesktopIndex(HWND h){const int target=windowDesktopTarget(h);return target==desktopPinTarget?-1:target;}
int currentVirtualDesktopIndex(){
 auto& a=api();ComPtr<Desktop> current;GUID id{};
 if(!a.refresh()||FAILED(a.manager->GetCurrentDesktop(current.GetAddressOf()))||!current||FAILED(current->GetId(&id)))return -1;
 for(size_t i=0;i<a.ids.size();++i)if(IsEqualGUID(id,a.ids[i]))return static_cast<int>(i);
 return -1;
}
HRESULT switchVirtualDesktop(int index){
 auto& a=api();if(index<0||index>=254)return E_INVALIDARG;
 if(!a.refresh(true))return a.lastResult;
 if(static_cast<size_t>(index)>=a.objects.size())return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
 const auto target=a.objects[index];
 auto hr=a.manager->SwitchDesktop(target.Get());
 if(shellDisconnected(hr))a.reset();
 return hr;
}
bool windowHasDesktop(HWND h){GUID id{};return api().windowId(h,id)&&!IsEqualGUID(id,GUID_NULL);}
bool windowOnCurrentDesktop(HWND h){auto& a=api();BOOL current=FALSE;return a.publicReady()&&a.publicManager&&SUCCEEDED(a.publicManager->IsWindowOnCurrentVirtualDesktop(h,&current))&&current;}
bool maximizeBackgroundWindow(HWND h){
    if(!IsWindow(h)||IsIconic(h))return false;
    if(IsZoomed(h))return true;
    MONITORINFO monitor{sizeof monitor};
    if(!GetMonitorInfoW(MonitorFromWindow(h,MONITOR_DEFAULTTONEAREST),&monitor))return false;
    const auto style=GetWindowLongPtrW(h,GWL_STYLE);
    auto limits=pre::maximizedWindowLimits(h,monitor,static_cast<DWORD>(style));
    if(GetWindowThreadProcessId(h,nullptr)==GetCurrentThreadId())SendMessageW(h,WM_GETMINMAXINFO,0,reinterpret_cast<LPARAM>(&limits));
    if(limits.ptMaxSize.x<=0||limits.ptMaxSize.y<=0||!IsWindow(h))return false;
    SetLastError(ERROR_SUCCESS);
    if(!SetWindowLongPtrW(h,GWL_STYLE,style|WS_MAXIMIZE)&&GetLastError()!=ERROR_SUCCESS)return false;
    const auto flags=SWP_NOACTIVATE|SWP_NOZORDER|SWP_FRAMECHANGED|SWP_ASYNCWINDOWPOS;
    if(SetWindowPos(h,nullptr,monitor.rcMonitor.left+limits.ptMaxPosition.x,monitor.rcMonitor.top+limits.ptMaxPosition.y,
                    limits.ptMaxSize.x,limits.ptMaxSize.y,flags))return true;
    SetWindowLongPtrW(h,GWL_STYLE,style);
    return false;
}
static HRESULT setWindowPinned(HWND h,bool pin){
    if(!IsWindow(h))return E_INVALIDARG;
    auto& a=api();
    const auto finish=[&](HRESULT hr){if(shellDisconnected(hr))a.reset();a.pinResult=hr;return hr;};
    if(!a.viewReady())return finish(FAILED(a.viewResult)?a.viewResult:E_NOINTERFACE);
    auto hr=a.getPinnedViews();
    if(FAILED(hr)||!a.pinnedViews)return finish(FAILED(hr)?hr:E_NOINTERFACE);
    ComPtr<IUnknown> view;
    hr=a.views->GetViewForHwnd(h,view.GetAddressOf());
    if(FAILED(hr)||!view)return finish(FAILED(hr)?hr:E_PENDING);
    BOOL pinned=FALSE;
    hr=a.pinnedViews->IsViewPinned(view.Get(),&pinned);
    if(FAILED(hr))return finish(hr);
    if((pinned!=FALSE)==pin)return finish(S_OK);
    hr=pin?a.pinnedViews->PinView(view.Get()):a.pinnedViews->UnpinView(view.Get());
    if(FAILED(hr))return finish(hr);
    hr=a.pinnedViews->IsViewPinned(view.Get(),&pinned);
    return finish(FAILED(hr)?hr:(pinned!=FALSE)==pin?S_OK:S_FALSE);
}
std::wstring virtualDesktopDiagnostics(){auto& a=api();int count=virtualDesktopCount();return L"Virtual desktops (live Shell)\r\nWindows build: "+std::to_wstring(buildNumber())+L"\r\nCount: "+(count?std::to_wstring(count):std::wstring(L"unavailable"))+L"\r\nEnumeration: "+hrText(a.lastResult)+L"\r\nView service: "+hrText(a.viewResult)+L"\r\nGetViewForHwnd: "+hrText(a.lookupResult)+L"\r\nCanViewMoveDesktops: "+hrText(a.canMoveResult)+L"\r\nMoveViewToDesktop: "+hrText(a.internalMoveResult)+L"\r\nPublic MoveWindowToDesktop: "+hrText(a.publicMoveResult)+L"\r\nLast pin or unpin: "+hrText(a.pinResult)+L"\r\nLast move: "+hrText(a.moveResult)+L" ("+a.stage+L")\r\n";}
HRESULT placeVirtualDesktop(HWND h,int index){
    if(index<0||!IsWindow(h))return E_INVALIDARG;
    if(index==desktopPinTarget)return setWindowPinned(h,true);
    auto& a=api();bool marked=false,unpinned=false;
    const bool alreadyGuarded=pre::backgroundDesktopMovePending(h);
    auto done=[&](HRESULT hr,const wchar_t* stage){
        if(unpinned&&FAILED(hr))setWindowPinned(h,true);
        if(marked&&!alreadyGuarded&&FAILED(hr))RemovePropW(h,pre::keepDesktopProp);
        a.moveResult=hr;a.stage=stage;return hr;
    };
    a.lookupResult=a.canMoveResult=a.internalMoveResult=a.publicMoveResult=E_PENDING;
    if(!a.refresh())return done(FAILED(a.lastResult)?a.lastResult:E_PENDING,L"desktop enumeration");
    if(static_cast<size_t>(index)>=a.ids.size()&&(!a.refresh(true)||static_cast<size_t>(index)>=a.ids.size()))return done(HRESULT_FROM_WIN32(ERROR_NOT_FOUND),L"desktop index out of range");
    const GUID wanted=a.ids[index];GUID current{};
    ComPtr<Desktop> active;GUID activeId{};
    if(SUCCEEDED(a.manager->GetCurrentDesktop(active.GetAddressOf()))&&active&&SUCCEEDED(active->GetId(&activeId))&&
       !IsEqualGUID(activeId,GUID_NULL)){
        if(IsEqualGUID(activeId,wanted))RemovePropW(h,pre::keepDesktopProp);
        else marked=pre::markBackgroundDesktopMove(h);
    }
    if(a.windowId(h,current)&&IsEqualGUID(current,wanted)){
        BOOL local=FALSE;
        if(IsEqualGUID(activeId,GUID_NULL)&&a.publicManager&&
           SUCCEEDED(a.publicManager->IsWindowOnCurrentVirtualDesktop(h,&local))&&!local)pre::markBackgroundDesktopMove(h);
        return done(S_OK,L"already on target");
    }
    auto verify=[&](){GUID actual{};return a.windowId(h,actual)&&IsEqualGUID(actual,wanted);};
    // The documented API can reject windows owned by another process, so
    // use it as a fallback only and verify the actual destination.
    auto fallback=[&](HRESULT original,const wchar_t* stage){
        if(a.publicReady()&&a.publicManager&&IsWindow(h)&&!IsIconic(h)){
            a.publicMoveResult=a.publicManager->MoveWindowToDesktop(h,wanted);
            if(SUCCEEDED(a.publicMoveResult))return done(verify()?S_OK:S_FALSE,L"public move / verification");
        }
        return done(original,stage);
    };
    if(IsIconic(h))return done(E_PENDING,L"window minimized");
    if(IsEqualGUID(current,windowOnAllDesktops)){
        const auto hr=setWindowPinned(h,false);
        if(hr!=S_OK)return done(hr,L"unpin before moving");
        unpinned=true;
        if(verify())return done(S_OK,L"unpinned on target desktop");
    }
    if(!a.viewReady())return fallback(FAILED(a.viewResult)?a.viewResult:E_PENDING,L"view service");
    ComPtr<IUnknown> view;a.lookupResult=a.views->GetViewForHwnd(h,view.GetAddressOf());
    if(FAILED(a.lookupResult)||!view)return fallback(FAILED(a.lookupResult)?a.lookupResult:E_PENDING,L"GetViewForHwnd");
    BOOL canMove=FALSE;a.canMoveResult=a.manager->CanViewMoveDesktops(view.Get(),&canMove);
    // Some Shell versions do not implement this optional query. The move
    // itself remains the authority; respect explicit false/access denial.
    if(FAILED(a.canMoveResult)&&a.canMoveResult!=E_NOTIMPL)return fallback(a.canMoveResult,L"CanViewMoveDesktops");
    if(SUCCEEDED(a.canMoveResult)&&!canMove)return done(E_ACCESSDENIED,L"Shell reports view cannot move");
    if(!IsWindow(h)||IsIconic(h))return done(E_PENDING,L"window no longer available");
    a.internalMoveResult=a.manager->MoveViewToDesktop(view.Get(),a.objects[index].Get());
    if(FAILED(a.internalMoveResult))return fallback(a.internalMoveResult,L"MoveViewToDesktop");
    return done(verify()?S_OK:S_FALSE,L"internal move / verification");
}
}
