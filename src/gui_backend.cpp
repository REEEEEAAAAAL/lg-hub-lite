#include "gui_backend.hpp"
#include <algorithm>

namespace lgh::gui {
namespace {
constexpr auto registry_key = L"Software\\LGHubLite";
constexpr auto evidence_value = L"EvidenceFolder";
constexpr auto close_value = L"CloseAction";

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
            // 接收器 PID 只能定位 HID++ 接口，目标身份仍由鼠标本身报告。
            if ((collection.pid != 0xc547 && collection.pid != 0xc098) ||
                collection.input_size < 20 || collection.output_size < 20) continue;
            found_interface = true;
            const bool wired = collection.pid == 0xc098;
            for (unsigned i = wired ? 255u : 1u; i <= (wired ? 255u : 6u); ++i) {
                auto index = static_cast<std::uint8_t>(i);
                try {
                    HidDevice device(collection, index);
                    auto snapshot = device.read_supported();
                    const auto duplicate = std::any_of(result.devices.begin(), result.devices.end(), [&](const auto& other) {
                        return other.snapshot.connection == snapshot.connection &&
                               same_device(other.snapshot.identity, snapshot.identity);
                    });
                    if (!duplicate) {
                        std::optional<BatteryStatus> battery;
                        // 电量查询是可选能力，失败时仍保留已验证的配置快照。
                        try { battery = device.read_battery(); } catch (const Error&) {}
                        result.devices.push_back({collection, index, std::move(snapshot), battery});
                    }
                } catch (const Error& e) {
                    // 其他配对槽位可为空或连接不同型号，继续寻找可用的目标鼠标。
                    if (error.empty() && e.code != Errc::unsupported) error = widen(e.what());
                }
            }
        }
        if (result.devices.empty()) {
            result.note = found_interface ? L"鼠标暂不可用。移动鼠标唤醒，或接好 USB 数据线，再重新读取。"
                                          : L"未找到 G502 X LIGHTSPEED。插入接收器或连接 USB 数据线后重新读取。";
            if (!error.empty()) result.note += L" " + error;
        }
        result.conflicting_tools = conflicting_tools_running();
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

    void preview_dpi(const ConnectedDevice& base, std::uint16_t expected, std::uint16_t value,
                     std::optional<std::uint16_t> alternate) override {
        HidDevice device(base.collection, base.index);
        try {
            device.set_runtime_dpi(base.snapshot, expected, value, alternate);
        } catch (const Error& e) {
            // 仅恢复原值时可安全重试。新会话会先读回，首次恢复已生效时无需再发设置命令。
            if (value != base.snapshot.current_dpi ||
                (e.code != Errc::io && e.code != Errc::disconnected && e.code != Errc::timeout && e.code != Errc::protocol)) throw;
            device.reconnect();
            device.set_runtime_dpi(base.snapshot, expected, value, alternate);
        }
    }

    /** 目录中的两份诊断快照及动作验收文件作为同一组证据验证。 */
    Evidence load_evidence(const std::filesystem::path& path) override {
        return read_evidence(path / L"wired.lghsnap", path / L"wireless.lghsnap", path / L"acceptance.txt");
    }
    /** 读取上次选择的本机目录。路径不可用时界面仍能打开并重新选取证据。 */
    std::filesystem::path evidence_location() override {
        DWORD size = 0;
        if (RegGetValueW(HKEY_CURRENT_USER, registry_key, evidence_value, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS ||
            size < sizeof(wchar_t) || size > 65536) return {};
        std::wstring path(size / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, registry_key, evidence_value, RRF_RT_REG_SZ, nullptr, path.data(), &size) != ERROR_SUCCESS) return {};
        path.resize(wcslen(path.c_str()));
        return path;
    }
    /** 只记录当前用户选择的本机路径。写入失败时该路径仍可用于本次运行。 */
    bool remember_evidence(const std::filesystem::path& path) override {
        const auto bytes = static_cast<DWORD>((path.native().size() + 1) * sizeof(wchar_t));
        return RegSetKeyValueW(HKEY_CURRENT_USER, registry_key, evidence_value, REG_SZ, path.c_str(), bytes) == ERROR_SUCCESS;
    }
    CloseAction close_preference() override {
        DWORD value = 0, size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, registry_key, close_value, RRF_RT_REG_DWORD,
                         nullptr, &value, &size) != ERROR_SUCCESS) return CloseAction::ask;
        const auto action = static_cast<CloseAction>(value);
        return action == CloseAction::exit || action == CloseAction::tray ? action : CloseAction::ask;
    }
    bool remember_close(CloseAction action) override {
        const auto value = static_cast<DWORD>(action);
        return RegSetKeyValueW(HKEY_CURRENT_USER, registry_key, close_value, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
    }
    bool writes_enabled() const override { return live_writes_enabled(); }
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
