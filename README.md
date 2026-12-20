# HoverZoom

A native Windows x64 background utility for cursor-anchored magnification. A blue magnifying glass in the system tray opens a compact menu. Windows scales the desktop directly, without a separate zoom window or screen capture. GPU use depends on the graphics driver and Windows session.

## Install

[Download the latest Windows x64 MSI](https://github.com/wadud-abbasi/HoverZoom/releases/latest) and run it. It installs for the current user in `%LOCALAPPDATA%\HoverZoom`, starts HoverZoom and registers it for sign-in. To remove it, open **Settings → Apps → Installed apps → HoverZoom → Uninstall**. Windows Installer stops the running process and preserves the TOML.

**Compatibility** — Pointer mode uses an undocumented Windows 11 interface tested on build 26300. Use `monitor = "all"` for the documented desktop-wide API. In testing, a Windows session refused new magnification requests after an earlier process exited without clearing its per-monitor transforms. The same build passed on a fresh, isolated desktop. A successful installation does not establish that Windows has accepted a zoom request.

## Controls

Hold **F13** to zoom at the pointer. Scroll to adjust the level and release to zoom out. **Escape** cancels zoom. The default level is 2×. Wheel input passes to other apps when zoom is off.

| [Zoom level](docs/images/zoom-level.png) | [Pointer speed](docs/images/pointer-speed.png) |
| --- | --- |
| ![Zoom presets in the native tray menu with hold mode selected](docs/images/zoom-level.png) | ![Pointer speed presets with toggle mode and position lock enabled](docs/images/pointer-speed.png) |

Click or right-click the blue **HoverZoom** tray icon to open the [tray menu](docs/images/tray-menu.png). If Windows puts it under **^** by the clock, drag it onto the taskbar to keep it visible. Choose a preset, switch between hold and toggle, restrict zoom to one monitor, hide the pointer, or enable wheel zoom. Opening the menu ends any active zoom.

**Lock zoom position** keeps the view fixed where you started zooming. The mouse can move freely, and wheel zoom stays anchored to that original point. Each activation picks a new point. Leave this option unchecked for the view to follow the pointer.

Changes are saved directly to the live TOML. **Edit Configurations** opens it in Notepad for custom values and key bindings. **Restart HoverZoom** saves pending changes, restores the pointer and relaunches the app with the current TOML. It leaves your Windows session running. **Exit HoverZoom** stops the app until the next launch.

Use any keyboard or device that emits normal Windows button events. For a programmable button, choose a plain key assignment that sends down on press and up on release. A tap-only macro works with toggle mode. Device mappings are separate. The executable and installer do not use vendor software, drivers, or profile files.

## Configuration

Edit `%LOCALAPPDATA%\HoverZoom\hoverzoom.toml`. The [default TOML](hoverzoom.toml) is embedded at build time and written only when the file is missing. The live file reloads within about a second while idle. Keep all keys. Invalid edits leave the previous settings active and add a message to `hoverzoom.log`. On startup, invalid settings prevent launch. Prewarming runs only on launch.

| Setting | Behavior |
|---|---|
| triggers | List such as `["F13", "Ctrl+Alt+Z", "Mouse4"]`. A bare trigger works with or without modifiers. A chord requires exactly the listed modifiers on key-down. Release its final key to end a hold. |
| mode | `"hold"` or `"toggle"`. Repeated key-downs are ignored. Wheel changes the level whenever zoom is active. |
| cancel | Emergency return to 1×. Use a different key from every trigger. |
| monitor | `"pointer"` follows the mouse, restoring the previously selected monitor. `"all"` magnifies the full desktop. |
| lock_position | Default `false`. Set to `true` to keep the initial zoom point and monitor fixed. Older configurations default to unlocked until you change this option. |
| prewarm | Submit the smallest float step above 1× and restore immediately at startup, moving Windows initialization off the first press. |
| level, min_level, max_level | Starting/current level and limits from 1 through 64. A minimum above 1 keeps a saved level visibly zoomed. |
| remember | Save wheel changes to level. Rapid changes may be combined. With false, the new level lasts until restart or configuration reload. |
| wheel, invert_wheel | Enable wheel zoom and reverse its direction. |
| wheel_factor | Multiplier per notch, 1.001 through 10. High-resolution deltas work fractionally. |
| animation_ms, wheel_ms | Button and wheel durations, 0 through 2000 ms. Zero jumps immediately. |
| fps | Target update rate from 30 through 500. The monitor and Windows determine displayed frames. |
| hide_cursor | Hide the system cursor while active. Default false. |
| speed_factor | Temporary multiplier of the Windows pointer speed setting, 0.01 through 1. A value of 1 leaves it unchanged. Speed is system-wide and rounded to the nearest supported setting. Raw-input games may ignore it. |

Keys include A–Z, 0–9, F1–F24, Mouse1–Mouse5 (left, right, middle, back, forward), navigation keys, Escape, Space, Tab, Enter, Backspace, CapsLock, Pause, ScrollLock, PrintScreen, LCtrl, RCtrl, LAlt, RAlt, LShift, RShift, LWin and RWin. Prefix the final key with Ctrl, Alt, Shift or Win using +. For other keys use a [Windows virtual-key code](https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes) such as `VK_0x7C`. Bound keys are intercepted globally. Avoid assigning primary mouse buttons or typing keys without modifiers.

## Build, test and package

Use x64 MSVC with the Windows SDK and Visual Studio Build Tools. The [toml++ 3.4.0](https://github.com/marzer/tomlplusplus/tree/v3.4.0) header is vendored under its MIT license. No runtime package installation is required.

```powershell
.\build.cmd test
.\package.ps1
.\install.ps1
```

`package.ps1` builds the executable, downloads the pinned WiX 3.14.1 build tools, checks the archive's SHA-256 and creates `build\HoverZoom-0.2.2-x64.msi`. Run `build.cmd` alone to build only the executable. Tests use a temporary, noninteractive desktop for native transforms. They assume Windows supports per-monitor zoom and the checked-in defaults are intact. With HoverZoom running, `build\tests.exe tray` checks that Explorer reports its tray icon. The optional `build\tests.exe restart` invokes the tray's restart command and checks for a new process.

`install.ps1` runs the most recently built MSI. Use `-NoStartup` or `-NoLaunch` to opt out of automatic startup or immediate launch. Run `package.ps1` again after editing source files.

```powershell
$app = "$env:LOCALAPPDATA\HoverZoom\HoverZoom.exe"
Start-Process -FilePath $app -ArgumentList '--check' -WindowStyle Hidden -Wait -PassThru
Start-Process -FilePath $app -ArgumentList '--stop' -WindowStyle Hidden -Wait
Start-Process -FilePath $app -WindowStyle Hidden
```

Use `--stop` for a clean exit. This explicitly restores the transform, speed and cursor. Forced termination during zoom may leave session settings altered. Use `.\install.ps1 -Uninstall` to stop the app and remove its startup entry and executable. Configuration, backups and device bindings are preserved.

## Implementation notes

- main.cpp uses low-level input hooks, a dedicated renderer and a separate settings worker. A button edge wakes the renderer immediately. Cubic easing begins with a visible step. Panning uses the physical pointer position and the offset p × (1 − 1/zoom). A high-resolution waitable timer paces updates.
- tray.h uses a hidden Win32 message recipient on its own thread to handle menu clicks and restore the icon after Explorer restarts.
- config.h validates settings and replaces only changed TOML values in a temporary file before a same-directory rename. Save manual edits while zoom is idle.
- display.h uses the [Windows full-screen API](https://learn.microsoft.com/windows/win32/api/magnification/nf-magnification-magsetfullscreentransform) for all screens. Pointer mode uses newer Windows 11 functions identified via Microsoft symbols for Magnification.dll. The ordinal interface is undocumented and may change. Unsupported builds fail closed without switching to desktop-wide zoom. There is no overlay fallback.
- Avoid running a second magnifier. Windows can reject magnification requests even after another process has exited. If a clean restart still reports a declined transform in hoverzoom.log, signing out of Windows and back in creates a fresh desktop. Elevated apps and the secure desktop may not deliver input to standard-user hooks.
- Inspired by [better-magnifier](https://github.com/kaikimax/better-magnifier). This implementation uses original C++ code.
