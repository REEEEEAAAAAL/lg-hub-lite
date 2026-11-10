#include "lgh/windows.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cwctype>

namespace lgh {
HidDevice::HidDevice(HidCollection collection, std::uint8_t index)
    : collection_(std::move(collection)), index_(index) { reconnect(); }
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
    require(size >= 16 && size <= 4096, "Unsafe sector geometry", Errc::unsupported);
    Bytes data(size);
    for (unsigned offset = 0; offset < size; offset += 16) {
        auto start = std::min<unsigned>(offset, size - 16);
        std::array<std::uint8_t, 4> args{static_cast<std::uint8_t>(sector >> 8), static_cast<std::uint8_t>(sector),
                                       static_cast<std::uint8_t>(start >> 8), static_cast<std::uint8_t>(start)};
        auto reply = protocol_->call(onboard_, 5, args);
        require(reply.size() == 16, "Short sector response", Errc::protocol);
        std::copy(reply.begin(), reply.end(), data.begin() + start);
    }
    return data;
}
Snapshot HidDevice::read() {
    Snapshot s;
    s.connection = index_ == 0xff ? Connection::wired : Connection::wireless;
    auto& p = *protocol_;
    const std::array<std::uint8_t, 3> ping{0, 0, 0xa5};
    auto version = p.call(0, 1, ping);
    require(version.at(0) >= 2 && version.at(2) == 0xa5, "Not a HID++ 2.x device", Errc::unsupported);
    s.protocol_version = {version[0], version[1]};
    for (auto id : {0x0001, 0x0003, 0x0005, 0x2201, 0x8060, 0x8100, 0x1b04})
        s.feature_indices.emplace(static_cast<std::uint16_t>(id), p.feature(static_cast<std::uint16_t>(id)));
    auto info = s.feature_indices.at(3), name = s.feature_indices.at(5);
    require(info && name, "Device identity features unavailable", Errc::unsupported);
    auto ids = p.call(info, 0);
    require(ids.size() >= 13 && ids[0] > 0 && ids[0] <= 16, "Incomplete device identity", Errc::protocol);
    s.identity.unit_id.assign(ids.begin() + 1, ids.begin() + 5);
    s.identity.model_id.assign(ids.begin() + 7, ids.begin() + 13);
    for (std::uint8_t i = 0; i < ids[0]; ++i) {
        auto fw = p.call(info, 1, std::array<std::uint8_t, 1>{i});
        require(fw.size() == 16, "Short firmware response", Errc::protocol);
        s.identity.firmware.insert(s.identity.firmware.end(), fw.begin(), fw.end());
    }
    const auto length = p.call(name, 0).at(0);
    require(length > 0 && length <= 128, "Invalid device name length", Errc::protocol);
    while (s.identity.name.size() < length) {
        auto fragment = p.call(name, 1, std::array<std::uint8_t, 1>{static_cast<std::uint8_t>(s.identity.name.size())});
        auto count = std::min<std::size_t>(fragment.size(), length - s.identity.name.size());
        s.identity.name.append(reinterpret_cast<const char*>(fragment.data()), count);
    }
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
    if (!onboard_) return s;
    s.caps.descriptor = p.call(onboard_, 0);
    require(s.caps.descriptor.size() == 16, "Truncated memory descriptor", Errc::protocol);
    s.mode = p.call(onboard_, 2).at(0);
    auto current = p.call(onboard_, 4);
    // G502 X 的返回值是 1 起始的扇区号。保留该表示，避免再做一次偏移。
    s.active_sector = current.at(1);
    s.dpi_index = p.call(onboard_, 11).at(0);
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
    require(onboard_ && sector > 0 && sector <= 16 && (data.size() == 255 || data.size() == 256) &&
            valid_crc(data), "Invalid sector write");
    const auto size = static_cast<std::uint16_t>(data.size());
    std::array<std::uint8_t, 6> start{static_cast<std::uint8_t>(sector >> 8), static_cast<std::uint8_t>(sector),
                                    0, 0, static_cast<std::uint8_t>(size >> 8), static_cast<std::uint8_t>(size)};
    protocol_->call(onboard_, 6, start);
    for (std::size_t offset = 0; offset < data.size(); offset += 16) {
        // 255 字节扇区的末块只有 15 字节；HID++ 长报文补零到 16 字节，
        // write-start 的精确长度限制实际提交范围，不能越界读取源缓冲区。
        auto count = std::min<std::size_t>(16, data.size() - offset);
        protocol_->call(onboard_, 7, std::span(data).subspan(offset, count));
    }
    protocol_->call(onboard_, 8);
}
void HidDevice::activate(std::uint16_t sector, std::optional<std::uint8_t> dpi_index) {
    require(onboard_ && sector >= 1 && sector <= 16 && (!dpi_index || *dpi_index < 5), "Invalid profile activation");
    protocol_->call(onboard_, 1, std::array<std::uint8_t, 1>{1});
    protocol_->call(onboard_, 3, std::array<std::uint8_t, 2>{0, static_cast<std::uint8_t>(sector)});
    if (dpi_index) protocol_->call(onboard_, 12, std::array<std::uint8_t, 1>{*dpi_index});
}
bool HidDevice::conflicts_running() {
    auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    require(snapshot != INVALID_HANDLE_VALUE, "Cannot inspect conflicting processes", Errc::io);
    struct Close { HANDLE handle; ~Close() { CloseHandle(handle); } } close{snapshot};
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    require(Process32FirstW(snapshot, &entry) != FALSE, "Cannot enumerate processes", Errc::io);
    do {
        std::wstring name(entry.szExeFile);
        std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (name == L"lghub.exe" || name == L"lghub_agent.exe" || name == L"lghub_system_tray.exe" ||
            name == L"onboardmemorymanager.exe" || name == L"omm.exe") return true;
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
