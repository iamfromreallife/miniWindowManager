# miniWindowManager

## Description

miniWindowManager is a lightweight, portable Windows application that automatically manages window positions, sizes, states and virtual desktop assignments through customizable rules.

Written in native C++20 using the Win32 API, it is designed for low resource consumption, responsiveness and minimal background activity. It uses native 32-bit and 64-bit placement hooks to position windows before they become visible, whenever possible, preserving native Windows animations.

Developed with the assistance of ChatGPT and compiled using Microsoft Visual C++ with statically linked runtimes. No installation or additional runtime dependencies are required.

## Functions

- Automatic window positioning, resizing and state management.
- Instant window placement with native Windows animations.
- Window matching by title, class and executable, including AND and OR operators.
- Drag-and-drop crosshair to create or update rules.
- Multiple profiles with independent rules and settings.
- Expandable categories with animated drag-and-drop organization.
- Multiple-monitor and virtual desktop support.
- Automatic profile reapplication on configurable system events.
- Custom rule icons with automatic icon cache deduplication.
- System tray integration and global keyboard shortcut.
- Automatic startup with Windows.
- Light and dark themes with Windows accent colour integration.
- English and Portuguese language support.

## Installation

1. Download the latest version from the **Releases** section.
2. Extract the archive into a folder of your choice.
3. Run `miniWindowManager.exe`.

Keep the accompanying DLLs and helper executable in the same folder.

The application is fully portable and stores its configuration locally. A fresh installation starts with an empty default profile.

### Compiling from source

Download the source code and run `compile.bat` using Microsoft Visual C++ and the Windows SDK. Alternatively, use `compile-portable.bat` with a portable MSVC toolchain in the local `msvc` folder, or pass its path as the first argument.

The compiled binaries will be available in the `release` folder.
