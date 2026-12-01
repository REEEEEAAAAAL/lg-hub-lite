# LG Hub Lite 诊断与验证

本页的实机结果来自 G502 X LIGHTSPEED。其他已识别型号仍待实机验证，完整列表见[兼容型号](../README.md#兼容型号)。

## 只读诊断与本机验证

> 普通用户可直接双击便携目录中的 `prepare-validation.bat` 按引导完成下方快照采集、比对和 `validation.txt` 生成；本节命令供手动操作、排查问题或只读诊断参考。

以下 PowerShell 示例从 [GitHub Release](https://github.com/REEEEEAAAAAL/lg-hub-lite/releases) 解压后的目录运行，图形程序与 CLI 位于同一目录。从源码运行时，在仓库根目录将下面的 `$cli` 改为构建目录中的 CLI 路径，例如 `'.\build\lghub-lite-cli.exe'`。`cmake --install` 会把 GUI、CLI 和向导一起安装到便携目录。直接运行 CLI 可查看参数及写入开关。默认构建启用写入，保存与恢复需要本机验证文件。使用 `-DLGH_ENABLE_DEVICE_WRITES=OFF` 可构建只读版。

### 采集并比对快照

先用 USB 数据线直连鼠标。`enumerate` 列出当前罗技 HID 厂商集合，选择输入、输出报告长度均至少为 20 字节的鼠标接口。集合序号以本次枚举为准，USB 直连的设备索引为 `255`。

```powershell
$cli = '.\lghub-lite-cli.exe'
$evidenceDir = Join-Path $env:LOCALAPPDATA ('LGHubLite\validation\' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force -Path $evidenceDir | Out-Null
& $cli enumerate
$collection = Read-Host '输入 USB 直连鼠标的集合序号'
$wired = Join-Path $evidenceDir 'wired.lghsnap'
& $cli diagnose $collection 255 $wired
& $cli inspect $wired
```

第二次采集时，带接收器的型号改用接收器，纯有线型号拔插 USB 后重新连接。保持同一只鼠标、同一固件和相同的板载设置。重新枚举当前接口。通过接收器连接时，设备索引是目标鼠标的实际配对槽位（`1`–`6`）。可先运行 `diagnose` 并省略输出路径，查看返回的设备名和连接方式。

```powershell
& $cli enumerate
$collection = Read-Host '输入重新枚举后的集合序号'
$deviceIndex = Read-Host '输入目标鼠标的设备索引（接收器 1–6，USB 直连 255）'
$secondName = if ($deviceIndex -eq '255') { 'wired-repeat.lghsnap' } else { 'wireless.lghsnap' }
$second = Join-Path $evidenceDir $secondName
& $cli diagnose $collection $deviceIndex $second
& $cli compare $wired $second
```

每次 `diagnose` 连续读取两次，板载数据一致时才保存。原始快照包含设备身份信息，请保存在本机，每次采集使用新路径。`compare` 核对设备身份、固件、能力和板载数据。比较失败时先检查鼠标或配置是否发生变化，再重新采集。遇到未知板载格式时，向导可保存一份稳定的 USB 诊断快照并结束。

### 核对实体按键与原生动作

下列命令沿用刚刚确认的集合和设备索引。`button-info` 查看按键报告能力，`observe-buttons` 在指定秒数内被动观察已有报告（1–60 秒）。`verify-buttons` 的 11 个实体按键提示按 G502 X LIGHTSPEED 布局编写，其他型号须按自己的布局核对。

```powershell
& $cli button-info $collection $deviceIndex
& $cli observe-buttons $collection $deviceIndex 60
& $cli verify-buttons $collection $deviceIndex (Join-Path $evidenceDir 'buttons.txt')
```

`verify-buttons` 在前台逐键提示，按 Enter 后只按下并松开指定按键。可输入 `1` 跳过、`2` 结束，续测时使用新日志路径，并在命令末尾追加旧日志路径。日志记录的是 `0x8110` 报告位，仍需对照实际板载绑定确认协议槽位。例如按实体键实际执行后退，且只有一个普通层槽位绑定了后退，才能按这个绑定确定槽位。多处绑定相同、没有事件或无法独立确认的按键，先跳过。

在两份快照旁创建 `validation.txt`，只填写实机核对的项目。先确认配置布局，包括 DPI 的小端编码、普通层绑定的起始偏移 32 和扇区末两字节的大端 CRC。G502 X LIGHTSPEED 已核对的备用层起始偏移为 96。完成后打开右上角「应用设置」，点「选择验证文件夹」并选择 `$evidenceDir` 指向的目录。

| 记录格式 | 填写依据 |
| --- | --- |
| `layout-confirmed` | 已核对板载布局及实体按键的对应关系。 |
| `button N` | 已确认协议槽位 `N` 对应的实体按键。槽位从 0 编号，原左键槽位 0 受保护。 |
| `action 类型 值 修饰符` | 已用设备或官方工具验证这组原生动作参数。各类型的取值见下表。 |
| `native-keyboard-confirmed` | 已用实体输入验证原生键码和修饰符的报告格式，可保存编码范围内的单键及组合键。其他动作仍须逐项验证。 |

### 离线草稿

补丁使用 ASCII 文本和十进制整数，支持空行和 `#` 注释。`sector` 必填，用 `inspect` 查找已启用的配置扇区。只写需要修改的字段。以下示例假定扇区 1 已启用，鼠标支持列出的 DPI 和回报率，槽位 1 是本次要修改的按键。实际使用时按自己的配置填写，将文件保存为验证目录中的 `change.txt`。

```text
sector 1
rate 500
dpi 800 1500 2000 3300 5000 3 3
button 1 key 6 3
```

`dpi` 后依次为五个档位的数值、默认档位索引和 Shift 档位索引。数值 0 表示禁用该档，索引从 0 开始，默认档位和受支持的 Shift 档位须指向已启用的档。设备没有 DPI Shift 时保留原 Shift 索引。示例的 `button` 行把协议槽位 1 映射为 Ctrl+Shift+C。

| 动作类型 | 值 | 修饰符 |
| --- | --- | --- |
| `mouse` | 鼠标按键 1–16 | 0 |
| `key` | 键盘 HID usage 4–164 | HID 修饰符位图 0–255 |
| `media` | 下一曲 181、上一曲 182、停止 183、播放/暂停 205、静音 226、音量加 233、音量减 234 | 0 |
| `special` | 1/2 左右滚动，3/4 提高或降低 DPI，5 循环 DPI，6 默认 DPI，7 DPI Shift，8/9 下一个或上一个配置，10 循环配置 | 0 |
| `disabled` | 0 | 0 |

```powershell
& $cli draft $wired (Join-Path $evidenceDir 'change.txt') (Join-Path $evidenceDir 'draft.lghsnap')
```

`draft` 只在本地应用补丁，列出目标字段与 CRC 的字节差异。普通保存保留其他绑定、备用层和未知字段。实机保存示例中的绑定还需要已验证的 `button 1`，以及 `action key 6 3` 或 `native-keyboard-confirmed`。

## 写入与恢复顺序

关闭 G HUB、Onboard Memory Manager（OMM）和 Logitech Gaming Software。使用启用写入的 CLI，以 `diagnose` 重新取得当前连接的原始快照作为操作基准，保存到新文件。下列为子命令的参数顺序，尖括号内填实际值，方括号内为可选项。

```text
save <集合序号> <设备索引> <最新原始快照> <补丁文件> <有线快照> <第二份快照> <验证文件> [--use-onboard] [--dpi-slot=0..4]
restore <集合序号> <设备索引> <最新原始快照> <原始备份> <目标配置扇区> <有线快照> <第二份快照> <验证文件> [--use-onboard]
```

1. 用 `draft` 核对补丁差异。`--use-onboard` 明确允许从主机模式切换到板载模式，鼠标已在板载模式时可省略。`--dpi-slot` 可指定一个已启用档位的索引。只切换到已有配置时，补丁中只需 `sector`。
2. 保存前，程序复读当前配置并将完整原始快照持久备份到 `%LOCALAPPDATA%\LGHubLite\backups`。备份读回后再次检查设备状态。配置和运行选择均无需更改时，会直接结束。
3. CLI 保存只修改目标配置扇区，逐字节读回一致才激活并核对运行状态。记下备份路径，以便恢复。
4. 退出后断电重连鼠标，无线连接另检查重插接收器后的设置。分别验证设备支持的连接方式，回报率应另做实测。
5. 如需还原，用新的当前快照及同一设备的原始备份执行 `restore`。恢复前同样备份当前数据。恢复范围仅限选定的已启用配置扇区，排除配置目录和宏存储区。允许当前目标扇区 CRC 损坏，仍须校验备份、设备身份、格式、目录和其他扇区。恢复后逐字节核对原始数据。

遇到断连、超时或结果待核实时，保留备份并重新读取，分别核对已写入的数据和当前运行状态。普通保存或恢复失败后不会自动重试写入或回滚。

## 原生动作验收

`acceptance` 是会临时写入的中文前台测试，专用于 **G502 X LIGHTSPEED**。运行前应已核对配置 1/2、上下音量键的协议槽位 9/10 和原始 DPI 布局，鼠标须处于板载模式。其他型号使用上面的通用验证步骤。

```text
acceptance <集合序号> <设备索引> <有线快照> <无线快照> <验证文件> <新日志路径> [起始项目序号] [结束项目序号]
```

默认运行第 1–27 项，可指定范围复测。按窗口提示操作，点击「应用本项」才会临时修改配置，进入下一项或关闭窗口时会先执行恢复。按键、DPI 和回报率结果写入本轮日志，需手动将已核对的项目记入 `validation.txt`。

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
