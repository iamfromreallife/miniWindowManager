#pragma once
#include <cstdint>
#include <string_view>
namespace mwm::matching {
// An explicit taskbar application window is allowed to be owned. Tool and
// no-activate windows are never treated as main windows by the automatic filter.
constexpr bool secondaryWindow(bool owned,bool differentRoot,bool tool,bool appWindow,bool noActivate) noexcept {
 return tool||noActivate||((owned||differentRoot)&&!appWindow);
}

enum class Role { Main, Secondary, SharedClass, Dialog, Picker };
struct Selectors {
    int title{},cls{},program{};
    constexpr int rank() const noexcept {
        // title+class+program, title+class, title+program, class+program,
        // title, class, program. Exact matches break ties within each group.
        const int group=title?(cls?(program?7:6):(program?5:3)):(cls?(program?4:2):(program?1:0));
        return 4*group+(title==1)+(cls==1)+(program==1);
    }
    constexpr bool accepts(Role role) const noexcept {
        if(role==Role::Main||title)return true;
        // An explicitly named dialog class may target dialogs. The owner's
        // class alone cannot distinguish a secondary window of the same class.
        return cls==1&&role!=Role::SharedClass;
    }
    // An unscoped title rule should not delay every unrelated application.
    constexpr bool mayGainTitle(bool empty=false) const noexcept {return title&&(cls||program||empty);}
};
constexpr bool pickerControls(bool shellView,bool navigation,bool fileName,bool tree) noexcept {
    return (shellView&&(navigation||fileName))||(tree&&fileName);
}
constexpr bool pickerClass(std::wstring_view cls) noexcept {
    return cls==L"FilePicker"||cls==L"FilePickerWindow"||cls==L"PickerHost";
}
// No wait on the GUI thread. Unmatched-window probes retry for a short time.
inline constexpr std::uint64_t titleGraceMs=240;
constexpr bool waitForTitle(int pendingRank,Selectors current,std::uint64_t age) noexcept {
    return age<titleGraceMs&&pendingRank>current.rank()&&current.title!=1;
}
}
