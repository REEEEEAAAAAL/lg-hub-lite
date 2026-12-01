<h1 align="center">LG Hub Lite</h1>

<p align="center">
  简体中文 | <a href="README.en.md">English</a>
</p>
<p align="center">
  Windows 10/11 x64 原生轻量级罗技 G502 系列鼠标板载内存配置工具（C++20 / Win32）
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

LG Hub Lite 通过原生 HID++ 2.0 协议直接读取和配置罗技 G502 系列鼠标的板载内存，无需安装或后台常驻 Logitech G HUB / Onboard Memory Manager（OMM）。

默认构建启用写入能力（`LGH_ENABLE_DEVICE_WRITES=ON`）。加载本机验收材料前，可以查看配置并在设备条件允许时试调实时 DPI。保存、恢复和托盘切换需要两份匹配的只读快照及实机核对的验收记录。每次持久写入前，程序会自动备份完整板载配置到 `%LOCALAPPDATA%\LGHubLite\backups`，写后逐字节校验。纯只读构建可禁用设备写入与 DPI 试用。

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
- `lghub-lite-cli.exe`：命令行诊断与验收工具，负责枚举 HID 集合、采集和比对只读双快照（`.lghsnap`）、核对实体按键、生成离线草稿以及通过 CLI 执行保存和恢复。

## 兼容型号

| 可识别的型号 | 连接方式 | 实机验证 |
| --- | --- | --- |
| **G502 X LIGHTSPEED** | USB 数据线、LIGHTSPEED 接收器 | 两种连接均已验证 |
| G502 Proteus Core、G502 Proteus Spectrum、G502 HERO、G502 X（有线版） | USB 数据线 | 待验证 |
| G502 LIGHTSPEED、G502 X PLUS、G502 X PLUS Millennium Falcon | USB 数据线、LIGHTSPEED 接收器 | 待验证 |

G502 HERO 包括使用相同设备 ID 的 SE、K/DA 等版本。G502 X LIGHTSPEED 已实测 DPI、原生按键映射、四档回报率、断电保持和备份恢复。[查看实机记录与回报率测量结果](docs/testing.md#g502-x-lightspeed-实机结果)

> [!TIP]
> 欢迎持有「待验证」G502 型号，以及其他罗技 HID++ 2.0 鼠标型号（不仅限于 G502）的用户协助验证或提交支持，详情见[参与贡献](#参与贡献)。

## 功能与限制

### 核心功能

- **DPI 灵敏度**：最多配置五档 DPI，可单独启用或禁用档位，设置默认档并在设备支持时设置 Shift 档。标尺上的实心点表示当前生效档，外圈表示选中档，「档号 · DPI」标签随数值升高以区分相邻档位。点击标尺、拖动节点或输入数值可实时试用运行 DPI，放弃草稿时恢复原值。
- **回报率**：列出设备支持的回报率与对应报告间隔，可对照配置中的已存值、草稿值以及窗口顶部显示的实时运行值。
- **普通层按键映射**：支持鼠标动作、单键、带 8 路左右修饰键（左/右 Ctrl/Shift/Alt/Win）的键盘快捷键、7 种媒体键、DPI/配置切换等原生动作，以及禁用按键。原左键（协议槽位 `0`）受保护，且配置中始终保留至少一个普通左键。G502 X LIGHTSPEED 的 11 键布局提供俯视/左侧实物图交互标注，其余型号通过协议槽位列表编辑；未修改的备用层和未知绑定保持原样。
- **板载配置管理**：顶部显示当前生效配置，「编辑配置」用于选择草稿所属配置，支持新增副本到空闲槽位或删除配置（至少保留一份启用）。
- **系统托盘与常规设置**：右键托盘图标可查看「当前电量」、切换已保存的配置或 DPI 档位，并保留主窗口中尚未保存的草稿。悬停提示也显示电量。点击右上角「应用设置」可配置关闭主窗口行为（每次询问、隐藏到系统托盘、退出程序、最小化到任务栏并保留托盘图标）与登录 Windows 时自动启动。

### 适用范围与限制

- **系统要求**：仅支持 64 位 Windows 10 / 11。
- **界面语言**：图形界面当前仅提供简体中文。
- **软件互斥**：写入、切换配置与试用 DPI 前，须关闭 Logitech G HUB、Onboard Memory Manager（OMM）和 Logitech Gaming Software。
- **范围边界**：不支持宏编程与灯效（RGB）编辑；可修改的按键槽位与动作以本机 `acceptance.txt` 记录为准。

## 开始使用

从 [GitHub Releases](https://github.com/REEEEEAAAAAL/lg-hub-lite/releases/tag/v0.1.1) 下载并解压 `lg-hub-lite-v0.1.1-win64.zip`。压缩包内含 `LG Hub Lite.exe`、`lghub-lite-cli.exe`、`README.md`、`README.en.md`、`LICENSE`、`THIRD_PARTY_NOTICES.md`、`docs/testing.md` 和 MinGW-w64 运行库许可目录 `licenses/`。可用 PowerShell 的 `Get-FileHash .\lg-hub-lite-v0.1.1-win64.zip -Algorithm SHA256` 与同一 Release 的 Assets 列表中 ZIP 文件旁的 SHA-256 核对。

1. **连接并读取。** 接上 USB 数据线或插入接收器，运行便携目录中的 `LG Hub Lite.exe`，在「设备连接」中选择鼠标。无线鼠标休眠时，先移动唤醒再点「重新读取」。只查看当前设置到此即可。
2. **启用保存。** 关闭 G HUB、OMM 和 Logitech Gaming Software。按[写入与恢复](#写入与恢复)用 `lghub-lite-cli.exe` 为这只鼠标生成双快照与 `acceptance.txt`，再打开右上角「应用设置」，点击「选取验收文件夹」选择该目录。程序会为当前用户记住路径，后续无需重复选取。
3. **编辑并保存。** 在「编辑配置」中选择目标配置，调整设置后点「保存到鼠标」。保存成功后，目标配置和所选 DPI 档位立即生效。鼠标处于主机模式时，程序会先请求确认切换到板载模式。

## 写入与恢复

### 为什么需要本机验收

不同型号、固件或板载格式版本的内存扇区和按键槽位可能不同。通过“两次独立只读快照一致 + 实机核对的 `acceptance.txt`”校验设备身份、固件与格式，可以避免将未经确认的布局写入真实硬件。

本机验收文件夹需要 `acceptance.txt` 和两份独立读取、比对一致的快照，且必须来自同一只鼠标、同一固件和相同的板载配置：

| 设备类型 | 第一份快照 | 第二份快照 |
| --- | --- | --- |
| 带接收器的型号 | USB 直连，`wired.lghsnap` | 切换到接收器，`wireless.lghsnap` |
| 纯有线型号 | USB 直连，`wired.lghsnap` | 拔插鼠标后再次读取，`wired-repeat.lghsnap` |

`acceptance.txt` 使用纯文本记录经实机核对的项目，最小结构如下（仅填写实际验证过的槽位和动作）：

```text
layout-confirmed
button 1
button 9
native-keyboard-confirmed
action special 5 0
```

其中 `layout-confirmed` 表示已核对板载结构与实体按键映射，`button N` 声明已确认的协议槽位，`native-keyboard-confirmed` 解锁编码范围内的键盘单键与组合键，`action ...` 逐项声明已验证的非键盘动作。快照和备份包含设备标识及原始配置，请妥善留在本机。完整采集与命令示例见[只读诊断与本机验收](docs/testing.md#只读诊断与本机验收)。

### 写前备份与故障恢复

- **写前校验与备份**：持久写入前，程序会复读设备并检查软件冲突及外部变化，同时将完整原始快照备份到 `%LOCALAPPDATA%\LGHubLite\backups` 并从磁盘读回校验。
- **写后核验**：写入目标扇区后会先逐字节读回比对，一致后再激活配置并核对运行 DPI 与回报率。
- **中断处理与还原**：若连接中断或提示「状态待核实」，先点「重新读取」（程序不会自动重试写入或回滚）。需要还原时点「恢复备份」，选择同一只鼠标的原始备份并确认要恢复的已启用配置。[保存与恢复的核验步骤](docs/testing.md#写入与恢复顺序)

## 构建与测试

需要 CMake 3.21+ 和支持 C++20 的 64 位工具链。以下命令从仓库根目录的 PowerShell 运行，默认使用 MinGW-w64（GCC 10+）：

```powershell
$buildDir = 'build'
cmake -S . -B $buildDir -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build $buildDir --parallel 4
ctest --test-dir $buildDir --output-on-failure
```

构建目录中会生成 `LG Hub Lite.exe` 和命令行工具 `lghub-lite-cli.exe`（[CLI 用法与离线草稿示例](docs/testing.md)）。若需构建禁止设备写入与 DPI 试用的纯只读版本，可在配置阶段传入 `-DLGH_ENABLE_DEVICE_WRITES=OFF`（例如输出到 `build-readonly`）。

执行以下命令将 `LG Hub Lite.exe`、中英文 README、[项目许可证](LICENSE)、[第三方声明](THIRD_PARTY_NOTICES.md)和[验证指南](docs/testing.md)整理到便携目录。MinGW 构建还会安装 `licenses/` 中的运行库许可文件。`lghub-lite-cli.exe` 位于构建目录，可手动复制到便携目录。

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

可执行文件位于 `build-msvc/Release/`。打包便携目录时将上文的 `$buildDir` 设为 `build-msvc`，并为 `cmake --install` 指定 `--config Release`（MSVC 使用静态 CRT `/MT`，便携目录不包含 `licenses/` 目录）。

</details>

## 参与贡献

欢迎各种形式的贡献（Issue、实机测试反馈、文档完善与 Pull Request），尤其欢迎扩展更多鼠标型号的支持——**不仅限于 G502 系列**：

- **验证待测试的 G502 型号**：可按[只读诊断与本机验收](docs/testing.md#只读诊断与本机验收)完成只读探测、回报率与实体按键核对，并在 Issue 中反馈实测结果。
- **适配其他罗技鼠标（不限于 G502）**：图形界面目前支持已识别的 G502 系列。对其他罗技 HID++ 2.0 型号，可用 `enumerate` 列出 HID 集合、`diagnose` 尝试只读探测，以及 `inspect` 离线查看采集结果。可用信息取决于设备支持的功能，包括设备名称、固件版本、功能索引和 `0x8100` 板载内存描述符。欢迎提交 USB 或接收器 PID、HID++ 能力摘要、按键槽位核对记录或支持新型号的 PR。
- **隐私提醒**：反馈设备信息时请只贴脱敏后的文本摘要，**切勿在 Issue 或 PR 中上传包含设备 `unit_id` 与原始配置的 `.lghsnap` 或 `.lghbackup` 文件**。

## 许可说明

- 项目源码采用 MIT 开源协议，全文见 [LICENSE](LICENSE)。
- HID++ 协议参考、设备图来源及 MinGW-w64 / GCC 静态运行库许可见[第三方声明](THIRD_PARTY_NOTICES.md)。
