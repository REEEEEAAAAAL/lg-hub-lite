# LG Hub Lite

面向 Windows 10/11 x64、G502 X LIGHTSPEED 的原生 C++20 工程。
当前包含只读诊断、配置补丁、备份、保存与恢复服务、命令行及中文实机验收窗口；配置界面与托盘属于阶段三。
已完成有线/无线读取、11 个实体按键核对，以及 DPI、回报率、媒体键映射的实机保存、断电保持和备份恢复。
默认构建关闭实机写入；实际可保存的槽位和动作由本机验收记录决定。
不包含宏、灯效、输入模拟、全局监听、网络服务或后台轮询。

## 构建与测试

需要支持 C++20 的 64 位工具链（GCC 10+ 或现代 MSVC）及 CMake 3.21+。
当前开发机验证工具链为 MinGW-w64 GCC 16.2.0。

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
ctest --test-dir build --output-on-failure
```

MSVC 构建使用 `cmake -S . -B build-msvc -A x64`，随后
`cmake --build build-msvc --config Release` 和
`ctest --test-dir build-msvc -C Release --output-on-failure`。
MSVC 路径尚未在本机验证。两种工具链均配置为静态 C++ 运行库。
若 PATH 中有多个编译器，可增加 `-DCMAKE_CXX_COMPILER=D:/MinGW/bin/g++.exe`。

## 只读诊断

```powershell
.\build\lghub-lite.exe enumerate
.\build\lghub-lite.exe diagnose 1 1 docs/internal/wireless.lghsnap
.\build\lghub-lite.exe diagnose <集合序号> 255 docs/internal/wired.lghsnap
.\build\lghub-lite.exe inspect docs/internal/wireless.lghsnap
```

集合序号由本次 `enumerate` 输出确定，选择支持 20 字节输入/输出的厂商集合。
接收器设备索引为 1–6，直接 USB 连接使用 255；不能把接收器本身当作鼠标。
`diagnose` 连续读取两次，存储一致才生成快照；默认不覆盖已有文件。
不切换板载模式，不设置 DPI/回报率，不激活或写入任何配置。
未知格式和 CRC 错误会保留原始数据并提示只读。

快照包含设备唯一标识和原始配置，应保存在本地，不上传公共仓库。
`docs/internal/`、构建产物和快照文件已被 Git 忽略。
协议来源和许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

物理按键核对可使用以下只读诊断：

```powershell
.\build\lghub-lite.exe button-info <集合> <设备索引>
.\build\lghub-lite.exe observe-buttons <集合> <设备索引> 60
.\build\lghub-lite.exe verify-buttons <集合> <设备索引> docs/internal/new-button-log.txt
```

后者最多被动接收 60 秒，显示设备已有的 `0x8110` 按键位图和相对时间。
不启动/停止设备 spy，不切换模式，不修改主机映射；没有事件时明确保留未验证状态。
原始 spy 位索引与板载绑定槽位之间的关系仍须核对，不按其他型号的位图命名。
正常按键功能在观察期间保持，滚轮旋转不作为该位图中的按键。
`verify-buttons` 在交互终端用中文逐个提示物理按键：每步按 Enter 后清除本句柄旧队列，
等待一个单独按下并释放的事件；多键、未释放换键或重复位不会被记为成功。
没有事件可重试或跳过，所有结果写入指定的新日志；不会自动生成板载槽位验收文件。
输入 `1` 回车跳过，`2` 回车结束；可在命令末尾追加此前日志的路径，保留已完成项并继续。

## 本地草稿

补丁文件为 ASCII 文本，数值均使用十进制，空行和 `#` 注释可用。
只填写需要修改的字段；`sector` 必填。所有槽位从 0 起始。

```text
sector 1
rate 500
dpi 800 1500 2000 3300 5000 3 3
button 1 key 6 3
```

`dpi` 后依次为五个档位、默认档位索引、Shift 档位索引，0 表示禁用档位。
示例键盘绑定为 HID usage 6、修饰符位图 3（Ctrl+Shift+C）。
`button <槽位> <动作类型> <值> <修饰符>` 支持以下原生动作：

| 动作类型 | 值 | 修饰符 |
| --- | --- | --- |
| mouse | 1–16 的鼠标按键 | 0 |
| key | 4–164 的键盘 HID usage | 0–255 的 HID 修饰符位图 |
| media | 已列入编码器允许范围的媒体 HID usage | 0 |
| special | 1/2 左右倾斜；3/4 DPI 上下；5 DPI 循环；6 默认 DPI；7 DPI Shift；8/9 配置上下；10 配置循环 | 0 |
| disabled | 0 | 0 |

这些是编码器可表示的范围；实机保存还要求该槽位和对应动作能力已有验证记录。
协议槽位 0 默认保护，不提供修改。其余槽位不能直接当作鼠标外壳编号。
快捷键只使用原生单次绑定，不存在宏序列转换。

```powershell
.\build\lghub-lite.exe draft docs/internal/wireless.lghsnap docs/internal/change.txt docs/internal/draft.lghsnap
```

该命令打印变化字节（含 CRC）并生成本地草稿，不打开 HID 设备。
未指定的按键、备用层、名称、灯效、已有引用和未知字节保持原样。

## 保存与恢复

实机写入须先完成有线、无线稳定捕获，并运行：

```powershell
.\build\lghub-lite.exe compare docs/internal/wired.lghsnap docs/internal/wireless.lghsnap
```

两份捕获应来自同一设备、固件和相同配置。
固件比较仅允许活动主固件的连接 PID 在该型号的已知 PID 之间变化，其他版本字节仍严格比较。
还需逐个核对物理按键槽位，用设备或官方工具确认所需原生动作可用，
并在本地验收文件记录已确认的槽位和具体动作。
验收文件语法为 `layout-confirmed`、`button <槽位>`、`action <类型> <值> <修饰符>`。
验收文件由实际核对结果填写，程序不自动生成确认记录。
例如编辑 `button 1 key 6 3` 需要 `button 1`，以及 `action key 6 3` 或已验证的原生键盘格式。
原生键码及修饰符报告格式经过实体输入验证后，可用 `native-keyboard-confirmed` 授权编码器范围内的单键及快捷键。
该记录只覆盖键盘绑定；鼠标、媒体、DPI/配置动作和禁用仍按具体动作验收。

完成上述门槛后，才使用 `-DLGH_ENABLE_DEVICE_WRITES=ON` 重新配置并构建。
该选项不会取消运行时的双连接、设备身份、格式、布局和动作检查。

```powershell
.\build\lghub-lite.exe save <集合> <设备索引> <最新原始快照> <补丁文件> <有线快照> <无线快照> <验收文件> --use-onboard
.\build\lghub-lite.exe restore <集合> <设备索引> <最新原始快照> <原始备份> <目标扇区> <有线快照> <无线快照> <验收文件> --use-onboard
```

`--use-onboard` 明确同意切换至鼠标内置配置；原本就在板载模式时可省略。
保存可追加 `--dpi-slot=0`–`--dpi-slot=4` 选择当前档位；仅选择已有配置时使用只含 `sector` 的补丁。
高回报率可能增加系统处理输入的开销，程序不会自行调低当前设置。

每次保存先重新读取并比较快照，将完整原始捕获持久备份到
`%LOCALAPPDATA%\LGHubLite\backups`，刷新到磁盘并重新打开校验；随后再次检查一致性。
备份失败、G HUB/OMM 冲突或外部修改会阻止写入。
只有目标配置扇区按块写入并提交，完整读回一致后才激活，并验证运行 DPI/回报率。
无差异且不需要激活时不备份、不写入。

写入或激活失败会区分原数据保持、已持久化但激活待核实、状态待核实。
超时后关闭旧会话，重新枚举和读取，不自动重复写入或自动恢复。
使用 `diagnose` 获取新快照后，可显式恢复已校验的原始备份；
恢复允许目标扇区因部分写入而 CRC 损坏，但仍检查身份、格式、目录、其他扇区及备份 CRC。
恢复前同样备份当前字节，不重建配置目录，不触碰宏存储区。

无线鼠标休眠或刚重连时，接收器可能暂时返回“目标鼠标不可用”或查询超时。
移动鼠标唤醒、等待链路就绪后重新读取；失败的会话会关闭，程序不自动重发写入。
Windows 传输同时接收同一物理接口的短/长 HID++ 集合，避免漏掉短错误报告，
每次发送前准备接收，退出前取消并等候 I/O 完成。

## 中文实机验收

启用写入的构建另提供有限的实机测试入口：

```powershell
.\build-hardware\lghub-lite.exe acceptance <集合> <设备索引> <有线快照> <无线快照> <验收文件> <新日志路径> [起始项目序号] [结束项目序号]
```

此计划针对已核对的配置 1/2、音量键槽位 9/10 及原始 DPI 布局，运行前应核实布局。
设备必须已处于板载模式；每项点击“应用本项”才临时写入，下一项前恢复原始配置，关闭时也先恢复。
单键、快捷键、鼠标和媒体输出在前台按所选物理 USB 设备过滤；只记录测试结果，不记录输入文本。
回报率项连续观测五秒 Windows Raw Input 事件频率，允许与目标值有 20% 偏差；它是输入事件采样结果。
窗口不在后台采集；测试不通过时保留失败状态和备份，不自动扩充动作验收记录。
项目范围可用于复核或续测，日志只统计本轮范围；DPI 单次转换首次失败后，补按到目标也不会计为通过。
五档循环回归逐步核对实际按下、释放及 DPI 读数。此项临时开启设备按键报告，恢复后关闭报告。
默认运行 1–27 项。可单独选择第 28 项统计 F24 按下和释放，或选择第 29 项复测上方音量键的循环动作。
该入口为候选原生动作提供显式试验路径，保留普通保存的备份、一致性检查和完整读回保障。

## 验证范围

CTest 包含协议匹配、错误与超时、取消/断连、255 字节末块处理、CRC、
DPI/回报率/绑定编解码、字节保留、备份和保存/恢复失败注入测试。
合成测试样本使用实机确认的描述符和字段偏移，不包含原始设备 ID 或私人配置。
本机有线和无线均通过原生按键动作、DPI 设置和四档回报率的实机验证，以及断电、重插接收器和备份恢复检查。
全部 6 个配置扇区已核对至原始备份。频率实测及按键异常记录见 [实机验证](docs/testing.md)。
