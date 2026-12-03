#include "lgh/windows.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cwctype>
#include <functional>
#include <thread>

namespace lgh {
namespace {
/** HID++ 功能索引由会话发现；设备标识按实际设备和固件核对。 */
Bytes identity_descriptor(Protocol& p, std::uint8_t info) {
    require(info, "Device identity feature unavailable", Errc::unsupported);
    auto ids = p.call(info, 0);
    require(ids.size() >= 13 && ids[0] > 0 && ids[0] <= 16, "Incomplete device identity", Errc::protocol);
    return ids;
}
Identity read_identity(Protocol& p, std::uint8_t info, std::string name) {
    const auto ids = identity_descriptor(p, info);
    Identity identity{std::move(name), {}, {}, {}};
    identity.unit_id.assign(ids.begin() + 1, ids.begin() + 5);
    identity.model_id.assign(ids.begin() + 7, ids.begin() + 13);
    for (std::uint8_t i = 0; i < ids[0]; ++i) {
        auto fw = p.call(info, 1, std::array<std::uint8_t, 1>{i});
        require(fw.size() == 16, "Short firmware response", Errc::protocol);
        identity.firmware.insert(identity.firmware.end(), fw.begin(), fw.end());
    }
    return identity;
}

/** 0x8100 返回大端扇区号。界面只跟踪用户区，ROM 选择和主机模式没有可编辑的生效槽位。 */
std::pair<std::uint8_t, std::uint8_t> read_onboard_selection(Protocol& p, std::uint8_t onboard, std::uint8_t mode) {
    if (mode != 1) return {0, 0};
    const auto sector = be16(p.call(onboard, 4), 0);
    if (!sector || sector > 16) return {0, 0};
    return {static_cast<std::uint8_t>(sector), p.call(onboard, 11).at(0)};
}
}
HidDevice::HidDevice(HidCollection collection, std::uint8_t index)
    : collection_(std::move(collection)), index_(index) {
    // 同一设备的诊断和保存也不能跨进程交错，避免互相消费 HID++ 响应。
    auto name = L"Local\\LGHubLite.HID." + std::to_wstring(std::hash<std::wstring>{}(collection_.path)) + L"." + std::to_wstring(index_);
    auto mutex = CreateMutexW(nullptr, FALSE, name.c_str());
    require(mutex != nullptr, "Cannot create HID session lock", Errc::io);
    auto acquired = WaitForSingleObject(mutex, 0);
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) {
        CloseHandle(mutex);
        throw Error(Errc::conflict, "Another LG Hub Lite session is using this device");
    }
    session_lock_ = std::shared_ptr<void>(mutex, [](void* handle) { ReleaseMutex(handle); CloseHandle(handle); });
    reconnect();
}
bool live_writes_enabled() { return LGH_ENABLE_DEVICE_WRITES != 0; }
ButtonInfo HidDevice::button_info() {
    require(protocol_!=nullptr,"HID session is closed; reconnect first",Errc::disconnected);
    return read_button_info(*protocol_);
}
const MouseModel* HidDevice::button_model() {
    require(protocol_ != nullptr, "HID session is closed; reconnect first", Errc::disconnected);
    auto feature = protocol_->feature(3);
    if (!feature) return nullptr;
    const auto ids = identity_descriptor(*protocol_, feature);
    Identity id;
    id.model_id.assign(ids.begin() + 7, ids.begin() + 13);
    return mouse_model(id);
}
void HidDevice::set_button_reports(std::uint8_t feature,bool enabled) {
    require(LGH_ENABLE_DEVICE_WRITES,"Live diagnostics disabled",Errc::unsupported);
    require(protocol_!=nullptr,"HID session is closed; reconnect first",Errc::disconnected);
    require(feature && protocol_->feature(0x8110)==feature,"Button reporting feature changed",Errc::unsupported);
    protocol_->call(feature,enabled ? 1 : 2);
}
std::optional<unsigned> HidDevice::observe_button(const ButtonInfo& info, unsigned seconds,
                                                  const std::function<void()>& ready, const std::atomic_bool& cancel) {
    require(protocol_ != nullptr, "HID session is closed; reconnect first", Errc::disconnected);
    return protocol_->observe_button(info, seconds, live_writes_enabled(), ready, cancel);
}
void HidDevice::reconnect() {
    protocol_.reset(); transport_.reset(); onboard_ = 0;
    // 使用重新枚举得到的集合；设备身份在 read() 中再次核对，而非相信旧路径。
    auto collections = enumerate_hid();
    auto found = std::find_if(collections.begin(), collections.end(), [&](const auto& c) { return c.path == collection_.path; });
    require(found != collections.end(), "Device disconnected; enumerate again", Errc::disconnected);
    collection_ = *found;
    transport_ = open_hid(collection_);
    protocol_ = std::make_unique<Protocol>(*transport_, index_);
}
Bytes HidDevice::read_sector(std::uint16_t sector, std::uint16_t size) {
    return read_memory_sector(*protocol_, onboard_, sector, size);
}
Snapshot HidDevice::read() { return read_snapshot_impl(true); }
Snapshot HidDevice::read_diagnostic() { return read_snapshot_impl(false); }

std::optional<Snapshot> HidDevice::read_profile_change(const Snapshot& previous) {
    require(protocol_ != nullptr, "HID session is closed; reconnect first", Errc::disconnected);
    auto& p = *protocol_;
    const auto onboard = p.feature(0x8100);
    require(onboard, "Onboard profile feature unavailable", Errc::unsupported);
    const auto mode = p.call(onboard, 2).at(0);
    if (mode != 1 && mode == previous.mode) return {};
    const auto [active_sector, dpi_index] = read_onboard_selection(p, onboard, mode);
    if (mode == previous.mode && active_sector == previous.active_sector && dpi_index == previous.dpi_index) return {};

    if (mode == 1 && active_sector) {
        std::vector<std::uint16_t> cached;
        try { cached = enabled_profiles(previous); }
        catch (const Error&) { /* 目录无法解析时，完整读回保留只读诊断信息。 */ }
        if (std::find(cached.begin(), cached.end(), active_sector) == cached.end()) {
            auto snapshot = read();
            require(same_device(previous.identity, snapshot.identity), "Device changed during profile read", Errc::conflict);
            return snapshot;
        }
    }
    require(same_device(previous.identity, read_identity(p, p.feature(3), previous.identity.name)),
            "Device changed during profile read", Errc::conflict);
    auto snapshot = previous;
    snapshot.mode = mode;
    snapshot.active_sector = active_sector;
    snapshot.dpi_index = dpi_index;
    const auto dpi = p.feature(0x2201);
    snapshot.current_dpi = dpi ? be16(p.call(dpi, 2, std::array<std::uint8_t, 1>{0}), 1) : 0;
    const auto rate = p.feature(0x8060);
    snapshot.rate_ms = rate ? p.call(rate, 1).at(0) : 0;
    return snapshot;
}

/** 0x1004 的能力位 1 表示设备提供准确到百分比的读数，状态 1、2 都表示正在充电。 */
std::optional<BatteryStatus> HidDevice::read_battery() {
    require(protocol_ != nullptr, "HID session is closed", Errc::disconnected);
    const auto feature = protocol_->feature(0x1004);
    if (!feature || !(protocol_->call(feature, 0).at(1) & 2)) return {};
    const auto status = protocol_->call(feature, 1);
    if (status.at(0) > 100) return {};
    return BatteryStatus{status[0], status.at(2) == 1 || status[2] == 2};
}

/**
 * 0x2201 可直接改变传感器灵敏度。发送后短暂等待读回收敛，设备应用不同数值时返回实测值，
 * 以便界面用它跟踪后续预览和恢复。恢复须精确回到预览前的值。
 */
std::optional<std::uint16_t> HidDevice::set_runtime_dpi(const Snapshot& base, std::uint16_t expected, std::uint16_t value,
                                                       bool restoring) {
    require(live_writes_enabled(), "This build disables device writes", Errc::unsupported);
    require(protocol_ != nullptr, "HID session is closed", Errc::disconnected);
    require(supports_dpi(base.caps, value), "Invalid runtime DPI value");
    require(base.mode != 1 || base.active_sector, "Select a user profile before previewing DPI", Errc::unsupported);
    auto& p = *protocol_;
    require(same_device(base.identity, read_identity(p, p.feature(3), base.identity.name)),
            "Device changed during DPI preview", Errc::conflict);
    const auto onboard = p.feature(0x8100);
    const auto dpi = p.feature(0x2201);
    require(onboard && dpi, "Runtime DPI feature unavailable", Errc::unsupported);
    auto current = [&] { return be16(p.call(dpi, 2, std::array<std::uint8_t, 1>{0}), 1); };
    auto same_selection = [&] {
        const auto mode = p.call(onboard, 2).at(0);
        return mode == base.mode &&
               read_onboard_selection(p, onboard, mode) == std::pair{base.active_sector, base.dpi_index};
    };
    if (!same_selection()) {
        if (restoring) return {};
        throw Error(Errc::conflict, "Device changed during DPI preview");
    }
    const auto before = current();
    if (restoring && before == value) return value;
    if (before != expected) {
        require(restoring, "Device changed during DPI preview", Errc::conflict);
        const auto fresh = read();
        if (!same_save_baseline(base, fresh)) return {};
        if (fresh.current_dpi == value) return value;
    }
    auto matches = [&](std::uint16_t actual) {
        return restoring ? actual == value : runtime_dpi_matches(base, value, actual);
    };
    if (matches(before)) return before;
    require(!conflicts_running(), "Close G HUB / Onboard Memory Manager before DPI preview", Errc::conflict);
    p.call(dpi, 3, std::array<std::uint8_t, 3>{0, static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)});
    auto actual = current();
    for (int retry = 0; !matches(actual) && retry < 3; ++retry) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        actual = current();
    }
    if (!matches(actual)) {
        if (!same_selection()) {
            if (restoring) return {};
            throw Error(Errc::conflict, "Device changed during DPI preview");
        }
        require(!restoring && actual > 0 && actual < 0xe000, "Runtime DPI readback failed", Errc::protocol);
    }
    return actual;
}

/**
 * 先探测协议版本与设备身份，区分接收器后的实际鼠标与接收器本身。界面发现仅接受目标型号，
 * 通用诊断可继续查看其他型号。功能索引由当前会话发现，不能跨设备或重连复用。
 * 扇区以原始字节返回，格式与 CRC 由配置层判断，以便诊断或显式恢复损坏的单个配置。
 */
Snapshot HidDevice::read_snapshot_impl(bool supported_only) {
    require(protocol_!=nullptr,"HID session is closed; reconnect first",Errc::disconnected);
    Snapshot s;
    s.connection = index_ == 0xff ? Connection::wired : Connection::wireless;
    auto& p = *protocol_;
    const std::array<std::uint8_t, 3> ping{0, 0, 0xa5};
    auto version = p.call(0, 1, ping);
    require(version.at(0) >= 2 && version.at(2) == 0xa5, "Not a HID++ 2.x device", Errc::unsupported);
    s.protocol_version = {version[0], version[1]};
    const auto name = p.feature(5);
    require(name, "Device name feature unavailable", Errc::unsupported);
    const auto length = p.call(name, 0).at(0);
    require(length > 0 && length <= 128, "Invalid device name length", Errc::protocol);
    while (s.identity.name.size() < length) {
        auto fragment = p.call(name, 1, std::array<std::uint8_t, 1>{static_cast<std::uint8_t>(s.identity.name.size())});
        auto count = std::min<std::size_t>(fragment.size(), length - s.identity.name.size());
        s.identity.name.append(reinterpret_cast<const char*>(fragment.data()), count);
    }
    s.feature_indices.emplace(5, name);
    s.feature_indices.emplace(3, p.feature(3));
    s.identity = read_identity(p, s.feature_indices.at(3), std::move(s.identity.name));
    if (supported_only) {
        const auto* model = mouse_model(s.identity);
        const auto links = link_support(s.identity);
        const bool link_ok = model
            ? (s.connection == Connection::wired ? model->usb_pid == collection_.pid : model->wireless_pid != 0)
            : (links && (s.connection == Connection::wired
                ? (*links != LinkSupport::receiver_only && identity_has_pid(s.identity, collection_.pid))
                : *links != LinkSupport::wired_only));
        require(mouse_usb_connection(collection_.vid, collection_.pid) == s.connection && link_ok, "Unsupported mouse model or connection", Errc::unsupported);
    }
    for (auto id : {0x0001, 0x2201, 0x8060, 0x8100, 0x1b04})
        s.feature_indices.emplace(static_cast<std::uint16_t>(id), p.feature(static_cast<std::uint16_t>(id)));
    auto dpi = s.feature_indices.at(0x2201);
    if (dpi) {
        require(p.call(dpi, 0).at(0) == 1, "Multiple sensor format is unsupported", Errc::unsupported);
        auto values = p.call(dpi, 1, std::array<std::uint8_t, 1>{0});
        require(values.size() == 16 && values[0] == 0, "Invalid sensor DPI list", Errc::protocol);
        for (unsigned i = 1; i + 1 < values.size(); i += 2) {
            auto value = be16(values, i);
            if (!value) break;
            if (value > 0xe000) s.caps.dpi_step = static_cast<std::uint16_t>(value - 0xe000);
            else s.caps.dpi_values.push_back(value);
        }
        s.current_dpi = be16(p.call(dpi, 2, std::array<std::uint8_t, 1>{0}), 1);
    }
    auto rate = s.feature_indices.at(0x8060);
    if (rate) { s.caps.rate_mask = p.call(rate, 0).at(0); s.rate_ms = p.call(rate, 1).at(0); }
    onboard_ = s.feature_indices.at(0x8100);
    if (!onboard_) {
        require(!supported_only, "Onboard profile feature unavailable", Errc::unsupported);
        return s;
    }
    if (supported_only) require(dpi != 0, "Adjustable DPI feature unavailable", Errc::unsupported);
    s.caps.descriptor = p.call(onboard_, 0);
    require(s.caps.descriptor.size() == 16, "Truncated memory descriptor", Errc::protocol);
    if (supported_only) (void)layout(s); // 过滤格式 6/7 等不兼容板载结构，避免进入可写编辑器。
    s.mode = p.call(onboard_, 2).at(0);
    const auto [sector, dpi_index] = read_onboard_selection(p, onboard_, s.mode);
    s.active_sector = sector;
    s.dpi_index = dpi_index;
    const auto size = be16(s.caps.descriptor, 7);
    const auto profiles = s.caps.descriptor[3];
    require(profiles > 0 && profiles <= 16, "Invalid profile count", Errc::unsupported);
    s.sectors.emplace(0, read_sector(0, size));
    // 不回退 ROM、不更改板载模式；损坏或未知数据必须原样出现在只读诊断中。
    for (std::uint16_t sector = 1; sector <= profiles; ++sector)
        s.sectors.emplace(sector, read_sector(sector, size));
    return s;
}
void HidDevice::write_sector(std::uint16_t sector, const Bytes& data) {
    require(LGH_ENABLE_DEVICE_WRITES, "Live writes disabled: complete phase 1 acceptance before enabling this build", Errc::unsupported);
    require(protocol_!=nullptr,"HID session is closed; reconnect first",Errc::disconnected);
    require(sector > 0, "Profile data sector must be nonzero");
    write_memory_sector(*protocol_, onboard_, sector, data);
}
void HidDevice::write_profile_directory(const Bytes& data) {
    require(live_writes_enabled(), "Live directory writes disabled", Errc::unsupported);
    require(protocol_ != nullptr, "HID session is closed", Errc::disconnected);
    write_memory_sector(*protocol_, onboard_, 0, data);
}
void HidDevice::activate(std::uint16_t sector, std::optional<std::uint8_t> dpi_index) {
    require(LGH_ENABLE_DEVICE_WRITES, "Live activation disabled: complete phase 1 acceptance before enabling this build", Errc::unsupported);
    require(protocol_!=nullptr,"HID session is closed; reconnect first",Errc::disconnected);
    require(onboard_ && sector >= 1 && sector <= 16 && (!dpi_index || *dpi_index < 5), "Invalid profile activation");
    protocol_->call(onboard_, 1, std::array<std::uint8_t, 1>{1});
    protocol_->call(onboard_, 3, std::array<std::uint8_t, 2>{0, static_cast<std::uint8_t>(sector)});
    if (dpi_index) protocol_->call(onboard_, 12, std::array<std::uint8_t, 1>{*dpi_index});
}
bool HidDevice::conflicts_running() { return conflicting_tools_running(); }
/** 查询瞬时进程列表，失败时报告错误。事务仍须用实际设备读回检测外部更改。 */
bool conflicting_tools_running() {
    auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    require(snapshot != INVALID_HANDLE_VALUE, "Cannot inspect conflicting processes", Errc::io);
    struct Close { HANDLE handle; ~Close() { CloseHandle(handle); } } close{snapshot};
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    require(Process32FirstW(snapshot, &entry) != FALSE, "Cannot enumerate processes", Errc::io);
    do {
        std::wstring name(entry.szExeFile);
        std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (name == L"lghub.exe" || name == L"lghub_agent.exe" || name == L"lghub_system_tray.exe" ||
            name == L"onboardmemorymanager.exe" || name == L"omm.exe" || name == L"lcore.exe") return true;
    } while (Process32NextW(snapshot, &entry));
    require(GetLastError() == ERROR_NO_MORE_FILES, "Incomplete process enumeration", Errc::io);
    return false;
}
std::filesystem::path backup_directory() {
    auto size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    require(size > 1, "LOCALAPPDATA unavailable", Errc::backup);
    std::wstring value(size, L'\0');
    auto written = GetEnvironmentVariableW(L"LOCALAPPDATA", value.data(), size);
    require(written > 0 && written < size, "LOCALAPPDATA changed", Errc::backup);
    value.resize(written);
    return std::filesystem::path(value) / L"LGHubLite" / L"backups";
}
}
