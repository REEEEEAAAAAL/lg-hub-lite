# LG Hub Lite

面向 Windows 10/11 x64、G502 X LIGHTSPEED 的原生 C++20 工程。
当前包含只读诊断、原始配置快照及配置补丁模型；界面与托盘属于后续阶段。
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
