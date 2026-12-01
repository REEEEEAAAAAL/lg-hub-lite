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

**Just want to see your settings?** Connect your mouse and open the app to view its current onboard settings. Before you can live-preview DPI, save settings to the mouse, restore a backup, or switch profiles or DPI stages from the tray, [prepare a validation folder for your mouse](#prepare-a-validation-folder-before-your-first-save) once. Before every write, the app backs up all settings stored on the mouse.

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
- `prepare-validation.bat` (runs `scripts/prepare-validation.ps1`): Double-click guided wizard that auto-detects the mouse, captures and compares both snapshots, and walks you through creating `validation.txt`.
- `lghub-lite-cli.exe`: Command-line tool used by the wizard above, and also available in PowerShell for button checks, offline drafts, and CLI save/restore flows.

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
- **Out of scope**: Macros and RGB lighting are not supported. Writable buttons and actions are limited to what your local `validation.txt` covers.

## Getting started

Download and extract the `lg-hub-lite-*-win64.zip` portable package under Assets on the [latest GitHub release page](https://github.com/REEEEEAAAAAL/lg-hub-lite/releases/latest). The ZIP contains `LG Hub Lite.exe`, `lghub-lite-cli.exe`, `prepare-validation.bat`, `scripts/prepare-validation.ps1`, `README.md`, `README.en.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`, `docs/testing.md`, and the MinGW-w64 runtime notices under `licenses/`. To verify the download, replace `<ZIP file path>` in `Get-FileHash -LiteralPath '<ZIP file path>' -Algorithm SHA256` with the path to the downloaded ZIP, run it in PowerShell, and compare the result with the SHA-256 shown next to the ZIP under Assets on the same page.

1. **Connect and read.** Plug in the USB cable or receiver, run `LG Hub Lite.exe` from the portable folder, and select your mouse under **设备连接** (Device connection). If a wireless mouse is asleep, wake it and select **重新读取** (Reload). You can stop here for read-only inspection.
2. **Enable saving (once per mouse).** If **应用设置** (App settings) in the upper right already shows **已载入，适用于当前鼠标。** (Loaded and matches the current mouse), skip this step; otherwise double-click `prepare-validation.bat` in the portable folder and follow the [guided validation setup](#prepare-a-validation-folder-before-your-first-save).
3. **Edit and save.** Choose the target profile under **编辑配置** (Profile to edit), adjust settings, and select **保存到鼠标** (Save to mouse). A successful save activates the edited profile and selected DPI stage. If the mouse is in host mode, the app asks for confirmation before switching to onboard mode.

In App settings, select **检查更新** (Check for updates), then **查看新版** (View release) to download an available update. Automatic checks run by default only when you open the main window or settings, at most once every 24 hours. You can turn them off in settings.

## Device writes and recovery

### Prepare a validation folder before your first save

How a mouse stores settings and numbers its buttons can vary by model and firmware, so before your first write you need a local **validation folder** holding **3 files**: two snapshots (`.lghsnap`) captured by the CLI tool and your confirmation file (`validation.txt`).

**Recommended (one-click guided wizard):**

1. **Quit Logitech tools and double-click `prepare-validation.bat`.** Make sure G HUB, Onboard Memory Manager, and Logitech Gaming Software are completely closed (including in the system tray), then double-click `prepare-validation.bat` in the extracted folder and follow the prompts:
   - **Step 1 (wired capture)**: Connect the mouse with a USB cable (unplug any wireless receiver first) and press Enter; the wizard automatically detects the mouse and saves `wired.lghsnap`. For a diagnostic-only format, you can keep this single snapshot and finish.
   - **Step 2 (reconnect & compare)**: Switch to the wireless receiver (or unplug/replug the USB cable for wired-only mice) and press Enter; the wizard finds the mouse again, saves the second snapshot, and verifies that both match.
   - **Step 3 (confirm & generate `validation.txt`)**: Check the DPI stages, default stage, and physical button actions against your known onboard profile. Enter `Y` after verifying the layout. Pressing Enter here keeps both snapshots and ends the wizard. Choose `1` if you only need DPI, polling rate, or profile/backup management; choose `2` if you also plan to remap buttons.
2. **Select the folder in the app.** The wizard copies the folder path to your clipboard when finished. Open `LG Hub Lite.exe`, go to **应用设置** (App settings) in the upper right → **选择验证文件夹** (Choose validation folder), paste (`Ctrl+V`) into the bottom **Folder** field, and confirm. **已载入，适用于当前鼠标。** means setup is complete and remembered automatically.

<details>
<summary>Manual PowerShell steps (for troubleshooting or running without the wizard)</summary>

1. **Capture the first snapshot over USB.** Quit G HUB, Onboard Memory Manager, and Logitech Gaming Software, and connect the mouse with a USB cable only (unplug the wireless receiver first so fewer devices appear). Open the extracted folder containing `lghub-lite-cli.exe`, click the File Explorer address bar, type `powershell`, and press Enter.

   Run the first command block in the [capture guide (Chinese)](docs/testing.md#采集并比对快照). When prompted for the collection index, enter the leading number on the mouse interface line where both `input` and `output` are at least `20`. `Stable capture saved` means `wired.lghsnap` is ready. **Keep this window open.**

2. **Reconnect, capture the second snapshot, and compare.** Keep the same mouse, firmware, and settings unchanged. Reconnect as shown below and run the guide’s second command block in the same window:

   | Your mouse | How to reconnect | Second file |
   | --- | --- | --- |
   | Has a LIGHTSPEED receiver | Unplug the cable, plug in the receiver, and move the mouse to wake it | `wireless.lghsnap` |
   | Wired only | Unplug the USB cable and plug it back in | `wired-repeat.lghsnap` |

   Enter the new collection index (`input` and `output` >= `20`), then the device index (`255` for wired, usually `1` for receiver pairing slots `1–6`). `Device identity, firmware, capabilities and storage match.` means the two snapshots match; otherwise check your connection and settings and repeat from step 1.

3. **Verify settings and create `validation.txt`.** In the same window, run `notepad (Join-Path $evidenceDir 'validation.txt')`, add **only what you checked on the hardware** (one entry per line), and save:

   - **Only changing DPI, polling rate, or profiles/backups**: After checking the DPI stages and bindings in `inspect` against the known onboard profile and physical button actions, a single line `layout-confirmed` is enough.
   - **Also remapping buttons**: Follow the [physical button and action checks (Chinese)](docs/testing.md#核对实体按键与原生动作) to match physical presses against `Protocol button slot <slot>` (`verify-buttons` only records press signals; confirm slot numbers against `inspect` or the GUI), then add each verified `button <slot>` plus `native-keyboard-confirmed` (for keyboard keys/shortcuts) or `action <kind> <value> <modifiers>`. Example:

   ```text
   layout-confirmed
   button 1
   native-keyboard-confirmed
   action special 5 0
   ```

4. **Select the folder in the app.** Type `$evidenceDir` in the same PowerShell window and press Enter to see the full path. In LG Hub Lite, open **应用设置** (App settings) in the upper right, click **选择验证文件夹** (Choose validation folder), and select that directory until **已载入，适用于当前鼠标。** appears.

</details>

Keep captures and backups on your computer. They contain your mouse’s device identifier and original settings.

### Backups and recovery

- **When you select Save to mouse, the app makes a backup first.** It rereads the settings, checks for conflicting software or changes made outside the app, and backs up the full configuration to `%LOCALAPPDATA%\LGHubLite\backups`. It checks that it can read the backup before writing to the mouse.
- **After writing, the app checks what the mouse stored.** It reads the settings back and compares them byte for byte. Once they match, it activates the profile and checks the actual DPI and polling rate.
- **If the connection drops, select 重新读取 (Reload) first.** Do the same if you see **状态待核实** (Status uncertain). The app waits for you to decide what to do next. To restore an earlier state, choose the target profile under **编辑配置** (Profile to edit), select **恢复备份** (Restore backup), pick an original backup from this mouse, and confirm. [Detailed save and restore steps (Chinese)](docs/testing.md#写入与恢复顺序)

## Build and test

Requires CMake 3.21+ and a 64-bit C++20 toolchain. Run the following commands in PowerShell from the repository root using MinGW-w64 (GCC 10+):

```powershell
$buildDir = 'build'
cmake -S . -B $buildDir -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build $buildDir --parallel 4
ctest --test-dir $buildDir --output-on-failure
```

The build directory contains both `LG Hub Lite.exe` and `lghub-lite-cli.exe` ([CLI usage and offline draft examples (Chinese)](docs/testing.md)). The default build enables device writes (`LGH_ENABLE_DEVICE_WRITES=ON`). To build a read-only version with device writes and DPI previews disabled, configure with `-DLGH_ENABLE_DEVICE_WRITES=OFF` (for example, in `build-readonly`).

The following command installs `LG Hub Lite.exe`, `lghub-lite-cli.exe`, the guided validation wizard (`prepare-validation.bat` and `scripts/prepare-validation.ps1`), both READMEs, the [project license](LICENSE), the [third-party notices](THIRD_PARTY_NOTICES.md), and the [testing guide](docs/testing.md) into a portable folder. MinGW builds also install runtime notices under `licenses/`.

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

- **Verify pending G502 models**: Follow the [capture and validation instructions (Chinese)](docs/testing.md#只读诊断与本机验证) to run read-only diagnostics, polling-rate checks, and physical button verification, then report your results in an issue.
- **Add support for other Logitech models**: The desktop GUI supports the recognized G502 lineup. For other Logitech HID++ 2.0 models, use `enumerate` to list HID collections, `diagnose` to probe the device read-only, and `inspect` to read a local capture offline. Available information depends on device capabilities and can include the device name, firmware layers, feature indices, and the `0x8100` onboard memory descriptor. USB or receiver PIDs, capability summaries, button-slot mappings, and PRs adding new models are welcome.
- **Privacy note**: Share sanitized text summaries only—**never upload raw `.lghsnap` or `.lghbackup` files publicly**, as they contain your device `unit_id` and original settings.

## License and notices

- The project source is available under the MIT License. See [LICENSE](LICENSE).
- HID++ references, device image credits, and MinGW-w64 / GCC static runtime licenses are listed in the [third-party notices](THIRD_PARTY_NOTICES.md).
