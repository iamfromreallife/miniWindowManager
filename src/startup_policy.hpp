#pragma once
#include <cstdint>
#include <string_view>
namespace mwm::startup {
// Native Win32 popup menus (including notification-area context menus) are
// transient UI, never rule targets. Do not blanket-exclude owned windows,
// tool windows or WS_POPUP: real application dialogs may use those styles.
constexpr bool nativePopupMenuClass(std::wstring_view cls) noexcept {
    return cls==L"#32768";
}
// Applications with reported hook/placement compatibility problems must
// bypass both placement engines. Match exact, case-insensitive executable
// basenames independently of user rule predicates.
constexpr bool unmanagedExecutable(std::wstring_view path) noexcept {
    const auto slash=path.find_last_of(L"\\/");
    const auto name=slash==std::wstring_view::npos?path:path.substr(slash+1);
    const auto equals=[&](std::wstring_view expected){
        if(name.size()!=expected.size())return false;
        for(std::size_t i=0;i<name.size();++i){
            auto ch=name[i];if(ch>=L'A'&&ch<=L'Z')ch+=L'a'-L'A';
            if(ch!=expected[i])return false;
        }
        return true;
    };
    return equals(L"wiztree.exe")||equals(L"wiztree64.exe")||
           equals(L"audioextractor.exe")||equals(L"audioextractor64.exe");
}
// Standard dialogs always retain their own creation size. Any other window
// can opt into the same protection through a rule, irrespective of executable.
constexpr bool deferNativeStartupSize(std::wstring_view cls,bool requested=false) noexcept {
    return requested||cls==L"#32770";
}
// A negative caption match is not proof of identity during creation. WinUI
// secondary windows can also temporarily inherit the main window's caption.
// Limit the hidden-peer guard to first-window-only negative-caption WinUI rules.
constexpr bool checkHiddenCaptionPeer(int mode,bool negate,unsigned firstLimit,std::wstring_view cls) noexcept {
    return mode>=1&&mode<=4&&negate&&firstLimit==1&&cls==L"WinUIDesktopWin32WindowClass";
}
constexpr bool deferNegatedStartupCaption(int mode,bool negate,bool known,bool hiddenPeer) noexcept {
    return mode>=1&&mode<=4&&negate&&(!known||hiddenPeer);
}
constexpr std::uint64_t ambiguousCaptionGrace=2000;
enum class FirstAdmission { Allowed, Blocked, Uncertain };
constexpr FirstAdmission firstAdmission(unsigned count,unsigned limit,bool completed,bool uncertain){
    if(count>=limit)return FirstAdmission::Blocked;
    return completed&&!uncertain?FirstAdmission::Allowed:FirstAdmission::Uncertain;
}
// Published owners have priority over tentative claims. A target that already
// owns a slot may continue its startup without counting itself twice.
constexpr FirstAdmission ownershipAdmission(unsigned owners,unsigned claims,unsigned limit,bool selfOwned,bool selfClaimed,bool ready){
    if(!ready||!limit)return FirstAdmission::Uncertain;
    if(selfOwned)return owners<=limit?FirstAdmission::Allowed:FirstAdmission::Blocked;
    if(owners>=limit)return FirstAdmission::Blocked;
    if(selfClaimed)return owners+claims<=limit?FirstAdmission::Allowed:FirstAdmission::Blocked;
    return owners+claims<limit?FirstAdmission::Allowed:FirstAdmission::Blocked;
}
// Heartbeat uses awake time (sleep does not age a valid snapshot).
constexpr bool heartbeatFresh(std::uint64_t stamp,std::uint64_t now){return stamp!=0&&now>=stamp&&now-stamp<=2000;}
constexpr std::uint64_t startupLifetime(bool browser,bool explorer){return browser?8000:explorer?6000:2500;}
constexpr bool startupExpired(bool browser,bool explorer,std::uint64_t age,std::uint64_t visibleAge,bool wasVisible){return age>startupLifetime(browser,explorer)||(explorer&&wasVisible&&visibleAge>2500);}

// No late correction may restore a minimized window or override a drag.
constexpr bool cacheUsable(bool titleKnown,unsigned rule,unsigned count,
                           std::uint32_t cachedRevision,std::uint32_t revision,
                           std::uint32_t cachedOwner,std::uint32_t owner){
    return !titleKnown && rule<count && cachedRevision==revision && cachedOwner==owner;
}
constexpr bool allowVisibleCorrection(bool previouslyMatched,bool lateCaption,
                                      unsigned corrections,std::uint64_t sinceVisible,
                                      bool mouseDown,bool minimized){
    if(mouseDown||minimized||corrections>=3)return false;
    return previouslyMatched ? sinceVisible<=200 : lateCaption&&corrections==0;
}
// Explorer can restore geometry several times during its first show.
constexpr unsigned visibleBudget(bool explorer){return explorer?4u:1u;}
constexpr std::uint64_t chromiumSettleMs=500;
constexpr unsigned chromiumBudget=4;
constexpr bool chromiumStartupAllowed(bool matched,unsigned corrections,std::uint64_t sinceVisible,bool mouseDown,bool minimized){
    return matched&&corrections<chromiumBudget&&sinceVisible<=chromiumSettleMs&&!mouseDown&&!minimized;
}
constexpr bool chromiumFastRetry(std::wstring_view cls,bool mainWindow,bool retry,std::uint64_t interval,bool delayed,bool deferred){
    return mainWindow&&cls==L"Chrome_WidgetWin_1"&&retry&&interval==100&&!delayed&&!deferred;
}
constexpr bool explorerStartupAllowed(bool matched,unsigned corrections,std::uint64_t sinceVisible,bool mouseDown,bool minimized){
    return matched&&corrections<visibleBudget(true)&&sinceVisible<=500&&!mouseDown&&!minimized;
}
constexpr bool precommitAllowed(bool hiding,bool showing,bool noMove,bool noSize,bool minimized,bool maximized){
    return !hiding&&!minimized&&!maximized&&(showing||!noMove||!noSize);
}
// Only a confirmed title update can use the extended browser startup window.
constexpr bool browserLateCaptionAllowed(bool caption,unsigned corrections,bool mouseDown,bool minimized){
    return caption&&corrections<3&&!mouseDown&&!minimized;
}
constexpr bool recentDuplicate(std::uint64_t previous,std::uint64_t now,bool sameRequest){
    return previous&&now>=previous&&now-previous<120&&sameRequest;
}
}
