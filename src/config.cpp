#include "lgh/core.hpp"
#include <algorithm>
#include <bit>
#include <sstream>

namespace lgh {
std::uint16_t crc16(std::span<const std::uint8_t> data) {
    std::uint16_t crc = 0xffff;
    for (auto byte : data) {
        crc ^= static_cast<std::uint16_t>(byte << 8);
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = static_cast<std::uint16_t>((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    return crc;
}
void seal(Bytes& sector) {
    require(sector.size() >= 2, "Sector too short");
    auto crc = crc16(std::span(sector).first(sector.size() - 2));
    sector[sector.size() - 2] = static_cast<std::uint8_t>(crc >> 8);
    sector.back() = static_cast<std::uint8_t>(crc);
}
bool valid_crc(const Bytes& sector) {
    return sector.size() >= 2 && be16(sector, sector.size() - 2) == crc16(std::span(sector).first(sector.size() - 2));
}
Layout layout(const Snapshot& snapshot) {
    const auto& d = snapshot.caps.descriptor;
    require(d.size() == 16, "Missing onboard memory descriptor", Errc::unsupported);
    // 本机 G502 X 返回格式 3 / 255 字节；格式 5 沿用相同目标字段布局。
    // 仍须双连接证据匹配，不能仅凭型号名称开放其他格式。
    require(d[0] == 1 && (d[1] == 3 || d[1] == 5) && d[2] == 1, "Unknown onboard format; read-only", Errc::unsupported);
    const auto size = be16(d, 7);
    require(size == 255 || size == 256, "Unsupported sector length", Errc::unsupported);
    require(d[3] > 0 && d[3] <= 16 && d[5] > 0 && d[5] <= 16 && d[6] > d[3],
            "Invalid memory geometry", Errc::unsupported);
    return {size, d[3], d[5], ((d[9] >> 2) & 3) == 2};
}
std::vector<std::uint16_t> enabled_profiles(const Snapshot& snapshot) {
    auto l = layout(snapshot);
    const auto& directory = snapshot.sectors.at(0);
    std::vector<std::uint16_t> enabled;
    for (unsigned i = 0; i < l.profiles; ++i) {
        auto address = be16(directory, 4 * i);
        require(address == i + 1, "Unexpected profile directory address", Errc::unsupported);
        require(directory.at(4 * i + 2) <= 1, "Unknown profile enable flag", Errc::unsupported);
        if (directory[4 * i + 2]) enabled.push_back(address);
    }
    require(be16(directory, 4 * l.profiles) == 0xffff, "Missing profile directory terminator", Errc::unsupported);
    return enabled;
}
void validate_snapshot(const Snapshot& s, std::optional<std::uint16_t> damaged_sector) {
    const auto l = layout(s);
    require(!damaged_sector || (*damaged_sector > 0 && *damaged_sector <= l.profiles), "Invalid damaged sector");
    require(s.identity.unit_id.size() == 4 && std::any_of(s.identity.unit_id.begin(), s.identity.unit_id.end(),
            [](auto b) { return b != 0 && b != 0xff; }), "Missing unique device identity", Errc::unsupported);
    require(s.identity.model_id.size() == 6 && !s.identity.firmware.empty(), "Incomplete device identity", Errc::unsupported);
    // 不能单凭接收器 PID 认可型号；身份由接收器后的 HID++ 设备读取。
    require(s.identity.name == "G502 X LIGHTSPEED" || s.identity.name == "G502 X Wireless",
            "This application only supports G502 X LIGHTSPEED", Errc::unsupported);
    require(s.sectors.size() == static_cast<std::size_t>(l.profiles) + 1, "Incomplete snapshot");
    for (unsigned i = 0; i <= l.profiles; ++i) {
        auto found = s.sectors.find(static_cast<std::uint16_t>(i));
        // 显式恢复允许目标配置 CRC 已损坏；其身份、长度、目录和其他扇区仍须有效。
        require(found != s.sectors.end() && found->second.size() == l.sector_size &&
                ((damaged_sector && *damaged_sector == i) || valid_crc(found->second)),
                "Invalid or missing sector CRC", Errc::unsupported);
    }
    require(!enabled_profiles(s).empty(), "No enabled onboard profiles", Errc::unsupported);
}
bool same_storage(const Snapshot& a, const Snapshot& b) {
    return same_device(a.identity, b.identity) && a.caps == b.caps && a.sectors == b.sectors;
}
bool same_device(const Identity& a, const Identity& b) {
    if (a.name != b.name || a.unit_id != b.unit_id || a.model_id != b.model_id || a.model_id.size()!=6 ||
        a.firmware.empty() || a.firmware.size()!=b.firmware.size() || a.firmware.size()%16) return false;
    for (std::size_t offset=0;offset<a.firmware.size();offset+=16) {
        const auto& x=a.firmware; const auto& y=b.firmware;
        const bool active_main=(x[offset]&15)==0 && (y[offset]&15)==0 && (x[offset+8]&1) && (y[offset+8]&1);
        if (active_main) {
            auto known_pid=[&](std::uint16_t pid) {
                for(std::size_t i=0;i<6;i+=2) if(pid && be16(a.model_id,i)==pid) return true;
                return false;
            };
            if (!known_pid(be16(x,offset+9)) || !known_pid(be16(y,offset+9))) return false;
        }
        for(std::size_t i=0;i<16;++i) {
            // 0x0003 v1 的活动主固件 trPid (9..10) 随连接变化；两端 PID 必须属于
            // 同一 modelId。版本、build、extraVer、非活动实体及原始快照仍完整比较/保留。
            if(active_main && (i==9 || i==10)) continue;
            if(x[offset+i]!=y[offset+i]) return false;
        }
    }
    return true;
}
std::string describe_binding(std::span<const std::uint8_t> b) {
    require(b.size() == 4, "Invalid binding size");
    if (b[0] == 0xff) return "disabled";
    if (b[0] == 0x80) {
        if (b[1] == 1) return "mouse mask " + std::to_string(be16(b, 2));
        if (b[1] == 2) return "key " + std::to_string(b[3]) + " modifiers " + std::to_string(b[2]);
        if (b[1] == 3) return "media usage " + std::to_string(be16(b, 2));
    }
    if (b[0] == 0x90 && b[1] >= 1 && b[1] <= 10 && b[2]==0 && b[3]==0)
        return "device action " + std::to_string(b[1]);
    return "existing binding (unsupported for editing)";
}
static std::array<std::uint8_t, 4> encode(const Action& a) {
    switch (a.kind) {
    case ActionKind::mouse: {
        require(a.value >= 1 && a.value <= 16 && a.modifiers == 0, "Invalid mouse button");
        auto mask = static_cast<std::uint16_t>(1u << (a.value - 1));
        return {0x80, 1, static_cast<std::uint8_t>(mask >> 8), static_cast<std::uint8_t>(mask)};
    }
    case ActionKind::key:
        require(a.value >= 4 && a.value <= 0xa4, "Unsupported keyboard HID usage");
        return {0x80, 2, a.modifiers, static_cast<std::uint8_t>(a.value)};
    case ActionKind::media:
        require(a.modifiers == 0 && (a.value == 0xb5 || a.value == 0xb6 || a.value == 0xb7 ||
                a.value == 0xcd || a.value == 0xe2 || a.value == 0xe9 || a.value == 0xea), "Unsupported media usage");
        return {0x80, 3, static_cast<std::uint8_t>(a.value >> 8), static_cast<std::uint8_t>(a.value)};
    case ActionKind::special:
        require(a.value >= 1 && a.value <= 10 && a.modifiers == 0, "Unsupported device action");
        // 本机原生 DPI/配置动作使用零保留字节和 profile 参数；0xff 不能当作任意填充值。
        return {0x90, static_cast<std::uint8_t>(a.value), 0, 0};
    case ActionKind::disabled:
        require(a.value == 0 && a.modifiers == 0, "Invalid disabled action");
        return {0xff, 0xff, 0xff, 0xff};
    }
    throw Error(Errc::invalid, "Unknown action");
}
/** 校验可用 DPI。步进能力按设备最小值计算，离散能力要求值出现在列表中。 */
bool supports_dpi(const Capabilities& c, std::uint16_t value) {
    if (c.dpi_values.empty()) return false;
    if (!c.dpi_step) return std::find(c.dpi_values.begin(), c.dpi_values.end(), value) != c.dpi_values.end();
    const auto [low, high] = std::minmax_element(c.dpi_values.begin(), c.dpi_values.end());
    return value >= *low && value <= *high && (value - *low) % c.dpi_step == 0;
}
/** 能力位对应毫秒周期，界面只列出可由现有 Hz 补丁精确表达的档位。 */
bool runtime_dpi_matches(const Snapshot& s, std::uint16_t requested, std::uint16_t actual) {
    // G502 X 的能力列表报告 50 DPI 步长。USB 和 LIGHTSPEED 实测超过 12800 后，
    // 传感器将 50 结尾的请求向上取整到 100；板载扇区仍逐字节保存原请求。
    return requested == actual ||
        ((s.identity.name == "G502 X LIGHTSPEED" || s.identity.name == "G502 X Wireless") &&
         s.caps.dpi_step == 50 && requested > 12800 && requested % 100 == 50 && actual == requested + 50 &&
         supports_dpi(s.caps, requested) && supports_dpi(s.caps, actual));
}
std::vector<unsigned> supported_rates(const Capabilities& caps) {
    std::vector<unsigned> rates;
    for (unsigned ms = 8; ms > 0; --ms)
        if (1000 % ms == 0 && (caps.rate_mask & (1u << (ms - 1)))) rates.push_back(1000 / ms);
    return rates;
}
/** 解析已校验配置供界面显示。普通绑定只有能原样编码时才解释，未知字节交给扇区补丁保留。 */
ProfileSettings profile_settings(const Snapshot& s, std::uint16_t sector) {
    validate_snapshot(s);
    const auto enabled = enabled_profiles(s);
    require(std::find(enabled.begin(), enabled.end(), sector) != enabled.end(), "Target profile is disabled or missing");
    const auto& data = s.sectors.at(sector);
    ProfileSettings settings{{{}, data[1], data[2]}, data[0] && 1000u % data[0] == 0 ? 1000u / data[0] : 0, {}};
    for (std::size_t i = 0; i < settings.dpi.values.size(); ++i)
        settings.dpi.values[i] = static_cast<std::uint16_t>(data[3 + 2 * i] | (data[4 + 2 * i] << 8));
    for (unsigned i = 0; i < layout(s).buttons; ++i) {
        const auto bytes = std::span(data).subspan(32 + 4 * i, 4);
        const auto value = be16(bytes, 2);
        std::optional<Action> action;
        if (bytes[0] == 0xff) action = Action{ActionKind::disabled};
        else if (bytes[0] == 0x90) action = Action{ActionKind::special, bytes[1]};
        else if (bytes[0] == 0x80) {
            if (bytes[1] == 1 && std::has_single_bit(value))
                action = Action{ActionKind::mouse, static_cast<std::uint16_t>(std::countr_zero(value) + 1)};
            else if (bytes[1] == 2) action = Action{ActionKind::key, bytes[3], bytes[2]};
            else if (bytes[1] == 3) action = Action{ActionKind::media, value};
        }
        // 只解释可按原样编码的普通层绑定，保留含未知参数的原始动作。
        if (action) try {
            const auto encoded = encode(*action);
            if (!std::equal(bytes.begin(), bytes.end(), encoded.begin())) action.reset();
        } catch (const Error&) { action.reset(); }
        settings.buttons.push_back(action);
    }
    return settings;
}
Bytes apply_patch(const Snapshot& s, const Patch& patch) {
    validate_snapshot(s);
    auto l = layout(s);
    auto enabled = enabled_profiles(s);
    require(std::find(enabled.begin(), enabled.end(), patch.sector) != enabled.end(), "Target profile is disabled or missing");
    auto result = s.sectors.at(patch.sector);
    if (patch.dpi) {
        const auto& dpi = *patch.dpi;
        require(dpi.default_index < 5 && dpi.shift_index < 5 && dpi.values[dpi.default_index] &&
                dpi.values[dpi.shift_index], "Default/Shift must reference an enabled DPI slot");
        require(l.dpi_shift || dpi.shift_index == result[2], "DPI Shift unsupported");
        for (unsigned i = 0; i < 5; ++i) {
            auto value = dpi.values[i];
            require(value == 0 || supports_dpi(s.caps, value), "DPI outside device capability");
            // DPI 是小端；地址、鼠标位掩码和扇区 CRC 是大端，不能共用一套转换。
            result[3 + 2 * i] = static_cast<std::uint8_t>(value);
            result[4 + 2 * i] = static_cast<std::uint8_t>(value >> 8);
        }
        result[1] = dpi.default_index; result[2] = dpi.shift_index;
    }
    if (patch.rate_hz) {
        auto hz = *patch.rate_hz;
        require(hz && 1000 % hz == 0, "Invalid report rate");
        auto ms = 1000 / hz;
        require(ms >= 1 && ms <= 8 && (s.caps.rate_mask & (1u << (ms - 1))), "Report rate unsupported by device");
        result[0] = static_cast<std::uint8_t>(ms);
    }
    for (const auto& [index, action] : patch.buttons) {
        require(index < l.buttons, "Invalid protocol button slot");
        require(index != 0, "Original left button is protected");
        require(action.kind != ActionKind::special || action.value != 7 || l.dpi_shift, "Device has no DPI Shift capability");
        auto data = encode(action);
        std::copy(data.begin(), data.end(), result.begin() + 32 + 4 * index);
    }
    bool left = false;
    for (unsigned i = 0; i < l.buttons; ++i) {
        auto p = 32 + 4 * i;
        left |= result[p] == 0x80 && result[p + 1] == 1 && result[p + 2] == 0 && result[p + 3] == 1;
    }
    require(left, "At least one normal left button must remain");
    // 从完整原始扇区复制，只补丁目标字段；备用层、已有引用和所有未知字节必须保持。
    seal(result);
    return result;
}
void Evidence::validate_for(const Snapshot& current, std::optional<std::uint16_t> damaged_sector) const {
    require(physical_layout_verified, "Physical button layout acceptance is missing", Errc::unsupported);
    validate_snapshot(wired); validate_snapshot(wireless); validate_snapshot(current, damaged_sector);
    require(wired.connection == Connection::wired && wireless.connection == Connection::wireless,
            "Both wired and wireless captures are required", Errc::unsupported);
    require(same_storage(wired, wireless), "Connection captures differ; repeat stable read-only validation", Errc::unsupported);
    require(same_device(wired.identity, current.identity) && wired.caps == current.caps, "Device/firmware differs from validation evidence", Errc::unsupported);
}
/** 复用板载编码器判断字段是否合法，用于构建动作选择列表。实际写入另需验收证据。 */
bool encodable_action(const Action& action) {
    try { (void)encode(action); }
    catch (const Error&) { return false; }
    return true;
}
/** 判定验收记录覆盖范围；具体动作参数由配置编码器校验。 */
bool Evidence::allows_action(const Action& action) const {
    return (action.kind == ActionKind::key && native_keyboard_verified) ||
        std::find(verified_actions.begin(), verified_actions.end(), action) != verified_actions.end();
}
}
