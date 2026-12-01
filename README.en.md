<h1 align="center">LG Hub Lite</h1>

<p align="center">
  <a href="README.md">简体中文</a> | English
</p>

<p align="center">
  Lightweight native Win32 (C++20) onboard profile editor for Logitech G502 mice on 64-bit Windows 10/11
</p>

<p align="center">
  <a href="#compatible-models">Compatible models</a> ·
  <a href="#features-and-limitations">Features &amp; limitations</a> ·
  <a href="#getting-started">Getting started</a> ·
  <a href="#device-writes-and-recovery">Writes &amp; recovery</a> ·
  <a href="#build-and-test">Build &amp; test</a> ·
  <a href="#contributing">Contributing</a> ·
  <a href="#license-and-notices">License &amp; notices</a>
</p>

LG Hub Lite reads and configures onboard profiles on Logitech G502 mice directly over Logitech HID++ 2.0, without installing or running Logitech G HUB or Onboard Memory Manager (OMM).

The default build enables device writes (`LGH_ENABLE_DEVICE_WRITES=ON`). You can browse settings and preview runtime DPI when the device allows it before loading your validation files. Saving, restoring backups, and switching from the tray require two matching read-only captures and a hardware-checked validation record. Before each persistent write, the app backs up the full onboard memory to `%LOCALAPPDATA%\LGHubLite\backups` and then verifies written data byte for byte. A read-only build disables device writes and DPI previews.

## Screenshots

<p align="center">
  <img src="docs/images/dpi.png" alt="DPI settings showing five sensitivity stages and the active stage" width="740">
</p>
<p align="center">
  <sub>DPI settings view (the screenshots show the current Win32 interface with sample device data).</sub>
</p>

<details>
<summary>More screenshots (button mapping &amp; system tray menu)</summary>

<table>
  <tr>
    <td align="center" width="72%"><b>Primary-Layer Button Mapping</b></td>
    <td align="center" width="28%"><b>System Tray Menu</b></td>
  </tr>
  <tr>
    <td align="center">
      <img src="docs/images/button-mapping.png" alt="Primary-layer button mapping with a G502 X LIGHTSPEED diagram and binding controls" width="100%">
    </td>
    <td align="center">
      <img src="docs/images/tray.png" alt="System tray menu showing the battery level, the active DPI stage, and the profile switcher" width="224">
    </td>
  </tr>
</table>

<p align="center">
  <sub>Hovering over the system tray icon shows the current battery level, and the tray menu supports viewing the current battery level, switching DPI stages, and switching onboard profiles.</sub>
</p>

</details>

## Components

- `LG Hub Lite.exe`: Native Win32 desktop editor for viewing status, editing onboard profiles, previewing DPI, switching profiles/DPI from the tray, and restoring backups.
- `lghub-lite-cli.exe`: Command-line diagnostic and validation tool for enumerating HID collections, capturing and comparing `.lghsnap` files, verifying physical buttons, testing offline patches, and running CLI save/restore flows.

## Compatible models

| Recognized model | Connection | Hardware testing |
| --- | --- | --- |
| **G502 X LIGHTSPEED** | USB cable and LIGHTSPEED receiver | Verified over both connections |
| G502 Proteus Core, G502 Proteus Spectrum, G502 HERO, G502 X (wired) | USB cable | Pending |
| G502 LIGHTSPEED, G502 X PLUS, G502 X PLUS Millennium Falcon | USB cable and LIGHTSPEED receiver | Pending |

G502 HERO includes SE and K/DA editions that share its device ID. G502 X LIGHTSPEED testing covered DPI, native button bindings, four polling rates, persistence after power cycling and restoration from backup. [Hardware results and measured polling rates (Chinese)](docs/testing.md#g502-x-lightspeed-实机结果)

> [!TIP]
> Owners of pending G502 models—and other Logitech HID++ 2.0 mice beyond the G502 series—are welcome to share hardware verification results or contribute support. See [Contributing](#contributing).

## Features and limitations

### Features

- **DPI stages**: Configure up to five DPI stages, enable or disable individual slots, and choose a default stage plus a Shift stage when supported. On the ruler, a filled dot marks the active stage and a ring marks the selection, with `stage · DPI` tags elevated by DPI value. Click a stage, drag a marker, or type a value to preview runtime DPI live; discarding the draft restores the previous running DPI.
- **Polling rate**: Lists supported frequencies and report intervals, letting you compare the saved profile rate, the draft rate, and the live rate shown in the header.
- **Primary-layer button bindings**: Supports mouse actions, single keys, keyboard shortcuts with 8 individual left/right modifiers (Left/Right Ctrl, Shift, Alt, Win), 7 media keys, native DPI/profile actions, and disabled buttons. The original left button (protocol slot `0`) is protected and at least one normal left click must remain. G502 X LIGHTSPEED displays interactive top/side diagrams for its 11-button layout, while other models edit by protocol slot index; untouched secondary-layer and unknown bindings are preserved.
- **Onboard profiles**: View the active profile in the header, choose a profile under **编辑配置** (Profile to edit), copy an existing profile into a free slot, or disable a profile while keeping at least one enabled.
- **System tray & app settings**: Check the battery level and switch saved profiles or DPI stages from the tray menu while keeping any open draft. The tray tooltip also shows the battery level. Under **应用设置** (App settings), configure window-close behavior (ask every time, hide to tray, exit, or minimize to taskbar with tray icon) and launch at Windows sign-in.

### Scope and limitations

- **Platform**: 64-bit Windows 10 and 11 only.
- **UI language**: The GUI is currently in Simplified Chinese only (key UI labels are noted alongside English names below).
- **Conflicting software**: Close Logitech G HUB, Onboard Memory Manager (OMM), and Logitech Gaming Software before previewing DPI, switching profiles, or saving to the mouse.
- **Out of scope**: Macros and RGB lighting are not supported. Writable button slots and actions are restricted to what your local `acceptance.txt` covers.

## Getting started

Download and extract `lg-hub-lite-v0.1.1-win64.zip` from [GitHub Releases](https://github.com/REEEEEAAAAAL/lg-hub-lite/releases/tag/v0.1.1). The ZIP contains `LG Hub Lite.exe`, `lghub-lite-cli.exe`, `README.md`, `README.en.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`, `docs/testing.md`, and the MinGW-w64 runtime notices under `licenses/`. Run `Get-FileHash .\lg-hub-lite-v0.1.1-win64.zip -Algorithm SHA256` in PowerShell and compare it with the SHA-256 shown next to the ZIP under Assets on the same release page.

1. **Connect and read.** Plug in the USB cable or receiver, run `LG Hub Lite.exe` from the portable folder, and select your mouse under **设备连接** (Device connection). If a wireless mouse is asleep, wake it and select **重新读取** (Reload). You can stop here for read-only inspection.
2. **Enable saving.** Close G HUB, OMM, and Logitech Gaming Software. Prepare the validation folder for this mouse using `lghub-lite-cli.exe` as described under [Device writes and recovery](#device-writes-and-recovery), then open **应用设置** (App settings) in the upper-right corner and select **选取验收文件夹** (Choose validation folder). The chosen path is remembered for the current Windows user.
3. **Edit and save.** Choose the target profile under **编辑配置** (Profile to edit), adjust settings, and select **保存到鼠标** (Save to mouse). A successful save activates the edited profile and selected DPI stage. If the mouse is in host mode, the app asks for confirmation before switching to onboard mode.

## Device writes and recovery

### Why local validation is required

Onboard sector layouts, firmware details, and physical-to-protocol button slots can vary across G502 models and firmware versions. Requiring two independent, matching read-only captures plus a locally verified `acceptance.txt` prevents writing drafts to unverified hardware formats or mismatched button slots.

The validation folder must contain `acceptance.txt` and two matching captures from the same mouse, firmware, and onboard configuration:

| Mouse type | First capture | Second capture |
| --- | --- | --- |
| Receiver-capable | Connect by USB cable, save `wired.lghsnap` | Switch to the receiver, save `wireless.lghsnap` |
| Wired only | Connect by USB cable, save `wired.lghsnap` | Unplug and reconnect the mouse, save `wired-repeat.lghsnap` |

`acceptance.txt` is an ASCII text file listing only items verified on the actual mouse, for example:

```text
layout-confirmed
button 1
button 9
native-keyboard-confirmed
action special 5 0
```

`layout-confirmed` confirms the verified onboard layout, `button N` authorizes protocol button slot `N`, `native-keyboard-confirmed` enables encodable keyboard keys and modifier combinations, and `action ...` authorizes individual non-keyboard actions. Keep captures and backups local because they contain a device identifier and original settings. See [capture and validation instructions (Chinese)](docs/testing.md#只读诊断与本机验收) for full CLI commands.

### Backups and recovery

- **Pre-write checks and backup**: Before every persistent write, the app rereads the device, checks for conflicting Logitech tools or external changes, writes a full configuration backup to `%LOCALAPPDATA%\LGHubLite\backups`, and verifies the backup from disk.
- **Post-write verification**: Written profile sectors are read back byte for byte before activating the profile and checking the running DPI and polling rate.
- **Recovery**: If the connection drops or the status becomes uncertain, select **重新读取** (Reload) first (the app never retries writes or rolls back automatically). To restore an earlier state, select **恢复备份** (Restore backup), choose an original backup from the same mouse, and confirm which enabled profile to restore. [Save and restore checks (Chinese)](docs/testing.md#写入与恢复顺序)

## Build and test

Requires CMake 3.21+ and a 64-bit C++20 toolchain. Run the following commands in PowerShell from the repository root using MinGW-w64 (GCC 10+):

```powershell
$buildDir = 'build'
cmake -S . -B $buildDir -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build $buildDir --parallel 4
ctest --test-dir $buildDir --output-on-failure
```

The build directory contains both `LG Hub Lite.exe` and `lghub-lite-cli.exe` ([CLI usage and offline draft examples (Chinese)](docs/testing.md)). To build a read-only version with device writes and DPI previews disabled, configure with `-DLGH_ENABLE_DEVICE_WRITES=OFF` (for example, in `build-readonly`).

The following command installs `LG Hub Lite.exe`, both READMEs, the [project license](LICENSE), the [third-party notices](THIRD_PARTY_NOTICES.md), and the [testing guide](docs/testing.md) into a portable folder. MinGW builds also install runtime notices under `licenses/`. You can copy `lghub-lite-cli.exe` from the build directory into the portable folder.

```powershell
cmake --install $buildDir --prefix "$buildDir/portable"
```

<details>
<summary>Visual Studio 2022 (MSVC)</summary>

```powershell
cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64
cmake --build build-msvc --config Release
ctest --test-dir build-msvc -C Release --output-on-failure
```

The executables are placed in `build-msvc/Release/`. To create the portable folder, set `$buildDir` to `build-msvc` and pass `--config Release` to `cmake --install` (MSVC links the static `/MT` CRT, so the portable folder does not include `licenses/`).

</details>

## Contributing

Contributions of all kinds—issues, hardware verification reports, documentation improvements, and pull requests—are welcome, especially for expanding hardware support **beyond the G502 lineup**:

- **Verify pending G502 models**: Follow the [capture and validation instructions (Chinese)](docs/testing.md#只读诊断与本机验收) to run read-only diagnostics, polling-rate checks, and physical button verification, then report your results in an issue.
- **Add support for other Logitech models**: The desktop GUI supports the recognized G502 lineup. For other Logitech HID++ 2.0 models, use `enumerate` to list HID collections, `diagnose` to probe the device read-only, and `inspect` to read a local capture offline. Available information depends on device capabilities and can include the device name, firmware layers, feature indices, and the `0x8100` onboard memory descriptor. USB or receiver PIDs, capability summaries, button-slot mappings, and PRs adding new models are welcome.
- **Privacy note**: Share sanitized text summaries only—**never upload raw `.lghsnap` or `.lghbackup` files publicly**, as they contain your device `unit_id` and original settings.

## License and notices

- The project source is available under the MIT License. See [LICENSE](LICENSE).
- HID++ references, device image credits, and MinGW-w64 / GCC static runtime licenses are listed in the [third-party notices](THIRD_PARTY_NOTICES.md).
