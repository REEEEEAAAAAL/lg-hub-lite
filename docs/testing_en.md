# LG Hub Lite Diagnostics, Validation, and Contributions

See [Compatible models](../README.en.md#compatible-models) for the full compatibility list. The recommended wizard prepares a validation folder for enabling edits and can export a redacted report for a new model. You can also follow the manual CLI steps below.

## Read-only diagnostics and local validation

### Guided validation and redacted reports (recommended)

Close Logitech G HUB, Onboard Memory Manager (OMM), and Logitech Gaming Software (LGS). Double-click `prepare-validation.bat` in the portable folder and follow the prompts.

1. **Detect the mouse and capture a snapshot.** Use a direct USB connection if the mouse has a data cable. For a receiver-only mouse, plug in the receiver and move the mouse to wake it.
   - **Compatible onboard format and connection.** After the first capture, reconnect as prompted and take a second snapshot. For a dual-mode mouse, switch to its wireless receiver. For a single-mode mouse, disconnect and reconnect the same connection. Check the model, DPI stages, and physical buttons, then enter `Y` to generate `validation.txt`. In **App settings**, select **Choose validation folder** and pick the folder shown by the wizard. For an unlisted model, the app asks before the first write.
   - **Diagnostic-only format or connection.** Follow the prompts to save a single read-only snapshot and `contribution-report.md`. This completes the wizard for that connection.
2. **Optional button checks.** After two snapshots have been validated for an unlisted mouse, the wizard offers to open the button guide (`verify-buttons-gui`) to record physical button presses one at a time. It attempts to create a redacted `contribution-report.md` that you can attach to a GitHub issue or pull request. Keep the original `.lghsnap` and `.lghbackup` files on your computer. They contain device identity and original settings.

The validation wizard, button guide, and native-action acceptance window use the saved **Language** preference in **App settings** the next time they open. Manual CLI usage and diagnostic fields are in English.

<details>
<summary>Manual PowerShell and CLI steps for troubleshooting, offline drafts, and read-only builds</summary>

Run these PowerShell examples from the extracted folder, or set `$cli` to `'.\build\lghub-lite-cli.exe'` when working from the repository root. Run the CLI without arguments to see all options. Configure with `-DLGH_ENABLE_DEVICE_WRITES=OFF` for a read-only build.

### Capture and compare snapshots

`enumerate` lists Logitech HID collections. Choose an interface with input and output reports of at least 20 bytes each. The device index is `255` for a direct USB connection and `1`–`6` for receiver pairing slots. Each `diagnose` run performs two consecutive read-only captures and saves the snapshot only if the onboard bytes match. `compare` checks device identity, firmware, capabilities, and sector contents. An unlisted dual-mode mouse still requires one wired capture and one wireless capture.

```powershell
$cli = '.\lghub-lite-cli.exe'
$evidenceDir = Join-Path $env:LOCALAPPDATA ('LGHubLite\validation\' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force -Path $evidenceDir | Out-Null
& $cli enumerate
$collection = Read-Host 'Enter the collection index for your mouse'
$firstIndex = Read-Host 'Enter the first device index (receiver 1–6, direct USB 255)'
$firstName = if ($firstIndex -eq '255') { 'wired.lghsnap' } else { 'wireless.lghsnap' }
$first = Join-Path $evidenceDir $firstName
& $cli diagnose $collection $firstIndex $first
& $cli inspect $first
```

Reconnect the same mouse, run enumeration again, and capture the second snapshot.

```powershell
& $cli enumerate
$collection = Read-Host 'Enter the collection index after reconnecting'
$deviceIndex = Read-Host 'Enter the device index for your mouse (receiver 1–6, direct USB 255)'
$secondName = if ($firstIndex -ne '255') { 'wireless-repeat.lghsnap' } elseif ($deviceIndex -eq '255') { 'wired-repeat.lghsnap' } else { 'wireless.lghsnap' }
$second = Join-Path $evidenceDir $secondName
& $cli diagnose $collection $deviceIndex $second
& $cli compare $first $second
```

### Check physical buttons and native actions

Use `button-info` or `observe-buttons` to inspect `0x8110` button capabilities. Run `verify-buttons-gui` to record button reports one at a time in a guided window, or use `verify-buttons` in the console. You can use `report` at any time to export a contribution summary with `unit_id` removed.

```powershell
& $cli button-info $collection $deviceIndex
& $cli observe-buttons $collection $deviceIndex 60
& $cli verify-buttons-gui $collection $deviceIndex (Join-Path $evidenceDir 'buttons.txt')
& $cli report $second (Join-Path $evidenceDir 'contribution-report.md') (Join-Path $evidenceDir 'buttons.txt')
```

`verify-buttons-gui` detects `0x8110` report bits only. To map physical buttons on a new model, check the mouse's actual onboard bindings to confirm the protocol slots. When resuming, use a new log path and pass the old log path as the last argument. If you create `validation.txt` manually, save it in the same folder as both snapshots and record only the checks you confirmed on the hardware.

| Entry | What to verify |
| --- | --- |
| `layout-confirmed` | Confirm the onboard layout and how it matches the physical buttons. DPI values are little-endian, primary-layer bindings start at offset 32, and the final two bytes of the sector contain the big-endian CRC. |
| `button N` | Confirm which physical button corresponds to protocol slot `N`. Slots start at 0, and the original left-click binding in slot 0 is protected. |
| `action <kind> <value> <modifiers>` | Verify these parameters for the native action. |
| `native-keyboard-confirmed` | Verify the report format for single keys and key combinations with physical button presses. |

### Offline drafts

Write patches as ASCII text using decimal integers. Lines can include `#` comments. Include `sector` and only the other fields you want to change. Save the following example as `change.txt`.

```text
sector 1
rate 500
dpi 800 1500 2000 3300 5000 3 3
button 1 key 6 3
```

For `dpi`, list the five DPI values in order, using `0` for a disabled stage. Then specify the default stage index and the Shift stage index. The default stage and any supported Shift stage must point to enabled stages (indices 0–4). On a mouse without DPI Shift, copy the original `shift` value from `inspect`, even if it is `255`.

| Action type | Value | Modifiers |
| --- | --- | --- |
| `mouse` | Mouse buttons 1–16 | 0 |
| `key` | Keyboard HID usage 4–164 | HID modifier bitmask 0–255 |
| `media` | Next track 181, previous track 182, stop 183, play/pause 205, mute 226, volume up 233, volume down 234 | 0 |
| `special` | 1/2 scroll left/right, 3/4 DPI up/down, 5 cycle DPI, 6 default DPI, 7 DPI Shift, 8/9 next/previous profile, 10 cycle profiles | 0 |
| `disabled` | 0 | 0 |

```powershell
& $cli draft $first (Join-Path $evidenceDir 'change.txt') (Join-Path $evidenceDir 'draft.lghsnap')
```

</details>

## Save and restore steps

Close G HUB, Onboard Memory Manager (OMM), and Logitech Gaming Software. With a write-enabled CLI, run `diagnose` on the current connection and save a fresh baseline snapshot to a new file. The commands below show the argument order. Replace the angle-bracket placeholders with actual values. Square brackets mark optional arguments.

```text
save <collection> <device index> <current snapshot> <patch file> <first snapshot> <second snapshot> <validation file> [--use-onboard] [--dpi-slot=0..4]
restore <collection> <device index> <current snapshot> <original backup> <target profile sector> <first snapshot> <second snapshot> <validation file> [--use-onboard]
```

1. Use `draft` to check the patch differences. Pass `--use-onboard` to explicitly allow switching from host mode to onboard mode. You can omit it if the mouse is already in onboard mode. When disabling the active DPI stage, use `--dpi-slot` to select another enabled stage for the save. To switch to an existing profile without editing it, include only `sector` in the patch.
2. Before saving, the CLI rereads the current configuration and saves the complete original snapshot to `%LOCALAPPDATA%\LGHubLite\backups`. It reads the backup back from disk and checks the device state again. If the saved configuration and active settings already match the requested values, the operation ends without changes.
3. The CLI writes only the target profile sector. Before activating the profile, it verifies every sector byte for byte and checks that the mode, profile and DPI stage have stayed the same. Even when no write is needed, it checks the live DPI and the polling rate if available. Keep the backup path for recovery.
4. Exit the program, power-cycle the mouse, and reconnect it. For wireless connections, also check the settings after unplugging and reinserting the receiver. Repeat the checks on each supported connection and measure the polling rate separately.
5. To restore, run `restore` with a fresh snapshot and the original backup from the same mouse. The CLI backs up the current data first. It restores only the selected enabled profile sector, leaving the profile directory and macro storage intact. The target sector may have a damaged CRC, but the CLI still validates the backup, device identity, format, directory, and other sectors. After restoring, it checks the result against the original data byte for byte.

If the mouse disconnects, a command times out, or the result is uncertain, keep the backup and reread the mouse. Check the stored bytes and active settings separately. A failed save or restore does not automatically retry the write or roll it back.

If the reply to a DPI preview restore is lost, the app can only verify the result by reading it back. The device, stored settings, active profile and stage must still match, and the DPI must equal the original value exactly. If verification fails, check the current DPI first. Selecting **Reload** or **Discard draft** will attempt recovery again.

Creating a profile writes and verifies the copy before updating the directory. An interrupted copy can change a disabled page while leaving the directory intact. Reload and inspect the mouse before trying again. Single-profile recovery only covers an enabled profile. It cannot repair a damaged directory, disabled page or multiple damaged pages.

## Native-action acceptance tests

`acceptance` runs foreground tests that temporarily write to a **G502 X LIGHTSPEED**. Before running it, verify profiles 1 and 2, the protocol slots for the upper and lower volume buttons (9 and 10), and the original DPI layout. Put the mouse in onboard mode. For other models, use the general validation steps above.

```text
acceptance <collection> <device index> <wired snapshot> <wireless snapshot> <validation file> <new log path> [first test number] [last test number]
```

The default run covers tests 1–27. Specify a range to retest selected cases. Follow the on-screen instructions and select **Apply test** to make the temporary change. If a test fails midway, select **Restore and finish** and verify the settings before starting a new run. Before advancing or closing, the window restores only the verified changes from that test and the original active selection. It stops if it finds other changes. Keep the backup and check the device. Select **Restore and finish** to try again, or close the window and confirm exit to log an incomplete restoration. The log records button, DPI and polling-rate results. Add the checks you verified to `validation.txt` manually.

## G502 X LIGHTSPEED hardware results

- Single keys, shortcuts, disabled buttons, mouse actions, all seven media actions, DPI changes, and profile switching passed over both USB and the wireless receiver.
- Save and restore worked under a standard Windows user account. The onboard settings persisted after exiting the program, power-cycling the mouse, and reinserting the receiver. After restoring from backup, all six sectors (1,530 bytes) matched the original snapshot.
- A request for 15,250 DPI read back as 15,300 DPI on both connections. During wireless testing, the upper volume button once advanced two stages after a short press. Each later short-press retest advanced one stage.

The table shows the Windows Raw Input event rate measured during five seconds of continuous mouse movement with the test window in the foreground.

| Configured Hz | Wired Hz | Wireless Hz |
| ---: | ---: | ---: |
| 125 | 125.12 | 125.04 |
| 250 | 250.18 | 250.15 |
| 500 | 499.06 | 499.36 |
| 1000 | 992.38 | 974.17 |

## G304 LIGHTSPEED hardware results

Tested on Windows over the LIGHTSPEED receiver on 2026-12-02. The mouse model ID was `4074` and the main firmware was `RQM 68.02.B0021`. It used onboard format 3, with one user profile and six primary-layer button slots. The directory and user profile each occupied 255 bytes. The two snapshots taken before and after reconnecting the receiver matched byte for byte.

- Pressing the physical DPI button changed the readback from 1600 to 3200 DPI. The rear and front side buttons triggered browser Back and Forward respectively.
- After making a backup, the third stage was set to 1700 DPI and made the default, the polling rate was set to 500 Hz, and the rear side button was changed from Back to Forward. The written profile matched the draft byte for byte. After power-cycling the mouse, readback still showed 1700 DPI and a 2 ms polling interval, and the rear side button still triggered Forward.
- After restoring the backup, the directory, user profile, and active settings matched the pre-test snapshot byte for byte. The active DPI returned to 1600, the polling-rate setting returned to 1000 Hz, and the rear side button returned to Back.

The polling-rate result came from device settings readback. Physical button testing covered the side buttons and the DPI button.
