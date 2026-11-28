<h1 align="center">LG Hub Lite</h1>

<p align="center"><a href="README.md">简体中文</a> · <a href="README.en.md"><strong>English</strong></a></p>

LG Hub Lite is an onboard profile editor for Logitech G502 mice on 64-bit Windows 10 and 11. **The default build is read-only.** It shows the current DPI, polling rate and active profile. Saving changes requires a write-enabled build and validation files for that mouse.

## Compatible models

| Recognized model | Connection | Hardware testing |
| --- | --- | --- |
| **G502 X LIGHTSPEED** | USB cable and LIGHTSPEED receiver | Verified over both connections |
| G502 Proteus Core, G502 Proteus Spectrum, G502 HERO, G502 X (wired) | USB cable | Pending |
| G502 LIGHTSPEED, G502 X PLUS, G502 X PLUS Millennium Falcon | USB cable and LIGHTSPEED receiver | Pending |

G502 HERO includes SE and K/DA editions that share its device ID. G502 X LIGHTSPEED testing covered DPI, native button bindings, four polling rates, persistence after power cycling and restoration from backup. [Hardware results and measured polling rates (Chinese)](docs/testing.md#g502-x-lightspeed-实机结果)

## Getting started

1. **Connect and read.** Plug in the USB cable or receiver, run `LG Hub Lite.exe` from the extracted portable folder, and select the mouse under **设备连接** (Device connection). If a wireless mouse is asleep, wake it and select **重新读取** (Reload). For a source checkout, see [Build and test](#build-and-test).
2. **Enable saving.** Close G HUB, Onboard Memory Manager (OMM) and Logitech Gaming Software. In a write-enabled build, select **选取验收文件夹** (Choose validation folder) and open the folder prepared for this mouse. You can skip this step to browse settings. [Required validation files](#device-writes-and-recovery)
3. **Edit and save.** Choose the target profile under **编辑配置** (Profile to edit), make your changes, then select **保存到鼠标** (Save to mouse). A successful save activates the edited profile and the selected DPI stage. If the mouse is in host mode, the editor asks for confirmation before switching to onboard mode.

### Profile settings

- Set up to five **DPI stages**, choose a default and set a Shift stage if the mouse supports it. On the ruler, a filled dot marks the active stage and a ring marks the selection. Each label shows the stage number and DPI. Higher values sit farther above the ruler. Click a stage to preview it, then drag or type to adjust it. Discarding the draft restores the previous running DPI.
- The **polling rate** page lists the supported frequencies and their report intervals. After a change, compare the saved rate with the draft. The window header shows the rate the mouse is currently using.
- **Button bindings** on the primary layer support mouse actions, keystrokes with or without modifiers, media keys, and DPI or profile actions. Buttons can also be disabled. The original left button (protocol slot `0`) is protected. Macro and lighting settings are outside the editor's scope.
- Copy a saved **onboard profile** into a free slot or disable a profile while keeping at least one enabled. The header shows the active profile. The **编辑配置** selector chooses the profile to edit. The **tray menu** switches between saved profiles and DPI stages and preserves any draft. Hover over the tray icon to see the battery level. Use the gear button to choose what happens when the window closes and whether the app starts at sign-in.

## Device writes and recovery

The validation folder needs `acceptance.txt` and two independent, matching captures from the same mouse, firmware and onboard configuration.

| Mouse type | First capture | Second capture |
| --- | --- | --- |
| Receiver-capable | Connect by USB cable, save `wired.lghsnap` | Switch to the receiver, save `wireless.lghsnap` |
| Wired only | Connect by USB cable, save `wired.lghsnap` | Unplug and reconnect the mouse, save `wired-repeat.lghsnap` |

The app checks the device identity, firmware and onboard format. Record the verified physical layout in `acceptance.txt`. Button changes are limited to the slots and actions covered by that record. Keep captures and backups local. They contain a device identifier and the original settings. [Capture and validation instructions (Chinese)](docs/testing.md#只读诊断与本机验收)

Before a persistent write, the app rereads the device, saves a complete configuration snapshot in `%LOCALAPPDATA%\LGHubLite\backups` and verifies the backup from disk. A failed backup, a conflicting application or an external configuration change blocks the write. After saving a profile, the app verifies the data byte for byte before activating it and checking the running DPI and polling rate.

If the connection drops or the result is uncertain, select **重新读取** (Reload) first. The app does not automatically retry writes or roll them back. To recover, select **恢复备份** (Restore backup), choose an original backup from the same mouse and confirm which enabled profile to restore. [Save and restore checks (Chinese)](docs/testing.md#写入与恢复顺序)

## Build and test

Use CMake 3.21+ and a 64-bit C++20 toolchain. Run the following commands in PowerShell from the repository root with MinGW-w64 (GCC 10+).

```powershell
$buildDir = 'build-readonly'
cmake -S . -B $buildDir -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DLGH_ENABLE_DEVICE_WRITES=OFF
cmake --build $buildDir --parallel 4
ctest --test-dir $buildDir --output-on-failure
```

The build directory contains `LG Hub Lite.exe` and the `lghub-lite-cli.exe` diagnostic tool. To build a write-enabled version after local validation, set `$buildDir` to `build-write` and `LGH_ENABLE_DEVICE_WRITES` to `ON`. The app still checks the validation files at runtime. [CLI usage and offline draft examples (Chinese)](docs/testing.md)

The following command assembles a portable folder with the GUI, both READMEs, the testing guide and license files. The CLI stays in the build directory.

```powershell
cmake --install $buildDir --prefix "$buildDir/portable"
```

<details>
<summary>Visual Studio 2022 (MSVC)</summary>

```powershell
cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64 -DLGH_ENABLE_DEVICE_WRITES=OFF
cmake --build build-msvc --config Release
ctest --test-dir build-msvc -C Release --output-on-failure
```

The executables are in `build-msvc/Release/`. To package this build, set `$buildDir` to `build-msvc` in the packaging commands above and pass `--config Release` to `cmake --install`.

</details>

Protocol references, image credits and runtime licenses are listed in the [third-party notices](THIRD_PARTY_NOTICES.md).
