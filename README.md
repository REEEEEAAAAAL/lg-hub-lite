<h1 align="center">LG Hub Lite</h1>

<p align="center">
  简体中文 | <a href="README.en.md">English</a>
</p>
<p align="center">
  Windows 10/11 x64 原生轻量级罗技游戏鼠标板载内存配置工具（C++20 / Win32）
</p>

<p align="center">
  <a href="#兼容型号">兼容型号</a> ·
  <a href="#功能与限制">功能与限制</a> ·
  <a href="#开始使用">开始使用</a> ·
  <a href="#写入与恢复">写入与恢复</a> ·
  <a href="#构建与测试">构建与测试</a> ·
  <a href="#参与贡献">参与贡献</a> ·
  <a href="#许可说明">许可说明</a>
</p>

LG Hub Lite 通过原生 HID++ 2.0 协议直接读取和配置兼容罗技游戏鼠标的板载内存，无需安装或后台常驻 Logitech G HUB / Onboard Memory Manager（OMM）。

**只想查看鼠标设置？** 连接鼠标后即可查看当前板载配置。首次要实时试用 DPI、把设置保存到鼠标、恢复备份，或从托盘切换配置与 DPI 档位时，需要先[为这只鼠标准备验证文件夹](#首次保存前准备验证文件夹)。每次写入板载存储前，程序都会先自动备份鼠标里的完整配置。

## 界面截图

<p align="center">
  <img src="docs/images/dpi.png" alt="DPI 设置主界面，显示五个灵敏度档位和当前生效档" width="740">
</p>
<p align="center">
  <sub>DPI 灵敏度主界面（以上截图由当前 Win32 界面显示示例设备数据生成）。</sub>
</p>

<details>
<summary>查看更多界面（普通层按键映射与系统托盘菜单）</summary>

<table>
  <tr>
    <td align="center" width="72%"><b>普通层按键映射</b></td>
    <td align="center" width="28%"><b>系统托盘菜单</b></td>
  </tr>
  <tr>
    <td align="center">
      <img src="docs/images/button-mapping.png" alt="普通层按键映射页，显示 G502 X LIGHTSPEED 的按键图和绑定控件" width="100%">
    </td>
    <td align="center">
      <img src="docs/images/tray.png" alt="系统托盘菜单，显示当前电量、当前 DPI 档位和切换配置入口" width="224">
    </td>
  </tr>
</table>

<p align="center">
  <sub>鼠标悬浮在系统托盘图标上方可显示当前电量，托盘菜单支持查看当前电量、切换 DPI 档位与板载配置。</sub>
</p>

</details>

## 包含程序

- `LG Hub Lite.exe`：图形配置端，负责查看设备状态、编辑板载配置、实时试用 DPI、系统托盘切换及管理备份恢复。
- `prepare-validation.bat`（调用 `scripts/prepare-validation.ps1`）：双击运行的一键验证引导脚本，自动识别鼠标、完成两份快照采集与比对，并引导生成 `validation.txt`。
- `lghub-lite-cli.exe`：命令行诊断工具，供上述引导脚本调用，也可在 PowerShell 中手动核对按键、制作离线草稿、保存或恢复配置。

## 兼容型号

| 可识别的型号 | 连接方式 | 实机验证 |
| --- | --- | --- |
| **G304 LIGHTSPEED** | LIGHTSPEED 接收器 | 已支持并验证 |
| **G502 X LIGHTSPEED** | USB 数据线、LIGHTSPEED 接收器 | 两种连接均已验证 |
| G305 LIGHTSPEED | LIGHTSPEED 接收器 | 待验证 |
| G502 Proteus Core、G502 Proteus Spectrum、G502 HERO、G502 X（有线版） | USB 数据线 | 待验证 |
| G502 LIGHTSPEED、G502 X PLUS、G502 X PLUS Millennium Falcon | USB 数据线、LIGHTSPEED 接收器 | 待验证 |
| PRO X SUPERLIGHT（初代，`c094` / `4093`） | USB 数据线、LIGHTSPEED 接收器 | 待验证 |
| G PRO Wireless、G703、G903 HERO | USB 数据线、LIGHTSPEED 接收器 | 待验证 |
| G604 LIGHTSPEED | LIGHTSPEED 接收器 | 待验证 |
| G102 LIGHTSYNC、G203 LIGHTSYNC（`c092`） | USB 数据线 | 待验证 |

G304 与 G305 共用设备 ID，目前仅 G304 完成本项目的实机验证。G502 HERO 包括使用相同设备 ID 的 SE、K/DA 等版本。G502 X LIGHTSPEED 已实测 DPI、原生按键映射、四档回报率、断电保持和备份恢复。[查看 G502 X LIGHTSPEED 实机记录](docs/testing.md#g502-x-lightspeed-实机结果) · [查看 G304 实机记录](docs/testing.md#g304-lightspeed-实机结果)

OpenMouse 机主通过接收器验证了初代 PRO X SUPERLIGHT 的 DPI 写入、回读和 1600 DPI 断电保持。OpenMouse 还验证了 G102 的 DPI、回报率和配置名写入、回读与恢复。本项目使用公开配置页做离线回归。[PRO X SUPERLIGHT 机主记录](https://github.com/OpenMouse-Project/mouse-protocol/issues/159) · [G102 上游记录](https://github.com/OpenMouse-Project/mouse-protocol/blob/088b7dd644663602c53ca92027bb995fb3e65d79/src/drivers/logitech/onboard-profiles.ts#L274-L276)

> [!TIP]
> 如果你持有表中待验证的型号，欢迎提交实机结果。其他罗技 HID++ 2.0 鼠标也可以提交只读诊断报告，详见[参与贡献](#参与贡献)。

## 功能与限制

### 核心功能

- **DPI 灵敏度**：最多配置五档 DPI，可单独启用或禁用档位，设置默认档并在设备支持时设置 Shift 档。标尺上的实心点表示当前生效档，外圈表示选中档，「档号 · DPI」标签随数值升高以区分相邻档位。点击标尺、拖动节点或输入数值可实时试用运行 DPI，放弃草稿时会尝试恢复原值。如果档位或已确认的试用值被外部调整，程序会保留新选择，放弃草稿后会重新读取并提示。
- **回报率**：列出设备支持的回报率与对应报告间隔，可对照配置中的已存值、草稿值以及窗口顶部显示的实时运行值。
- **普通层按键映射**：支持鼠标动作、单键、带 8 路左右修饰键（左/右 Ctrl/Shift/Alt/Win）的键盘快捷键、7 种媒体键、DPI/配置切换等原生动作，以及禁用按键。协议槽位 `0` 受保护。普通左键可以位于其他槽位，保存时必须保留至少一个。G502 X 使用俯视和左侧实物图。经典 G502、G102/G203、G304/G305、G703、PRO X SUPERLIGHT、G PRO Wireless、G903 和 G604 提供双视图插画，点图上的实体按键即可选择对应槽位。槽位下拉框显示当前绑定，已知布局显示实体键名，其他布局显示槽位编号。未修改的备用层和未知绑定保持原样。
- **板载配置管理**：顶部显示当前生效配置，「编辑配置」用于选择草稿所属配置，支持新增副本到空闲槽位或删除配置（至少保留一份启用）。
- **系统托盘与常规设置**：右键托盘图标可查看「当前电量」、切换已保存的配置或 DPI 档位，并保留主窗口中尚未保存的草稿。悬停提示也显示电量。点击右上角「应用设置」可配置关闭主窗口行为（每次询问、隐藏到系统托盘、退出程序、最小化到任务栏并保留托盘图标）与登录 Windows 时自动启动。

### 适用范围与限制

- **系统要求**：仅支持 64 位 Windows 10 / 11。
- **界面语言**：桌面编辑器默认使用简体中文。在右上角「应用设置」的版本更新上方，通过「语言」下拉框选择 English 即可切换。程序会保留当前草稿，并记住此 Windows 用户的选择。下次打开验证向导和逐键核对窗口时也会使用所选语言。
- **软件互斥**：写入、切换配置与试用 DPI 前，须关闭 Logitech G HUB、Onboard Memory Manager（OMM）和 Logitech Gaming Software。
- **范围边界**：不支持宏编程与灯效（RGB）编辑；可修改的按键和动作以本机 `validation.txt` 记录为准。

## 开始使用

在 [GitHub 最新发布页](https://github.com/REEEEEAAAAAL/lg-hub-lite/releases/latest)的 Assets 列表中，下载并解压 `lg-hub-lite-*-win64.zip` 便携包。压缩包内含 `LG Hub Lite.exe`、`lghub-lite-cli.exe`、`prepare-validation.bat`、`scripts/prepare-validation.ps1`、`README.md`、`README.en.md`、`LICENSE`、`THIRD_PARTY_NOTICES.md`、`docs/testing.md`、`docs/testing_en.md` 和 MinGW-w64 运行库许可目录 `licenses/`。校验时，在 PowerShell 中运行 `Get-FileHash -LiteralPath '<ZIP 文件路径>' -Algorithm SHA256`，将占位符替换为下载的 ZIP 文件路径，再与同页 Assets 列表中该文件旁的 SHA-256 核对。

1. **连接并读取。** 接上 USB 数据线或插入接收器，运行便携目录中的 `LG Hub Lite.exe`，在「设备连接」中选择鼠标。无线鼠标休眠时，先移动唤醒再点「重新读取」。只查看设置到此即可。
2. **首次启用写入（每只鼠标一次）。** 如果右上角「应用设置」已显示「已载入，适用于当前鼠标。」，可跳过；否则双击便携目录里的 `prepare-validation.bat` 按引导完成[验证文件夹准备](#首次保存前准备验证文件夹)。
3. **编辑并保存。** 在「编辑配置」中选择目标配置，调整设置后点「保存到鼠标」。保存成功后，目标配置和所选 DPI 档位立即生效；若鼠标处于主机模式，程序会先请求确认切换到板载模式。

在「应用设置」点「检查更新」，有新版时点「查看新版」前往下载。默认仅在打开主界面或设置页时自动检查，每 24 小时最多一次，可在设置中关闭。

## 写入与恢复

### 首次保存前准备验证文件夹

不同鼠标或固件存储配置、给按键编号的方式可能不同，因此首次写入前需要在本机建一个**验证文件夹**，放进 **3 个文件**：2 份鼠标设置快照（`.lghsnap`）和 1 份你的确认记录（`validation.txt`）。

**推荐方式（一键脚本引导）：**

1. **退出罗技官方软件，双击运行 `prepare-validation.bat`。** 保持 G HUB、Onboard Memory Manager 和 Logitech Gaming Software 已完全关闭（托盘图标也要退出），在解压目录中双击 `prepare-validation.bat`，按窗口提示依次完成：
   - **第 1 步（读取快照）**：有数据线的型号先用 USB 连接。G304 等仅接收器型号通过接收器连接并移动唤醒。按回车，脚本自动识别鼠标并保存第 1 份快照。若格式仅支持诊断，可选择保存这一份快照后结束。
   - **第 2 步（重连比对）**：按提示换用接收器或重新拔插当前连接，按回车，脚本会自动搜索鼠标、保存第 2 份快照并完成比对。
   - **第 3 步（确认鼠标并生成 `validation.txt`）**：核对显示的型号、DPI 档位与按键列表是否符合你的鼠标。确认后输入 `Y` 即生成验证文件并自动解锁全部可改按键与功能（0 号左键受保护）；直接回车会保留快照并退出。
2. **在程序里选择验证文件夹。** 向导会显示文件夹路径并尝试复制到剪贴板。打开 `LG Hub Lite.exe`，点击右上角「应用设置」→「选择验证文件夹」，在弹窗底部「文件夹」框粘贴或输入该路径并确认。看到 **「已载入，适用于当前鼠标。」** 即完成，程序会记住路径。

<details>
<summary>手动在 PowerShell 中分步操作（适合排查问题或不用脚本时）</summary>

1. **读取第 1 份快照。** 先退出 G HUB、Onboard Memory Manager 和 Logitech Gaming Software。能通过数据线连接的型号先用 USB 直连，仅接收器型号用接收器连接。打开包含 `lghub-lite-cli.exe` 的文件夹，点击地址栏输入 `powershell` 并回车。

   复制运行[采集并比对快照](docs/testing.md#采集并比对快照)里的**第一段命令**。提示输入「集合序号」时，在列表中找到鼠标对应且 `input`、`output` 都至少为 `20` 的那一行，输入行首数字。看到 `Stable capture saved` 表示第 1 份快照已保存；**保留这个窗口**。

2. **重新连接，读第 2 份并比对。** 保持同一只鼠标、固件和设置不变，按下表重新连接后，在刚才的窗口运行指南里的**第二段命令**：

   | 你的鼠标 | 第二次怎么连接 | 生成的文件 |
   | --- | --- | --- |
   | USB 和 LIGHTSPEED 双连接 | 拔下数据线，插入接收器并移动鼠标唤醒 | `wireless.lghsnap` |
   | 仅用 LIGHTSPEED 接收器 | 重新插入接收器并移动鼠标唤醒 | `wireless-repeat.lghsnap` |
   | 只能用线连接 | 拔下 USB 数据线再插回 | `wired-repeat.lghsnap` |

   提示「集合序号」时同样选 `input`、`output` 均 ≥ `20` 的行；提示「设备索引」时，有线填 `255`，接收器通常填 `1`（对应配对槽位 `1`–`6`）。看到 `Device identity, firmware, capabilities and storage match.` 表示两份一致；若不一致，请核对所选鼠标及设置后再从第 1 步重来。

3. **核对鼠标并填写 `validation.txt`。** 在同一窗口运行 `notepad (Join-Path $evidenceDir 'validation.txt')` 创建记录文件，每行一项，**只写自己实机确认过的项目**后保存：

   - **只改 DPI、回报率或管理/恢复配置**：对照已知板载配置与实际按键功能，确认其与 `inspect` 的档位和绑定表一致后，写一行 `layout-confirmed` 即可。
   - **还要修改按键**：按[核对实体按键与原生动作](docs/testing.md#核对实体按键与原生动作)确认实体按键与 `Protocol button slot <槽位号>` 的对应关系（`verify-buttons` 只检测按下信号，槽位编号仍需对照 `inspect` 或界面绑定确认），再补充已确认的 `button <槽位号>`，以及 `native-keyboard-confirmed`（键盘单键与组合键）或 `action <类型> <值> <修饰符>`。示例：

   ```text
   layout-confirmed
   button 1
   native-keyboard-confirmed
   action special 5 0
   ```

4. **在应用里选择文件夹。** 在同一 PowerShell 窗口输入 `$evidenceDir` 并回车查看完整路径。打开右上角「应用设置」→「选择验证文件夹」，选中该目录并确认显示 **「已载入，适用于当前鼠标。」**。

</details>

快照和备份含有这只鼠标的设备标识和原始配置，请保存在本机。

### 写前备份与故障恢复

- **点「保存到鼠标」后，程序会先备份。** 它重新读取当前配置，检查其他软件是否在使用或改动鼠标，并把完整配置备份到 `%LOCALAPPDATA%\LGHubLite\backups`。确认备份能正确读回后才开始写入。
- **写完后，程序会自动核对。** 它从鼠标读回刚写入的数据，逐字节比对。若写入期间模式、配置或档位发生变化，程序会跳过激活并提示重新读取。否则会激活目标配置并核对实际 DPI 和设备可读的回报率。
- **如果中途断开，先点「重新读取」。** 看到「状态待核实」时也这样处理。程序会等你决定下一步。需要还原时，在「编辑配置」选好目标配置后点「恢复备份」，选择这只鼠标的原始备份并确认。[保存与恢复的详细步骤](docs/testing.md#写入与恢复顺序)

## 构建与测试

需要 CMake 3.21+ 和支持 C++20 的 64 位工具链。以下命令从仓库根目录的 PowerShell 运行，默认使用 MinGW-w64（GCC 10+）：

```powershell
$buildDir = 'build'
cmake -S . -B $buildDir -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build $buildDir --parallel 4
ctest --test-dir $buildDir --output-on-failure
```

构建目录中会生成 `LG Hub Lite.exe` 和命令行工具 `lghub-lite-cli.exe`（[CLI 用法与离线草稿示例](docs/testing.md)）。默认构建启用设备写入（`LGH_ENABLE_DEVICE_WRITES=ON`）。若需构建禁止设备写入与 DPI 试用的纯只读版本，可在配置阶段传入 `-DLGH_ENABLE_DEVICE_WRITES=OFF`（例如输出到 `build-readonly`）。

Windows 下的 CTest 离线运行。`core` 覆盖补丁、备份、恢复与故障组合，生成式用例失败时会打印种子。`hid_device` 使用模拟 HID++ 端点，`editor_flow` 使用模拟后端并要求当前会话允许创建独立桌面，`validation_wizard` 在临时目录中模拟采集。只读版和写入版请使用不同的构建目录。测试程序不会装入便携包。

如需用本机快照复测，可运行 `lgh_tests.exe --replay <首份验证快照> <待测快照> [更多快照...]`。首份快照旁须有另一份验证快照及 `validation.txt`。测试在内存中逐个修改并还原已启用配置的回报率，需要至少两个可用档位。请保留所有设备文件在本机。

执行以下命令将 `LG Hub Lite.exe`、`lghub-lite-cli.exe`、一键验证脚本（`prepare-validation.bat`、`scripts/prepare-validation.ps1`）、中英文 README、[项目许可证](LICENSE)、[第三方声明](THIRD_PARTY_NOTICES.md)和中英文验证指南（[简体中文](docs/testing.md) · [English](docs/testing_en.md)）整理到便携目录。便携版 README 从对应的发布标签在线加载截图。MinGW 构建还会安装 `licenses/` 中的运行库许可文件。

```powershell
cmake --install $buildDir --prefix "$buildDir/portable" --strip
```

MinGW 的 `--strip` 只移除安装副本中的调试信息和符号表，原始构建保留符号。

<details>
<summary>Visual Studio 2022 (MSVC)</summary>

```powershell
cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64
cmake --build build-msvc --config Release
ctest --test-dir build-msvc -C Release --output-on-failure
```

可执行文件位于 `build-msvc/Release/`。打包便携目录时将上文的 `$buildDir` 设为 `build-msvc`，并为 `cmake --install` 指定 `--config Release`（MSVC 使用静态 CRT `/MT`，便携目录不包含 `licenses/` 目录）。

</details>

## 参与贡献

欢迎通过 Issue 或 Pull Request 提交实机反馈、改进文档或扩展鼠标型号支持。

- **提交实机验证结果**。持有表中待验证型号的用户可按[只读诊断与本机验证](docs/testing.md#只读诊断与本机验证)核对设备、回报率与实体按键，在 Issue 中注明型号、连接方式、已测项目及结果。
- **使用或贡献未收录罗技鼠标**：只要设备符合 HID++ 2.0 且具备 `0x2201` + `0x8100` 板载格式 1–5（255/256 字节扇区），运行 `prepare-validation.bat` 完成链路一致性验证即可在图形界面解锁编辑与写入（双模鼠标仍须分别采集有线与无线快照，单模采集两份同链路快照）；选择未收录鼠标的验证文件夹时需要确认。每次启动后，首次对这只鼠标试用 DPI、保存、恢复或切档时会再次确认。取消试用后仍可编辑草稿，重新读取后可再次试用。缺少实体布局时，下拉框显示槽位编号。向导还提供可选的实体键观测流程，并在结束时调用 `lghub-lite-cli.exe report` 自动生成已剔除 `unit_id` 的 `contribution-report.md`（不兼容的格式 6/7 等未知机型也会一并生成单份只读诊断报告）。欢迎直接提交 `contribution-report.md` 中的设备能力与按键记录 PR；**仍切勿上传包含设备 `unit_id` 与原始配置的 `.lghsnap` 或 `.lghbackup` 文件**。

## 许可说明

- 项目源码采用 MIT 开源协议，全文见 [LICENSE](LICENSE)。
- HID++ 协议参考、设备图来源及 MinGW-w64 / GCC 静态运行库许可见[第三方声明](THIRD_PARTY_NOTICES.md)。
