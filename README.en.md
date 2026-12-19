<h1 align="center">LG Hub Lite</h1>

<p align="center">
  <a href="README.md">简体中文</a> | English
</p>

<p align="center">
  Lightweight native Win32 (C++20) onboard profile editor for Logitech gaming mice on 64-bit Windows 10/11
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

LG Hub Lite reads and configures onboard profiles on compatible Logitech gaming mice directly over Logitech HID++ 2.0, without installing or running Logitech G HUB or Onboard Memory Manager (OMM).

**Just want to see your settings?** Connect your mouse and open the app to view its current onboard settings. Before you can live-preview DPI, save settings to the mouse, restore a backup, or switch profiles or DPI stages from the tray, [prepare a validation folder for your mouse](#prepare-a-validation-folder-before-your-first-save) once. The app backs up the full configuration before writing to onboard storage.

## Screenshots

<p align="center">
  <img src="docs/images/dpi_en.png" alt="DPI settings showing five sensitivity stages and the active stage" width="740">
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
      <img src="docs/images/button-mapping_en.png" alt="Primary-layer button mapping with a G502 X LIGHTSPEED diagram and binding controls" width="100%">
    </td>
    <td align="center">
      <img src="docs/images/tray_en.png" alt="System tray menu showing the battery level, the active DPI stage, and the profile switcher" width="224">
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
| **G304 LIGHTSPEED** | LIGHTSPEED receiver | Supported and verified |
| **G502 X LIGHTSPEED** | USB cable and LIGHTSPEED receiver | Verified over both connections |
| G305 LIGHTSPEED | LIGHTSPEED receiver | Pending |
| G502 Proteus Core, G502 Proteus Spectrum, G502 HERO, G502 X (wired) | USB cable | Pending |
| G502 LIGHTSPEED, G502 X PLUS, G502 X PLUS Millennium Falcon | USB cable and LIGHTSPEED receiver | Pending |
| PRO X SUPERLIGHT (first generation, `c094` / `4093`) | USB cable and LIGHTSPEED receiver | Pending |
| G PRO Wireless, G703, G903 HERO | USB cable and LIGHTSPEED receiver | Pending |
| G604 LIGHTSPEED | LIGHTSPEED receiver | Pending |
| G102 LIGHTSYNC, G203 LIGHTSYNC (`c092`) | USB cable | Pending |

The G304 and G305 share a device ID. Only the G304 has completed hardware verification for this project. G502 HERO includes SE and K/DA editions that share its device ID. G502 X LIGHTSPEED testing covered DPI, native button bindings, four polling rates, persistence after power cycling and restoration from backup. [G502 X LIGHTSPEED hardware results](docs/testing_en.md#g502-x-lightspeed-hardware-results) · [G304 hardware results](docs/testing_en.md#g304-lightspeed-hardware-results)

An OpenMouse contributor verified DPI writes and readback on a first-generation PRO X SUPERLIGHT over its receiver, including 1600 DPI after a power cycle. OpenMouse also verified DPI, polling rate and profile name writes, readback and restoration on a G102. This project uses the public profile data in offline regression tests. [PRO X SUPERLIGHT owner's report](https://github.com/OpenMouse-Project/mouse-protocol/issues/159) · [G102 upstream record](https://github.com/OpenMouse-Project/mouse-protocol/blob/088b7dd644663602c53ca92027bb995fb3e65d79/src/drivers/logitech/onboard-profiles.ts#L274-L276)

> [!TIP]
> If you own a pending model, please share your hardware test results. Read-only diagnostic reports for other Logitech HID++ 2.0 mice are also welcome. See [Contributing](#contributing).

## Features and limitations

### Features

- **DPI stages**: Configure up to five DPI stages, enable or disable individual slots, and choose a default stage plus a Shift stage when supported. On the ruler, a filled dot marks the active stage and a ring marks the selection, with `stage · DPI` tags elevated by DPI value. Click a stage, drag a marker, or type a value to preview DPI live. Discarding the draft attempts to restore the previous DPI. If the stage or confirmed preview value changed externally, the app preserves that change and shows a notice after reloading the mouse settings.
- **Polling rate**: Lists supported frequencies and report intervals, letting you compare the saved profile rate, the draft rate, and the live rate shown in the header.
- **Primary-layer button bindings**: Supports mouse actions, single keys, keyboard shortcuts with 8 individual left/right modifiers (Left/Right Ctrl, Shift, Alt, Win), 7 media keys, native DPI/profile actions, and disabled buttons. Protocol slot `0` is protected. A normal left click may be assigned to another slot, and at least one must remain when saving. The G502 X family uses top and side photos. Classic G502, G102/G203, G304/G305, G703, PRO X SUPERLIGHT, G PRO Wireless, G903 and G604 layouts have interactive top and side illustrations. Select a physical button in either view to see its binding. The slot selector shows each current binding, with physical button names for known layouts and slot numbers for other layouts. Edits preserve untouched secondary-layer and unknown bindings.
- **Onboard profiles**: View the active profile in the header, choose a profile under **Profile to edit**, copy an existing profile into a free slot, or disable a profile while keeping at least one enabled.
- **System tray & app settings**: Check the battery level and switch saved profiles or DPI stages from the tray menu while keeping any open draft. The tray tooltip also shows the battery level. Under **App settings**, configure window-close behavior (ask every time, hide to tray, exit, or minimize to taskbar with tray icon) and launch at Windows sign-in.

### Scope and limitations

- **Platform**: 64-bit Windows 10 and 11 only.
- **Editor language**: The desktop editor starts in Simplified Chinese. Open the gear in the upper right (**应用设置**), then choose **English** under **语言**, just above the update controls. The change takes effect immediately, keeps your draft, and is remembered for your Windows account. The validation wizard and button guide use the same language when next opened.
- **Conflicting software**: Close Logitech G HUB, Onboard Memory Manager (OMM), and Logitech Gaming Software before previewing DPI, switching profiles, or saving to the mouse.
- **Out of scope**: Macros and RGB lighting are not supported. Writable buttons and actions are limited to what your local `validation.txt` covers.

## Getting started

Download and extract the `lg-hub-lite-*-win64.zip` portable package under Assets on the [latest GitHub release page](https://github.com/REEEEEAAAAAL/lg-hub-lite/releases/latest). The ZIP contains `LG Hub Lite.exe`, `lghub-lite-cli.exe`, `prepare-validation.bat`, `scripts/prepare-validation.ps1`, `README.md`, `README.en.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`, the Chinese and English testing guides, and the MinGW-w64 runtime notices under `licenses/`. To verify the download, replace `<ZIP file path>` in `Get-FileHash -LiteralPath '<ZIP file path>' -Algorithm SHA256` with the path to the downloaded ZIP, run it in PowerShell, and compare the result with the SHA-256 shown next to the ZIP under Assets on the same page.

1. **Connect and read.** Plug in the USB cable or receiver and run `LG Hub Lite.exe` from the portable folder. On first launch, open the gear in the upper right (**应用设置**) and choose **English** under **语言**. Return to the editor and select your mouse under **Device connection**. If a wireless mouse is asleep, wake it and select **Reload**. You can stop here for read-only inspection.
2. **Enable saving (once per mouse).** If **App settings** in the upper right already shows **Loaded and matches the current mouse.**, skip this step; otherwise double-click `prepare-validation.bat` in the portable folder and follow the [guided validation setup](#prepare-a-validation-folder-before-your-first-save).
3. **Edit and save.** Choose the target profile under **Profile to edit**, adjust settings, and select **Save to mouse**. A successful save activates the edited profile and selected DPI stage. If the mouse is in host mode, the app asks for confirmation before switching to onboard mode.

In App settings, select **Check for updates**, then **View release** to download an available update. Automatic checks run by default only when you open the main window or settings, at most once every 24 hours. You can turn them off in settings.

## Device writes and recovery

### Prepare a validation folder before your first save

How a mouse stores settings and numbers its buttons can vary by model and firmware, so before your first write you need a local **validation folder** holding **3 files**: two snapshots (`.lghsnap`) captured by the CLI tool and your confirmation file (`validation.txt`).

**Recommended (one-click guided wizard):**

1. **Quit Logitech tools and double-click `prepare-validation.bat`.** Make sure G HUB, Onboard Memory Manager, and Logitech Gaming Software are completely closed (including in the system tray), then double-click `prepare-validation.bat` in the extracted folder and follow the prompts:
   - **Step 1 (first capture)**. Use the USB cable when available. For receiver-only mice such as the G304, connect the receiver and move the mouse to wake it. Press Enter to detect the mouse and save the first snapshot. For a diagnostic-only format, you can keep this single snapshot and finish.
   - **Step 2 (reconnect & compare)**: Switch to the receiver or unplug and reconnect the only available connection, then press Enter; the wizard finds the mouse again, saves the second snapshot, and verifies that both match.
   - **Step 3 (confirm & generate `validation.txt`)**: Verify that the displayed model, DPI stages, and button list match your mouse. Enter `Y` to generate `validation.txt` and automatically unlock all modifiable buttons and mapping actions (slot `0` left click stays protected). Pressing Enter keeps both snapshots and ends the wizard.
2. **Select the folder in the app.** The wizard shows the folder path and tries to copy it to your clipboard. Open `LG Hub Lite.exe`, go to **App settings** in the upper right → **Choose validation folder**, paste or type the path into the bottom **Folder** field, and confirm. **Loaded and matches the current mouse.** means setup is complete and remembered automatically.

<details>
<summary>Manual PowerShell steps (for troubleshooting or running without the wizard)</summary>

1. **Capture the first snapshot.** Quit G HUB, Onboard Memory Manager, and Logitech Gaming Software. Use the USB cable when available. Connect receiver-only mice through their receiver. Open the extracted folder containing `lghub-lite-cli.exe`, click the File Explorer address bar, type `powershell`, and press Enter.

   Run the first command block in the [capture guide](docs/testing_en.md#capture-and-compare-snapshots). When prompted for the collection index, enter the leading number on the mouse interface line where both `input` and `output` are at least `20`. `Stable capture saved` means the first snapshot is ready. **Keep this window open.**

2. **Reconnect, capture the second snapshot, and compare.** Keep the same mouse, firmware, and settings unchanged. Reconnect as shown below and run the guide’s second command block in the same window:

   | Your mouse | How to reconnect | Second file |
   | --- | --- | --- |
   | USB and LIGHTSPEED | Unplug the cable, plug in the receiver, and move the mouse to wake it | `wireless.lghsnap` |
   | LIGHTSPEED only | Reconnect the receiver and move the mouse to wake it | `wireless-repeat.lghsnap` |
   | Wired only | Unplug the USB cable and plug it back in | `wired-repeat.lghsnap` |

   Enter the new collection index (`input` and `output` >= `20`), then the device index (`255` for wired, usually `1` for receiver pairing slots `1–6`). `Device identity, firmware, capabilities and storage match.` means the two snapshots match; otherwise check your connection and settings and repeat from step 1.

3. **Verify settings and create `validation.txt`.** In the same window, run `notepad (Join-Path $evidenceDir 'validation.txt')`, add **only what you checked on the hardware** (one entry per line), and save:

   - **Only changing DPI, polling rate, or profiles/backups**: After checking the DPI stages and bindings in `inspect` against the known onboard profile and physical button actions, a single line `layout-confirmed` is enough.
   - **Also remapping buttons**: Follow the [physical button and action checks](docs/testing_en.md#check-physical-buttons-and-native-actions) to match physical presses against `Protocol button slot <slot>` (`verify-buttons` only records press signals; confirm slot numbers against `inspect` or the GUI), then add each verified `button <slot>` plus `native-keyboard-confirmed` (for keyboard keys/shortcuts) or `action <kind> <value> <modifiers>`. Example:

   ```text
   layout-confirmed
   button 1
   native-keyboard-confirmed
   action special 5 0
   ```

4. **Select the folder in the app.** Type `$evidenceDir` in the same PowerShell window and press Enter to see the full path. In LG Hub Lite, open **App settings** in the upper right, click **Choose validation folder**, and select that directory until **Loaded and matches the current mouse.** appears.

</details>

Keep captures and backups on your computer. They contain your mouse’s device identifier and original settings.

### Backups and recovery

- **When you select Save to mouse, the app makes a backup first.** It rereads the settings, checks for conflicting software or changes made outside the app, and backs up the full configuration to `%LOCALAPPDATA%\LGHubLite\backups`. It checks that it can read the backup before writing to the mouse.
- **After writing, the app checks what the mouse stored.** It reads the settings back and compares them byte for byte. If the mode, active profile or DPI stage changed during the write, the app skips activation and asks you to reload. Otherwise, after a match it activates the profile and checks the actual DPI and polling rate when available.
- **If the connection drops, select Reload first.** Do the same if you see a request to reload and verify the device state. The app waits for you to decide what to do next. To restore an earlier state, choose the target profile under **Profile to edit**, select **Restore backup**, pick an original backup from this mouse, and confirm. [Detailed save and restore steps](docs/testing_en.md#save-and-restore-steps)

## Build and test

Requires CMake 3.21+ and a 64-bit C++20 toolchain. Run the following commands in PowerShell from the repository root using MinGW-w64 (GCC 10+):

```powershell
$buildDir = 'build'
cmake -S . -B $buildDir -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build $buildDir --parallel 4
ctest --test-dir $buildDir --output-on-failure
```

The build directory contains both `LG Hub Lite.exe` and `lghub-lite-cli.exe` ([CLI usage and offline draft examples](docs/testing_en.md#offline-drafts)). The default build enables device writes (`LGH_ENABLE_DEVICE_WRITES=ON`). To build a read-only version with device writes and DPI previews disabled, configure with `-DLGH_ENABLE_DEVICE_WRITES=OFF` (for example, in `build-readonly`).

The Windows CTest suite runs offline. `core` tests edits, backups, recovery and combined faults. Generated cases print a seed on failure. `hid_device` uses simulated HID++ endpoints. `editor_flow` uses a simulated backend and needs permission to create a separate desktop. `validation_wizard` simulates capture in a temporary folder. Use separate build directories for read-only and write-enabled builds. The portable package excludes the tests.

To replay local captures, run `lgh_tests.exe --replay <first-validation-capture> <snapshot> [more snapshots...]`. Keep the second validation capture and `validation.txt` next to the first capture. This test changes and restores the polling rate of each enabled profile in memory. It needs at least two available rates. Keep device files private.

The following command installs `LG Hub Lite.exe`, `lghub-lite-cli.exe`, the guided validation wizard (`prepare-validation.bat` and `scripts/prepare-validation.ps1`), both READMEs, the [project license](LICENSE), the [third-party notices](THIRD_PARTY_NOTICES.md), and both testing guides, including the [English guide](docs/testing_en.md), into a portable folder. The portable READMEs load screenshots online from the matching release tag. MinGW builds also install runtime notices under `licenses/`.

```powershell
cmake --install $buildDir --prefix "$buildDir/portable" --strip
```

With MinGW, `--strip` removes debugging information and symbol tables from the installed copies. The original build retains symbols.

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

Issues and pull requests are welcome for hardware test results, documentation improvements and support for additional mouse models.

- **Test a pending model.** Follow the [capture and validation instructions](docs/testing_en.md#read-only-diagnostics-and-local-validation) for read-only diagnostics, polling-rate checks and physical button verification. Include the model, connection, checks performed and results in your issue.
- **Use or contribute unlisted Logitech models**: Any Logitech HID++ 2.0 mouse with `0x2201` + `0x8100` onboard formats 1–5 (255/256-byte sectors) can unlock editing and writes once `prepare-validation.bat` verifies link consistency (dual-mode models still require separate wired and wireless captures, while single-link models capture twice on their sole transport). The editor asks for confirmation when loading a validation folder for an unlisted mouse. Each session asks again the first time you preview DPI, save, restore or switch settings on that mouse. If you cancel the preview, you can still edit the draft. Reload to try the preview again. The button selector shows slot numbers when a physical layout is unavailable. The wizard also offers optional physical-button recording and automatically exports a redacted `contribution-report.md` via `lghub-lite-cli.exe report` with `unit_id` stripped (including read-only diagnostics on format 6/7 devices). Feel free to share `contribution-report.md` in issues or PRs; **never upload raw `.lghsnap` or `.lghbackup` files publicly**, as they contain your device `unit_id` and original settings.

## License and notices

- The project source is available under the MIT License. See [LICENSE](LICENSE).
- HID++ references, device image credits, and MinGW-w64 / GCC static runtime licenses are listed in the [third-party notices](THIRD_PARTY_NOTICES.md).
