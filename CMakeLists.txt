cmake_minimum_required(VERSION 3.21)
project(miniWindowManager LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
option(MWM_HOOK32_ONLY "Build the Win32 placement companion" OFF)
if(MWM_HOOK32_ONLY)
  if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "The placement companion requires an MSVC Win32 build")
  endif()
  add_library(miniWindowManagerHook32 SHARED src/placement_hook.cpp)
  add_executable(miniWindowManagerHookHost32 src/hook_host32.cpp)
  foreach(target miniWindowManagerHook32 miniWindowManagerHookHost32)
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /guard:cf)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(${target} PRIVATE /GUARD:CF /DYNAMICBASE /NXCOMPAT)
    target_link_libraries(${target} PRIVATE user32 ole32 uuid)
  endforeach()
  target_link_libraries(miniWindowManagerHook32 PRIVATE comctl32)
  return()
endif()
add_library(mwm_core STATIC src/core.cpp)
if(WIN32 AND MSVC)
  enable_language(RC)
  add_library(miniWindowManagerHook SHARED src/placement_hook.cpp)
  target_compile_definitions(miniWindowManagerHook PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  target_compile_options(miniWindowManagerHook PRIVATE /utf-8 /W4 /guard:cf)
  set_property(TARGET miniWindowManagerHook PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_options(miniWindowManagerHook PRIVATE /GUARD:CF /DYNAMICBASE /NXCOMPAT)
  target_link_libraries(miniWindowManagerHook PRIVATE user32 comctl32 ole32 uuid)

  set_property(TARGET mwm_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_executable(miniWindowManager WIN32 src/main.cpp src/windows.cpp src/virtual_desktop.cpp src/placement_host.cpp src/saved_position.cpp src/rule_editor.cpp src/rule_icons.cpp src/ui_theme.cpp src/localization.cpp src/windows_startup.cpp resources/app.rc)
  add_dependencies(miniWindowManager miniWindowManagerHook)
  target_include_directories(miniWindowManager PRIVATE resources)
  target_compile_definitions(miniWindowManager PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  target_compile_options(miniWindowManager PRIVATE /utf-8 /W4 /guard:cf)
  set_property(TARGET miniWindowManager PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_options(miniWindowManager PRIVATE /MANIFEST:NO /GUARD:CF /DYNAMICBASE /NXCOMPAT)
  target_link_libraries(miniWindowManager PRIVATE mwm_core user32 gdi32 advapi32 shell32 ole32 uuid dwmapi comctl32 wtsapi32 uxtheme oleaut32 taskschd msimg32 gdiplus)

  if(CMAKE_GENERATOR MATCHES "Visual Studio" AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    include(ExternalProject)
    ExternalProject_Add(placement_companion
      SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
      BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/hook32"
      CMAKE_GENERATOR "${CMAKE_GENERATOR}"
      CMAKE_GENERATOR_PLATFORM Win32
      CMAKE_ARGS -DMWM_HOOK32_ONLY=ON
      BUILD_ALWAYS TRUE
      INSTALL_COMMAND "")
    add_custom_target(copy_placement_companion
      COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:miniWindowManager>"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${CMAKE_CURRENT_BINARY_DIR}/hook32/$<CONFIG>/miniWindowManagerHook32.dll"
        "${CMAKE_CURRENT_BINARY_DIR}/hook32/$<CONFIG>/miniWindowManagerHookHost32.exe"
        "$<TARGET_FILE_DIR:miniWindowManager>"
      DEPENDS placement_companion)
    add_dependencies(miniWindowManager copy_placement_companion)
  endif()
endif()
