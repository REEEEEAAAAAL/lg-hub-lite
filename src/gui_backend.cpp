#include "gui_backend.hpp"
#include "gui_strings.hpp"
#include "language_preference.hpp"
#include <algorithm>
#include <system_error>

namespace lgh::gui {
namespace {
constexpr auto evidence_value = L"EvidenceFolder";
constexpr auto close_value = L"CloseAction";
constexpr auto run_key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto startup_value = L"LG Hub Lite";

/** 电量是可选能力；休眠或不支持电量查询时，配置读取结果仍可使用。 */
std::optional<BatteryStatus> optional_battery(HidDevice& device) {
    try { return device.read_battery(); } catch (const Error&) { return {}; }
}

class LiveBackend final : public EditorBackend {
public:
    /**
     * 只在显式读取和恢复窗口时探测端点。USB PID 用来缩小候选范围，型号以实际 HID++ 响应为准。
     * 无线接收器可以有多个配对槽位，空槽或其他型号不妨碍后续发现。每次探测结束关闭会话，
     * 返回设备快照和当前写入冲突信息，界面不持有任何打开的 HID 句柄。
     */
    Scan scan() override {
        Scan result;
        bool found_interface = false;
        std::wstring error;
        for (const auto& collection : enumerate_hid()) {
            const auto connection = mouse_usb_connection(collection.vid, collection.pid);
            if (!connection || collection.input_size < 20 || collection.output_size < 20) continue;
            found_interface = true;
            const bool wired = *connection == Connection::wired;
            for (unsigned i = wired ? 255u : 1u; i <= (wired ? 255u : 6u); ++i) {
                auto index = static_cast<std::uint8_t>(i);
                try {
                    HidDevice device(collection, index);
                    auto snapshot = device.read();
                    const auto duplicate = std::any_of(result.devices.begin(), result.devices.end(), [&](const auto& other) {
                        return other.snapshot.connection == snapshot.connection &&
                               same_device(other.snapshot.identity, snapshot.identity);
                    });
                    if (!duplicate) {
                        result.devices.push_back({collection, index, std::move(snapshot), optional_battery(device)});
                    }
                } catch (const Error& e) {
                    // 其他配对槽位可为空或连接不同型号，继续寻找可用的目标鼠标。
                    if (error.empty() && e.code != Errc::unsupported) error = widen(e.what());
                }
            }
        }
        if (result.devices.empty()) {
            result.note = found_interface ? ui::wakeMouse
                                          : ui::connectMouse;
            if (!error.empty()) result.note = result.note + L" " + error;
        }
        result.conflicting_tools = conflicting_tools_running();
        return result;
    }

    std::optional<Snapshot> read_profile_change(const ConnectedDevice& prior, std::optional<BatteryStatus>* battery) override {
        HidDevice device(prior.collection, prior.index);
        auto result = device.read_profile_change(prior.snapshot);
        if (battery) *battery = optional_battery(device);
        return result;
    }

    /** 每次事务重新打开选定端点，交由配置服务复查设备、落盘备份并验证结果。 */
    SaveResult write(const WriteRequest& request) override {
        require(writes_enabled(), "This build disables device writes", Errc::unsupported);
        HidDevice device(request.base.collection, request.base.index);
        FileBackups backups(backup_directory());
        ConfigService service(device, backups);
        if (!request.restore_from.empty())
            return service.restore(request.base.snapshot, read_snapshot(request.restore_from), request.evidence,
                                   request.patch.sector, request.allow_mode_switch);
        return service.save(request.base.snapshot, request.patch, request.evidence,
                            request.allow_mode_switch, request.active_dpi);
    }

    std::optional<std::uint16_t> preview_dpi(const ConnectedDevice& base, std::optional<std::uint16_t> expected,
                                             std::uint16_t value, bool restoring) override {
        bool submitted = false;
        try {
            HidDevice device(base.collection, base.index);
            try {
                return device.set_runtime_dpi(base.snapshot, expected, value, restoring, &submitted);
            } catch (const Error& e) {
                if (!restoring ||
                    (e.code != Errc::io && e.code != Errc::disconnected && e.code != Errc::timeout && e.code != Errc::protocol)) throw;
                device.reconnect();
                if (!submitted) return device.set_runtime_dpi(base.snapshot, expected, value, true, &submitted);
                // 恢复可能已生效，固件还可能把目标取整。只读核实，无法精确确认时保留原错误。
                const auto actual = device.read();
                if (!same_save_baseline(base.snapshot, actual) || actual.current_dpi != value) throw;
                return value;
            }
        } catch (const Error& e) {
            if (!restoring || submitted ||
                (e.code != Errc::disconnected && e.code != Errc::io && e.code != Errc::timeout)) throw;
            // 拔掉接收器或数据线后，只有同一只鼠标的另一连接可以继续恢复预览。
            const auto candidates = scan();
            const auto replacement = std::find_if(candidates.devices.begin(), candidates.devices.end(), [&](const auto& other) {
                return (other.collection.path != base.collection.path || other.index != base.index) &&
                       same_device(base.snapshot.identity, other.snapshot.identity);
            });
            if (replacement == candidates.devices.end()) throw;
            if (!same_save_baseline(base.snapshot, replacement->snapshot)) return {};
            HidDevice device(replacement->collection, replacement->index);
            return device.set_runtime_dpi(base.snapshot, expected, value, true);
        }
    }

    Snapshot switch_runtime(const ConnectedDevice& base, const Evidence& evidence, std::uint16_t sector,
                            std::optional<std::uint8_t> slot, bool allow_mode_switch) override {
        require(writes_enabled(), "This build disables device writes", Errc::unsupported);
        HidDevice device(base.collection, base.index);
        return switch_onboard_runtime(device, base.snapshot, evidence, sector, slot, allow_mode_switch);
    }

    SaveResult change_profile(const ConnectedDevice& base, const Evidence& evidence, std::uint16_t sector,
                              std::optional<std::uint16_t> source) override {
        require(writes_enabled(), "This build disables device writes", Errc::unsupported);
        HidDevice device(base.collection, base.index);
        FileBackups backups(backup_directory());
        return ConfigService(device, backups).change_profile(base.snapshot, evidence, sector, source);
    }

    /** 按第一份快照的型号加载另一连接或独立重复捕获。优先读取新版 validation.txt，并兼容旧版 acceptance.txt。 */
    Evidence load_evidence(const std::filesystem::path& path) override {
        std::error_code ec;
        const auto validation = path / L"validation.txt";
        const auto legacy = path / L"acceptance.txt";
        const bool has_validation = std::filesystem::exists(validation, ec);
        const bool has_legacy = !has_validation && std::filesystem::exists(legacy, ec);
        const auto wired = path / L"wired.lghsnap";
        const auto first = std::filesystem::exists(wired, ec) ? wired : path / L"wireless.lghsnap";
        return read_evidence(first, {}, has_legacy ? legacy : validation);
    }
    /** 读取上次选择的本机目录。路径不可用时界面仍能打开并重新选取证据。 */
    std::filesystem::path evidence_location() override {
        DWORD size = 0;
        if (RegGetValueW(HKEY_CURRENT_USER, app_settings_key, evidence_value, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
            size < sizeof(wchar_t) || size > 65536) return {};
        std::wstring path(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, app_settings_key, evidence_value, RRF_RT_REG_SZ, nullptr, path.data(), &size) != ERROR_SUCCESS) return {};
        path.resize(wcslen(path.c_str()));
        return path;
    }
    /** 只记录当前用户选择的本机路径。写入失败时该路径仍可用于本次运行。 */
    bool remember_evidence(const std::filesystem::path& path) override {
        const auto bytes = static_cast<DWORD>((path.native().size() + 1) * sizeof(wchar_t));
        return RegSetKeyValueW(HKEY_CURRENT_USER, app_settings_key, evidence_value, REG_SZ, path.c_str(), bytes) == ERROR_SUCCESS;
    }
    Language language_preference() override { return preferred_language(); }
    bool remember_language(Language language) override { return save_language_preference(language); }
    CloseAction close_preference() override {
        DWORD value = 0, size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, app_settings_key, close_value, RRF_RT_REG_DWORD,
                         nullptr, &value, &size) != ERROR_SUCCESS) return CloseAction::ask;
        const auto action = static_cast<CloseAction>(value);
        return action == CloseAction::exit || action == CloseAction::tray || action == CloseAction::taskbar_and_tray ?
            action : CloseAction::ask;
    }
    bool remember_close(CloseAction action) override {
        const auto value = static_cast<DWORD>(action);
        return RegSetKeyValueW(HKEY_CURRENT_USER, app_settings_key, close_value, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
    }
    std::optional<bool> startup_enabled() override {
        DWORD size = 0;
        const auto status = RegGetValueW(HKEY_CURRENT_USER, run_key, startup_value, RRF_RT_REG_SZ,
                                         nullptr, nullptr, &size);
        if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) return false;
        if (status != ERROR_SUCCESS) return {};
        return size > sizeof(wchar_t);
    }

    /** 为当前用户注册当前便携 EXE 的绝对路径。Run 值使用带引号的命令行，最长 260 个字符。 */
    bool set_startup(bool enabled) override {
        if (!enabled) {
            const auto status = RegDeleteKeyValueW(HKEY_CURRENT_USER, run_key, startup_value);
            return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
        }

        wchar_t executable[MAX_PATH]{};
        const auto length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
        if (!length || length >= std::size(executable)) return false;
        std::wstring command = L"\"" + std::wstring(executable, length) + L"\" ";
        command += startup_argument;
        if (command.size() > MAX_PATH) return false;
        const auto bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
        return RegSetKeyValueW(HKEY_CURRENT_USER, run_key, startup_value, REG_SZ,
                               command.c_str(), bytes) == ERROR_SUCCESS;
    }

    bool writes_enabled() const override { return live_writes_enabled(); }

    UpdateSettings update_settings() override {
        UpdateSettings settings;
        DWORD enabled = 1, bytes = sizeof(enabled);
        const auto status = RegGetValueW(HKEY_CURRENT_USER, app_settings_key, L"AutomaticUpdateChecks",
                                         RRF_RT_REG_DWORD, nullptr, &enabled, &bytes);
        settings.automatic = status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND ||
                             (status == ERROR_SUCCESS && enabled != 0);
        bytes = sizeof(settings.last_attempt);
        RegGetValueW(HKEY_CURRENT_USER, app_settings_key, L"LastUpdateAttempt", RRF_RT_REG_QWORD | RRF_ZEROONFAILURE,
                     nullptr, &settings.last_attempt, &bytes);
        wchar_t tag[64]{};
        bytes = sizeof(tag);
        if (RegGetValueW(HKEY_CURRENT_USER, app_settings_key, L"LatestReleaseTag", RRF_RT_REG_SZ,
                         nullptr, tag, &bytes) == ERROR_SUCCESS) settings.latest_tag = tag;
        return settings;
    }
    bool set_automatic_updates(bool enabled) override {
        const DWORD value = enabled;
        return RegSetKeyValueW(HKEY_CURRENT_USER, app_settings_key, L"AutomaticUpdateChecks",
                               REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
    }
    // 缓存仅用于跨启动限频和保留新版提示；当前会话始终使用内存中的检查结果。
    void remember_update_attempt(std::int64_t timestamp) override {
        RegSetKeyValueW(HKEY_CURRENT_USER, app_settings_key, L"LastUpdateAttempt", REG_QWORD, &timestamp, sizeof(timestamp));
    }
    void remember_release(const std::wstring& tag) override {
        const auto bytes = static_cast<DWORD>((tag.size() + 1) * sizeof(wchar_t));
        RegSetKeyValueW(HKEY_CURRENT_USER, app_settings_key, L"LatestReleaseTag", REG_SZ, tag.c_str(), bytes);
    }
};
}

std::wstring widen(std::string_view text) {
    if (text.empty()) return {};
    const auto size = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), count);
    return result;
}

std::unique_ptr<EditorBackend> make_live_backend() { return std::make_unique<LiveBackend>(); }
}
