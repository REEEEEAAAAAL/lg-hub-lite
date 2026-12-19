#pragma once
#include "lgh/windows.hpp"
#include "lgh/editor.hpp"
#include "updates.hpp"
#include <windows.h>

namespace lgh::gui {
struct ConnectedDevice {
    HidCollection collection;
    std::uint8_t index;
    Snapshot snapshot;
    std::optional<BatteryStatus> battery{};
};
// 保留注册表中已保存的退出和托盘选项数值。
enum class CloseAction : DWORD { ask = 0, exit = 1, tray = 2, taskbar_and_tray = 3 };
inline constexpr std::wstring_view startup_argument = L"--startup";
struct Scan {
    std::vector<ConnectedDevice> devices;
    bool conflicting_tools = false;
    UiMessage note;
};
/** 工作线程独占的事务输入。base 来自编辑前读回，restore_from 非空时 patch 只提供目标扇区。 */
struct WriteRequest {
    ConnectedDevice base;
    Evidence evidence;
    Patch patch;
    std::optional<std::uint8_t> active_dpi;
    std::filesystem::path restore_from;
    bool allow_mode_switch;
};

/** 窗口只处理草稿和状态；后端在单次操作中拥有 HID 会话，并在返回结果前关闭它。 */
struct EditorBackend {
    virtual ~EditorBackend() = default;
    virtual Scan scan() = 0;
    /** 空快照表示运行选择未变化。仅在请求电量时，使用同一端点会话另行读取百分比。 */
    virtual std::optional<Snapshot> read_profile_change(const ConnectedDevice&, std::optional<BatteryStatus>* battery) = 0;
    virtual SaveResult write(const WriteRequest&) = 0;
    /**
     * 返回运行 DPI 读回值。只有恢复丢失回复的预览时可省略 expected；
     * 恢复返回空值表示运行状态已被外部更改，不再覆盖鼠标的当前选择。
     * 每次调用最多尝试一次 DPI 写入，丢失恢复应答时只允许重新读取并核实原值。
     */
    virtual std::optional<std::uint16_t> preview_dpi(const ConnectedDevice&, std::optional<std::uint16_t> expected,
                                                     std::uint16_t value, bool restoring) = 0;
    virtual Snapshot switch_runtime(const ConnectedDevice&, const Evidence&, std::uint16_t sector,
                                    std::optional<std::uint8_t> slot, bool allow_mode_switch) = 0;
    virtual SaveResult change_profile(const ConnectedDevice&, const Evidence&, std::uint16_t sector,
                                      std::optional<std::uint16_t> source) = 0;
    virtual Evidence load_evidence(const std::filesystem::path&) = 0;
    virtual std::filesystem::path evidence_location() = 0;
    /** 保存文件夹路径供当前 Windows 用户下次运行使用，原始证据仍保留在选定位置。 */
    virtual bool remember_evidence(const std::filesystem::path&) = 0;
    virtual Language language_preference() = 0;
    virtual bool remember_language(Language) = 0;
    virtual CloseAction close_preference() = 0;
    virtual bool remember_close(CloseAction) = 0;
    /** 空值表示当前用户的启动项无法读取。 */
    virtual std::optional<bool> startup_enabled() = 0;
    virtual bool set_startup(bool enabled) = 0;
    virtual UpdateSettings update_settings() = 0;
    virtual bool set_automatic_updates(bool enabled) = 0;
    virtual void remember_update_attempt(std::int64_t timestamp) = 0;
    virtual void remember_release(const std::wstring& tag) = 0;
    virtual bool writes_enabled() const = 0;
};

std::unique_ptr<EditorBackend> make_live_backend();
/** 启动窗口消息循环，或向当前桌面上已经运行的实例发出打开请求。 */
int run_editor(HINSTANCE, EditorBackend&, bool startup);
std::wstring widen(std::string_view text);
}
