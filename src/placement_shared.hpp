#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstddef>
#include "compatibility_exclusions.hpp"
namespace mwm::pre {
inline constexpr wchar_t mappingName[]=L"Local\\miniWindowManager.PrePlacement.v29";
inline constexpr wchar_t traceName[]=L"Local\\miniWindowManager.PrePlacementTrace.v29";
inline constexpr wchar_t firstName[]=L"Local\\miniWindowManager.FirstOwnership.v29";
inline constexpr DWORD magic=0x4D575041;
inline constexpr unsigned capacity=256, chars=512, desktopCapacity=254;
struct Predicate { int mode; int negate; wchar_t value[chars]; };
// Conditions that require data unavailable during native creation. These are
// evaluated by the regular engine, not a separate class of rules.
enum PendingCondition { PredicateData=1, DesktopData=2, DelayData=4, PlacementData=8 };
struct Rule { Predicate title, cls, program; int pendingConditions, priority, move, moveMode, size, x,y,w,h, firstLimit;
 int desktopTarget, matchState, maximize, keepOnScreen, hasDisplay;
 RECT displayBounds, displayWork;
};
struct alignas(8) Snapshot {
 volatile LONG seq; DWORD version,owner,count,uniform96,revision;
 alignas(8) volatile LONG64 updated;
 Rule rules[capacity];
 GUID desktopIds[desktopCapacity];
 DWORD excludedCount,excludeTrayMenus;
 wchar_t excluded[compatibility::capacity][compatibility::nameChars];
};
// Shared across the host and the x64 injected image. Unlike the UI clock,
// unbiased interrupt time excludes system sleep and hibernation.
inline ULONGLONG heartbeatClock(){ULONGLONG t=0;return QueryUnbiasedInterruptTime(&t)?t/10000ULL:GetTickCount64();}
inline ULONGLONG heartbeatStamp(const Snapshot* s){return static_cast<ULONGLONG>(s->updated);}
inline void setHeartbeat(Snapshot* s,ULONGLONG stamp){InterlockedExchange64(&s->updated,static_cast<LONG64>(stamp));}
// Transaction marker shared by the host and both hook architectures. The
// lifetime covers startup activation requests and never delays presentation.
inline constexpr wchar_t keepDesktopProp[]=L"miniWindowManager.BackgroundDesktopMove.v19";
inline constexpr DWORD keepDesktopMs=3000;
inline constexpr wchar_t startupMaximizedProp[]=L"miniWindowManager.StartupMaximized";
inline bool markBackgroundDesktopMove(HWND window){
 const DWORD now=GetTickCount();
 return SetPropW(window,keepDesktopProp,reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(now?now:1)))!=FALSE;
}
inline bool backgroundDesktopMovePending(HWND window){
 const DWORD marked=static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(GetPropW(window,keepDesktopProp)));
 if(!marked)return false;
 if(GetTickCount()-marked<=keepDesktopMs)return true;
 RemovePropW(window,keepDesktopProp);return false;
}
inline MINMAXINFO maximizedWindowLimits(HWND window,const MONITORINFO& monitor,DWORD style){
 const UINT dpi=GetDpiForWindow(window);
 const bool framed=(style&WS_THICKFRAME)!=0;
 const int padding=framed?GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi):0;
 const int xBorder=framed?GetSystemMetricsForDpi(SM_CXSIZEFRAME,dpi)+padding:0;
 const int yBorder=framed?GetSystemMetricsForDpi(SM_CYSIZEFRAME,dpi)+padding:0;
 MINMAXINFO limits{};
 limits.ptMaxPosition={monitor.rcWork.left-monitor.rcMonitor.left-xBorder,monitor.rcWork.top-monitor.rcMonitor.top-yBorder};
 limits.ptMaxSize={monitor.rcWork.right-monitor.rcWork.left+2*xBorder,monitor.rcWork.bottom-monitor.rcWork.top+2*yBorder};
 limits.ptMaxTrackSize=limits.ptMaxSize;
 return limits;
}
// Separate writable admission table: the placement rule snapshot stays read-only.
// Host assignments are authoritative; hook claims cover the asynchronous gap.
inline constexpr unsigned firstCapacity=32;
struct FirstOwner { DWORD hwnd,pid; };
struct FirstOwners { DWORD count,overflow; FirstOwner windows[firstCapacity]; };
struct alignas(8) FirstRow { FirstOwners owners; alignas(8) volatile LONG64 claims[firstCapacity]; };
struct alignas(8) FirstTable { volatile LONG seq; DWORD version,owner,revision,ready,count; FirstRow rows[capacity]; };
static_assert(sizeof(Rule)==3188 && offsetof(Snapshot,rules)==32);
static_assert(sizeof(FirstRow)==520 && offsetof(FirstTable,rows)==24);
inline DWORD windowKey(HWND h){return static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(h));}
inline HWND keyWindow(DWORD key){return reinterpret_cast<HWND>(static_cast<LONG_PTR>(static_cast<LONG>(key)));}
inline LONG64 claimToken(DWORD revision,DWORD key){return static_cast<LONG64>((static_cast<ULONGLONG>(revision)<<32)|key);}
inline DWORD claimRevision(LONG64 value){return static_cast<DWORD>(static_cast<ULONGLONG>(value)>>32);}
inline DWORD claimKey(LONG64 value){return static_cast<DWORD>(value);}
inline LONG64 readClaim(volatile LONG64* slot){return InterlockedCompareExchange64(slot,0,0);}
inline bool exchangeClaim(volatile LONG64* slot,LONG64 before,LONG64 after){return InterlockedCompareExchange64(slot,after,before)==before;}
enum Result { Applied, AlreadyCorrect, NoMatch, UnknownTitleOrPath, ConditionPending, NoGeometry, DpiUnsafe, ClassUnavailable, Ineligible, StaleSnapshot, InvalidGeometry, Fault, AnsiWindow, PositionRequestFailed, PositionConstrained, FirstLimitBlocked, DesktopPending, DelayPending, PlacementPending, FirstLimitUncertain, ResultCount };
struct Trace { volatile LONG counts[2][8][ResultCount]; volatile LONG subclass[3]; volatile LONG browserSubclass[3]; volatile LONG otherSubclass[3]; volatile LONG explorerCreateRecovery; volatile LONG explorerFirstWaitingAttached, explorerFirstRecovered; volatile LONG firstWaitingAttached, firstRecovered; volatile LONG earlyDesktop[3]; volatile LONG desktopActivationsBlocked; }; // [all/Explorer][creation/CBT move/hidden startup/visible startup/pre-activation/pre-commit][result]

}
