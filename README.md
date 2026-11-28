<h1 align="center">LG Hub Lite</h1>

<p align="center"><a href="README.md"><strong>简体中文</strong></a> · <a href="README.en.md">English</a></p>

LG Hub Lite 是 Windows 10/11 x64 上的罗技 G502 系列鼠标板载配置工具。**默认构建只读**，可查看当前 DPI、回报率和生效配置。使用写入版并完成本机验收后，可以把设置直接保存到鼠标。

## 兼容型号

| 可识别的型号 | 连接方式 | 实机验证 |
| --- | --- | --- |
| **G502 X LIGHTSPEED** | USB 数据线、LIGHTSPEED 接收器 | 两种连接均已验证 |
| G502 Proteus Core、G502 Proteus Spectrum、G502 HERO、G502 X（有线版） | USB 数据线 | 待验证 |
| G502 LIGHTSPEED、G502 X PLUS、G502 X PLUS Millennium Falcon | USB 数据线、LIGHTSPEED 接收器 | 待验证 |

G502 HERO 包括使用相同设备 ID 的 SE、K/DA 等版本。G502 X LIGHTSPEED 已实测 DPI、原生按键映射、四档回报率、断电保持和备份恢复。[查看实机记录与回报率测量结果](docs/testing.md#g502-x-lightspeed-实机结果)

## 开始使用

1. **连接并读取。** 接上 USB 数据线或插入接收器，从解压后的便携目录运行 `LG Hub Lite.exe`，在「设备连接」中选择鼠标。无线鼠标休眠时，先唤醒再点「重新读取」。从源码运行见[构建与测试](#构建与测试)。
2. **启用保存。** 关闭 G HUB、Onboard Memory Manager（OMM）和 Logitech Gaming Software。在写入版中点「选取验收文件夹」，选择为这只鼠标准备的[本机验收材料](#写入与恢复)。只查看设置可跳过此步。
3. **编辑并保存。** 在「编辑配置」中选择目标配置，调整设置后点「保存到鼠标」。保存成功后，编辑的配置和所选 DPI 档位生效。鼠标处于主机模式时，程序会先请求确认切换到板载模式。

### 配置功能

- **DPI** 最多可设五档，可选择默认档，并在设备支持时设置 Shift 档。标尺上的实心点表示当前生效档，外圈表示选中档。「档号 · DPI」标签随数值升高，方便区分相邻档位。点击可试用，拖动或输入可调值。试用只改变运行 DPI，放弃草稿时恢复原值。
- **回报率**列出鼠标支持的频率和对应的报告间隔。修改后可对照配置中的已存值与草稿值，窗口顶部显示鼠标当前的运行值。
- **按键映射**支持鼠标动作、单键、带修饰键的快捷键、媒体键和切换 DPI 或配置等原生动作，也可禁用普通层按键。原左键（协议槽位 `0`）受保护。宏和灯效不在编辑范围内。
- **板载配置**可复制到空闲槽位，也可停用，至少保留一份。顶部显示生效配置，「编辑配置」选择草稿所属的配置。用**托盘菜单**切换已保存的配置或 DPI 档位时，窗口会保留现有草稿。鼠标悬停托盘图标可查看「当前电量」。点齿轮按钮可设置窗口关闭行为和登录自启。

## 写入与恢复

本机验收文件夹需要 `acceptance.txt` 和两份独立读取、比对一致的快照。两份快照必须来自同一只鼠标、同一固件和相同的板载配置。

| 设备类型 | 第一份快照 | 第二份快照 |
| --- | --- | --- |
| 带接收器的型号 | USB 直连，`wired.lghsnap` | 切换到接收器，`wireless.lghsnap` |
| 纯有线型号 | USB 直连，`wired.lghsnap` | 拔插鼠标后再次读取，`wired-repeat.lghsnap` |

程序会核对设备身份、固件和板载格式。`acceptance.txt` 记录已核对的实体按键布局，可保存的按键槽位和动作以实测记录为准。快照和备份含设备标识及原始配置，请留在本机。[制作快照与填写验收记录](docs/testing.md#只读诊断与本机验收)

持久写入前，程序会重新读取设备，将完整配置快照备份到 `%LOCALAPPDATA%\LGHubLite\backups` 并读回校验。备份失败、检测到软件冲突或外部配置变化时会阻止写入。保存后先逐字节读回，再激活配置并核对运行 DPI 和回报率。

若连接中断或提示「状态待核实」，先点「重新读取」。程序不会自动重写或回滚。需要还原时，点「恢复备份」，选择同一只鼠标的原始备份，确认要恢复的已启用配置。[保存与恢复的核验步骤](docs/testing.md#写入与恢复顺序)

## 构建与测试

需要 CMake 3.21+ 和支持 C++20 的 64 位工具链。以下命令从仓库根目录的 PowerShell 运行，使用 MinGW-w64（GCC 10+）。

```powershell
$buildDir = 'build-readonly'
cmake -S . -B $buildDir -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DLGH_ENABLE_DEVICE_WRITES=OFF
cmake --build $buildDir --parallel 4
ctest --test-dir $buildDir --output-on-failure
```

构建目录中有 `LG Hub Lite.exe` 和诊断工具 `lghub-lite-cli.exe`。完成本机验收后，如需构建写入版，将 `$buildDir` 改为 `build-write`，将 `LGH_ENABLE_DEVICE_WRITES` 设为 `ON`。写入版仍会检查验收材料。[CLI 用法与离线草稿示例](docs/testing.md)

以下命令将图形程序、中英文 README、验证指南和许可文件整理到便携目录。诊断工具保留在构建目录中。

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

可执行文件位于 `build-msvc/Release/`。打包时将上文的 `$buildDir` 设为 `build-msvc`，并为 `cmake --install` 指定 `--config Release`。

</details>

协议来源、图片署名和运行库许可见[第三方声明](THIRD_PARTY_NOTICES.md)。
