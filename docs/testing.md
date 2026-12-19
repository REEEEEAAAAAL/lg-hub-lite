# LG Hub Lite 诊断、验证与贡献

完整兼容列表见[兼容型号](../README.md#兼容型号)。下文提供「一键向导（推荐）」与「手动 CLI」两种路径，其中一键向导已覆盖验证解锁与新型号脱敏报告导出。

## 只读诊断与本机验证

### 一键验证与脱敏贡献（推荐）

普通用户与新型号贡献者无需手动拼接 CLI 命令。关闭罗技官方软件（G HUB / OMM / LGS）后，双击便携目录中的 `prepare-validation.bat` 按提示操作即可：

1. **自动识别并采集快照。** 有数据线的型号先用 USB 直连。仅接收器型号直接插接收器并移动唤醒。
   - **兼容的板载格式与连接。** 采集首份快照后，按提示重连并采集第 2 份。双模鼠标切换到无线接收器，单模鼠标拔插重连。核对型号、DPI 档位和实体按键后输入 `Y` 生成 `validation.txt`。在「应用设置」→「选择验证文件夹」中选取向导显示的目录。使用未收录型号时，应用会在首次写入前请求确认。
   - **仅诊断的格式或连接。** 可按提示保存单份只读快照和 `contribution-report.md`，流程到此结束。
2. **可选按键观测。** 对完成双快照验证的未收录鼠标，向导会询问是否打开逐键核对窗口（`verify-buttons-gui`）来记录实体键的按下信号。向导会尝试生成脱敏的 `contribution-report.md`，可附到 GitHub Issue 或 PR。`.lghsnap` 和 `.lghbackup` 原始文件含设备身份和原始配置，请留在本机。

验证向导、逐键核对窗口和原生动作验收窗口在下次打开时使用「应用设置」→「语言」中保存的偏好。手动 CLI 的命令用法和诊断字段采用英文。

<details>
<summary>手动 PowerShell / CLI 分步参考（适合排查问题、离线草稿或只读构建）</summary>

以下 PowerShell 示例从解压目录（或将 `$cli` 设为 `'.\build\lghub-lite-cli.exe'`）运行。直接运行 CLI 可查看全部参数；使用 `-DLGH_ENABLE_DEVICE_WRITES=OFF` 可编译纯只读版。

### 采集并比对快照

`enumerate` 列出罗技 HID 集合，挑选输入/输出长度至少 20 字节的接口。USB 直连设备索引固定为 `255`，接收器配对槽位为 `1`–`6`。每次 `diagnose` 会连续两次只读采集，板载字节一致才写盘；`compare` 核对设备身份、固件、能力与扇区一致性（未收录双模鼠仍须分别采集有线与无线）。

```powershell
$cli = '.\lghub-lite-cli.exe'
$evidenceDir = Join-Path $env:LOCALAPPDATA ('LGHubLite\validation\' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force -Path $evidenceDir | Out-Null
& $cli enumerate
$collection = Read-Host '输入鼠标的集合序号'
$firstIndex = Read-Host '输入首次采集的设备索引（接收器 1–6，USB 直连 255）'
$firstName = if ($firstIndex -eq '255') { 'wired.lghsnap' } else { 'wireless.lghsnap' }
$first = Join-Path $evidenceDir $firstName
& $cli diagnose $collection $firstIndex $first
& $cli inspect $first
```

重连同一只鼠标后再枚举并采集第 2 份快照：

```powershell
& $cli enumerate
$collection = Read-Host '输入重新枚举后的集合序号'
$deviceIndex = Read-Host '输入目标鼠标的设备索引（接收器 1–6，USB 直连 255）'
$secondName = if ($firstIndex -ne '255') { 'wireless-repeat.lghsnap' } elseif ($deviceIndex -eq '255') { 'wired-repeat.lghsnap' } else { 'wireless.lghsnap' }
$second = Join-Path $evidenceDir $secondName
& $cli diagnose $collection $deviceIndex $second
& $cli compare $first $second
```

### 核对实体按键与原生动作

用 `button-info` / `observe-buttons` 查看 `0x8110` 按键能力，或运行带原生引导窗口的 `verify-buttons-gui`（控制台版为 `verify-buttons`）逐键记录按键报告，并用 `report` 随时导出已剥离 `unit_id` 的贡献摘要：

```powershell
& $cli button-info $collection $deviceIndex
& $cli observe-buttons $collection $deviceIndex 60
& $cli verify-buttons-gui $collection $deviceIndex (Join-Path $evidenceDir 'buttons.txt')
& $cli report $second (Join-Path $evidenceDir 'contribution-report.md') (Join-Path $evidenceDir 'buttons.txt')
```

`verify-buttons-gui` 仅检测 `0x8110` 报告位，确定新机型物理键映射时仍需对照实际板载绑定确认协议槽位；续测时使用新日志路径并在末尾追加旧日志路径。若手工编写 `validation.txt` 放在两份快照同目录，仅填写实机确认条目：

| 记录格式 | 填写依据 |
| --- | --- |
| `layout-confirmed` | 已核对板载布局（小端 DPI、起始偏移 32 普通层绑定、扇区末 2 字节大端 CRC）与实体键对应关系。 |
| `button N` | 已确认协议槽位 `N` 对应的实体按键（槽位从 0 编号，槽位 0 原左键受保护）。 |
| `action 类型 值 修饰符` | 已验证该原生动作参数。 |
| `native-keyboard-confirmed` | 已用实体输入验证键盘单键与组合键报告格式。 |

### 离线草稿

补丁使用 ASCII 文本与十进制整数（支持 `#` 注释），`sector` 必填，其余仅写修改字段。示例（保存为 `change.txt`）：

```text
sector 1
rate 500
dpi 800 1500 2000 3300 5000 3 3
button 1 key 6 3
```

`dpi` 依次为 5 档 DPI，`0` 表示禁用档，后接默认档索引和 Shift 档索引。默认档和支持的 Shift 档必须指向已启用的档位（索引 0–4）。无 DPI Shift 时照抄 `inspect` 显示的原始 `shift` 数值，包括 `255`。

| 动作类型 | 值 | 修饰符 |
| --- | --- | --- |
| `mouse` | 鼠标按键 1–16 | 0 |
| `key` | 键盘 HID usage 4–164 | HID 修饰符位图 0–255 |
| `media` | 下一曲 181、上一曲 182、停止 183、播放/暂停 205、静音 226、音量加 233、音量减 234 | 0 |
| `special` | 1/2 左右滚动，3/4 增减 DPI，5 循环 DPI，6 默认 DPI，7 DPI Shift，8/9 下/上配置，10 循环配置 | 0 |
| `disabled` | 0 | 0 |

```powershell
& $cli draft $first (Join-Path $evidenceDir 'change.txt') (Join-Path $evidenceDir 'draft.lghsnap')
```

</details>

## 写入与恢复顺序

关闭 G HUB、Onboard Memory Manager（OMM）和 Logitech Gaming Software。使用启用写入的 CLI，以 `diagnose` 重新取得当前连接的原始快照作为操作基准，保存到新文件。下列为子命令的参数顺序，尖括号内填实际值，方括号内为可选项。

```text
save <集合序号> <设备索引> <最新原始快照> <补丁文件> <第一份快照> <第二份快照> <验证文件> [--use-onboard] [--dpi-slot=0..4]
restore <集合序号> <设备索引> <最新原始快照> <原始备份> <目标配置扇区> <第一份快照> <第二份快照> <验证文件> [--use-onboard]
```

1. 用 `draft` 核对补丁差异。`--use-onboard` 明确允许从主机模式切换到板载模式，鼠标已在板载模式时可省略。停用当前生效的 DPI 档位时，保存须用 `--dpi-slot` 指定一个仍启用的替代档位。只切换到已有配置时，补丁中只需 `sector`。
2. 保存前，程序复读当前配置并将完整原始快照持久备份到 `%LOCALAPPDATA%\LGHubLite\backups`。备份读回后再次检查设备状态。配置和运行选择均无需更改时，会直接结束。
3. CLI 保存只修改目标配置扇区。写后逐字节核对全部扇区，确认模式、生效配置及档位未被切换，才激活并检查运行状态。即使无需写入也会核对运行 DPI 和设备可读的回报率。记下备份路径，以便恢复。
4. 退出后断电重连鼠标，无线连接另检查重插接收器后的设置。分别验证设备支持的连接方式，回报率应另做实测。
5. 如需还原，用新的当前快照及同一设备的原始备份执行 `restore`。恢复前同样备份当前数据。恢复范围仅限选定的已启用配置扇区，排除配置目录和宏存储区。允许当前目标扇区 CRC 损坏，仍须校验备份、设备身份、格式、目录和其他扇区。恢复后逐字节核对原始数据。

遇到断连、超时或结果待核实时，保留备份并重新读取，分别核对已写入的数据和当前运行状态。普通保存或恢复失败后不会自动重试写入或回滚。

撤销 DPI 试用时，如果恢复命令发出后丢失应答，程序只会读回核对。只有同一设备的配置与档位仍匹配且 DPI 精确恢复到原值时才确认成功。无法核实时先检查当前 DPI，选择「重新读取」或「放弃草稿」会再次尝试恢复。

新增配置时先写入并读回副本，再更新目录。如果第一步中断，目录可能没变，但停用页可能已经改变。先重读核对，勿重复提交。目录、停用页或多页损坏时，单个已启用配置的恢复操作无法修复这些区域。

## 原生动作验收

`acceptance` 是会临时写入的前台测试，专用于 **G502 X LIGHTSPEED**。运行前应已核对配置 1/2、上下音量键的协议槽位 9/10 和原始 DPI 布局，鼠标须处于板载模式。其他型号使用上面的通用验证步骤。

```text
acceptance <集合序号> <设备索引> <有线快照> <无线快照> <验证文件> <新日志路径> [起始项目序号] [结束项目序号]
```

默认运行第 1–27 项，可指定范围复测。按窗口提示操作，点击「应用本项」才会临时修改配置。试验开始后若中途失败，须先选择「恢复并结束」核对状态，再开始新一轮。进入下一项或关闭窗口时，程序只恢复本项已核实的改动和原来的运行选择。若读回包含其他修改，程序会停止恢复。保留备份并重新核对，可选「恢复并结束」再次尝试，也可点窗口关闭按钮确认退出，日志会标记恢复未完成。按键、DPI 和回报率结果写入本轮日志，需手动将已核对的项目记入 `validation.txt`。

## G502 X LIGHTSPEED 实机结果

- 有线和无线均通过单键、快捷键、禁用、鼠标动作、七种媒体动作、DPI 和配置切换验证。
- 在普通用户权限下完成保存和恢复。退出程序、鼠标断电和重插接收器后，板载设置仍然保留。恢复备份后，全部 6 个扇区共 1530 字节与原始快照一致。
- 两种连接下，请求 15250 DPI 时均读回 15300 DPI。无线测试中，上方音量键曾在一次短按后切换两档，后续短按复测均只切换一档。

下表记录前台连续移动五秒时测得的 Windows Raw Input 事件频率。

| 设定 Hz | 有线 Hz | 无线 Hz |
| ---: | ---: | ---: |
| 125 | 125.12 | 125.04 |
| 250 | 250.18 | 250.15 |
| 500 | 499.06 | 499.36 |
| 1000 | 992.38 | 974.17 |

## G304 LIGHTSPEED 实机结果

2026-12-02 在 Windows 上通过 LIGHTSPEED 接收器测试。鼠标型号 ID 为 `4074`，主固件为 `RQM 68.02.B0021`。板载格式 3，有 1 个用户配置和 6 个普通层按键槽位，目录和用户配置各占 255 字节。接收器拔插前后的两份快照逐字节一致。

- 按下实体 DPI 键后，读回值从 1600 切换到 3200 DPI。实体侧后键和侧前键分别触发浏览器后退和前进。
- 备份后将第三档改为 1700 DPI 并设为默认档，将回报率设为 500 Hz，将侧后键从后退改为前进。配置写入后与草稿逐字节一致。关闭并重新打开鼠标电源后，再次读回 1700 DPI 和 2 ms 回报率设置，侧后键仍能触发前进。
- 从备份恢复后，目录、用户配置和运行状态全部与测试前的快照逐字节一致。恢复后的当前 DPI 为 1600，回报率设为 1000 Hz，侧后键绑定恢复为后退。

本次回报率结果来自设备的设置读回。按键实测覆盖侧键与 DPI 键。
