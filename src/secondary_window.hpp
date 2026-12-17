#pragma once
namespace mwm::matching {
// An explicit taskbar application window is allowed to be owned. Tool and
// no-activate windows are never treated as main windows by this optional filter.
constexpr bool secondaryWindow(bool owned,bool differentRoot,bool tool,bool appWindow,bool noActivate) noexcept {
 return tool||noActivate||((owned||differentRoot)&&!appWindow);
}
}
