#include "lgh/core.hpp"
#include <algorithm>
#include <bit>
#include <sstream>

namespace lgh {
namespace {
// USB / LIGHTSPEED 标识来自 libratbag 的设备表和 OpenLogi 的型号清单。
constexpr MouseModel models[]{
    {0xc07d, 0, "G502 Proteus Core"},
    {0xc332, 0, "G502 Proteus Spectrum"},
    {0xc08b, 0, "G502 HERO"},
    {0xc08d, 0x407f, "G502 LIGHTSPEED"},
    {0xc099, 0, "G502 X"},
    {0xc098, 0x409f, "G502 X LIGHTSPEED"},
    {0xc095, 0x4099, "G502 X PLUS"},
    {0xc09e, 0x40b2, "G502 X PLUS Millennium Falcon"},
    {0xc094, 0x4093, "PRO X SUPERLIGHT"},
    {0xc088, 0x4079, "G PRO Wireless"},
    {0xc087, 0x4070, "G703"},
    {0xc091, 0x4087, "G903 HERO"},
    {0xc092, 0, "G102/G203 LIGHTSYNC"},
    {0, 0x4074, "G304/G305 LIGHTSPEED"},
    {0, 0x4085, "G604 LIGHTSPEED"},
};
}

namespace {
struct ModelLookup {
    const MouseModel* model = nullptr;
    bool conflict = false;
    std::uint16_t wired_pid = 0, wireless_pid = 0;
};

/** 枚举去重和重连比对也会收到尚未验证的快照。相同的占位 ID 不能标识同一只鼠标。 */
bool has_unit_id(const Identity& identity) {
    return identity.unit_id.size() == 4 && std::any_of(identity.unit_id.begin(), identity.unit_id.end(),
        [](auto byte) { return byte != 0 && byte != 0xff; });
}

/** 扫描 0x0003 的三组 16 位传输 PID，识别已知型号与通用鼠标可用链路，并检出互相矛盾的复合 ID。 */
ModelLookup resolve_model(const Identity& identity) {
    ModelLookup result;
    if (identity.model_id.size() != 6) return result;
    for (std::size_t i = 0; i < identity.model_id.size(); i += 2) {
        const auto id = be16(identity.model_id, i);
        if (!id) continue; // 六字节 model ID 里的空传输槽不能匹配仅接收器型号。
        for (const auto& model : models) {
            if (id != model.usb_pid && (!model.wireless_pid || id != model.wireless_pid)) continue;
            if (result.model && result.model != &model) result.conflict = true;
            else result.model = &model;
        }
        // 未收录型号通过罗技鼠标传输 PID 段区分：0x40xx 为无线，0xc0xx–0xcfxx（排除 0xc5xx 接收器）为有线。
        std::uint16_t* slot = nullptr;
        if ((id & 0xff00) == 0x4000) slot = &result.wireless_pid;
        else if (id >= 0xc000 && id <= 0xcfff && (id & 0xff00) != 0xc500) slot = &result.wired_pid;
        else if ((id & 0xf000) == 0xb000) continue; // 蓝牙传输 ID 不提供 USB/接收器写入资格。
        else { result.conflict = true; continue; }
        if (*slot && *slot != id) result.conflict = true;
        *slot = id;
    }
    // 已知 PID 不能掩盖来自另一型号的有线或无线 PID，否则可能按单链路放行双模鼠标。
    if (result.model && ((result.wired_pid && result.wired_pid != result.model->usb_pid) ||
                         (result.wireless_pid && result.wireless_pid != result.model->wireless_pid)))
        result.conflict = true;
    if (result.conflict) result.model = nullptr;
    return result;
}
}

const MouseModel* mouse_model(std::uint16_t usb_pid) {
    if (!usb_pid) return nullptr;
    const auto found = std::find_if(std::begin(models), std::end(models),
        [usb_pid](const auto& model) { return model.usb_pid == usb_pid; });
    return found == std::end(models) ? nullptr : found;
}

const MouseModel* mouse_model(const Identity& identity) {
    return resolve_model(identity).model;
}
bool identity_has_pid(const Identity& identity, std::uint16_t pid) {
    if (!pid || identity.model_id.size() != 6) return false;
    for (std::size_t i = 0; i < identity.model_id.size(); i += 2)
        if (be16(identity.model_id, i) == pid) return true;
    return false;
}
std::optional<LinkSupport> link_support(const Identity& identity) {
    const auto lookup = resolve_model(identity);
    if (lookup.conflict) return {};
    if (lookup.model) {
        return lookup.model->usb_pid
            ? (lookup.model->wireless_pid ? LinkSupport::wired_and_receiver : LinkSupport::wired_only)
            : LinkSupport::receiver_only;
    }
    if (lookup.wired_pid && lookup.wireless_pid) return LinkSupport::wired_and_receiver;
    if (lookup.wired_pid) return LinkSupport::wired_only;
    if (lookup.wireless_pid) return LinkSupport::receiver_only;
    return {};
}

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
    // 格式 1–5 共用回报率、DPI 和普通层绑定的偏移。其他字段随格式变化，保存时保留原始字节。
    require(d[0] == 1 && d[1] >= 1 && d[1] <= 5 && d[2] == 1, "Unknown onboard format; read-only", Errc::unsupported);
    const auto size = be16(d, 7);
    require(size == 255 || size == 256, "Unsupported sector length", Errc::unsupported);
    require(d[3] > 0 && d[3] <= 16 && d[5] > 0 && d[5] <= 16 && d[6] > d[3],
            "Invalid memory geometry", Errc::unsupported);
    return {size, d[3], d[5], ((d[9] >> 2) & 3) == 2};
}
std::vector<std::uint16_t> enabled_profiles(const Snapshot& snapshot) {
    auto l = layout(snapshot);
    const auto found = snapshot.sectors.find(0);
    require(found != snapshot.sectors.end() && found->second.size() == l.sector_size, "Missing profile directory", Errc::unsupported);
    const auto& directory = found->second;
    std::vector<std::uint16_t> enabled;
    for (unsigned i = 0; i < l.profiles; ++i) {
        auto address = be16(directory, 4 * i);
        if (address == 0xffff) return enabled;
        require(address == i + 1, "Unexpected profile directory address", Errc::unsupported);
        require(directory.at(4 * i + 2) <= 1, "Unknown profile enable flag", Errc::unsupported);
        if (directory[4 * i + 2]) enabled.push_back(address);
    }
    require(be16(directory, 4 * l.profiles) == 0xffff, "Missing profile directory terminator", Errc::unsupported);
    return enabled;
}

void set_profile_enabled(Snapshot& s, std::uint16_t sector, bool enabled) {
    const auto l = layout(s);
    require(sector > 0 && sector <= l.profiles, "Invalid profile directory slot");
    // 在按偏移修改前校验整页长度、目录结构和原 CRC，避免对截断数据越界或把其他损坏重新封为有效。
    (void)enabled_profiles(s);
    auto& directory = s.sectors.at(0);
    require(valid_crc(directory), "Invalid profile directory CRC", Errc::unsupported);
    const auto offset = 4u * (sector - 1u);
    for (unsigned i = 0; i < offset; i += 4)
        require(be16(directory, i) != 0xffff, "Only the first unused directory slot can be appended");
    if (be16(directory, offset) == 0xffff) {
        require(enabled, "Profile directory slot does not exist");
        // 只写地址和启用位，再把终止符移到下一项。第四字节在不同设备上可为 FF 或 00，保留原值。
        directory[offset] = 0;
        directory[offset + 1] = static_cast<std::uint8_t>(sector);
        directory[offset + 4] = directory[offset + 5] = 0xff;
    } else {
        require(be16(directory, offset) == sector, "Unexpected profile directory address", Errc::unsupported);
    }
    directory[offset + 2] = enabled ? 1 : 0;
    seal(directory);
}

void validate_snapshot(const Snapshot& s, std::optional<std::uint16_t> damaged_sector) {
    const auto l = layout(s);
    require(!damaged_sector || (*damaged_sector > 0 && *damaged_sector <= l.profiles), "Invalid damaged sector");
    require(has_unit_id(s.identity), "Missing unique device identity", Errc::unsupported);
    require(s.identity.model_id.size() == 6 && !s.identity.firmware.empty(), "Incomplete device identity", Errc::unsupported);
    // 不能单凭接收器 PID 认可型号；身份由接收器后的 HID++ 设备读取。已收录和通用格式鼠标均须满足连接形态。
    const auto links = link_support(s.identity);
    const bool link_matches = links && (s.connection == Connection::wired
        ? *links != LinkSupport::receiver_only
        : *links != LinkSupport::wired_only);
    require(link_matches, "Unsupported mouse model or connection", Errc::unsupported);
    require(s.sectors.size() == static_cast<std::size_t>(l.profiles) + 1, "Incomplete snapshot");
    const auto enabled = enabled_profiles(s);
    require(!enabled.empty(), "No enabled onboard profiles", Errc::unsupported);
    for (unsigned i = 0; i <= l.profiles; ++i) {
        const auto sector = static_cast<std::uint16_t>(i);
        auto found = s.sectors.find(sector);
        require(found != s.sectors.end() && found->second.size() == l.sector_size, "Invalid or missing sector length", Errc::unsupported);
        const auto& data = found->second;
        // 未初始化的停用槽位可能整页为 00 或 FF，新增时会先写入有效副本再启用。
        const bool blank = sector && std::find(enabled.begin(), enabled.end(), sector) == enabled.end() &&
            (data.front() == 0 || data.front() == 0xff) &&
            std::all_of(data.begin(), data.end(), [&](auto byte) { return byte == data.front(); });
        // 显式恢复允许目标配置 CRC 已损坏；其身份、长度、目录和其他扇区仍须有效。
        require(damaged_sector == sector || valid_crc(data) || blank, "Invalid or missing sector CRC", Errc::unsupported);
    }
}
bool same_storage(const Snapshot& a, const Snapshot& b) {
    return same_device(a.identity, b.identity) && a.caps == b.caps && a.sectors == b.sectors;
}
bool same_device(const Identity& a, const Identity& b) {
    // 不同传输可能上报不同名称。可识别罗技传输 ID 集合的鼠标使用 model ID 与 unit ID 比对同一只鼠标。
    if (!has_unit_id(a) || a.unit_id != b.unit_id || (a.name != b.name && !link_support(a)) ||
        a.model_id != b.model_id || a.model_id.size()!=6 ||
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
bool runtime_dpi_matches(const Snapshot& s, std::uint16_t requested, std::uint16_t actual) {
    // G502 X LIGHTSPEED 的能力列表报告 50 DPI 步长。两种连接实测超过 12800 后，
    // 传感器将 50 结尾的请求向上取整到 100；板载扇区仍逐字节保存原请求。
    const auto* model = mouse_model(s.identity);
    return requested == actual ||
        (model && model->usb_pid == 0xc098 &&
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
        require(dpi.default_index < 5 && dpi.values[dpi.default_index] &&
                (!l.dpi_shift || (dpi.shift_index < 5 && dpi.values[dpi.shift_index])),
                "Default/Shift must reference an enabled DPI slot");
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
/** 验证向导和设备操作使用相同的准入条件。离线诊断仍可读取运行模式或能力信息不完整的配置。 */
static void validate_device_snapshot(const Snapshot& s, std::optional<std::uint16_t> damaged_sector = {}) {
    validate_snapshot(s, damaged_sector);
    require(s.mode == 1 || s.mode == 2, "Unknown onboard memory mode", Errc::unsupported);
    // 写入后必须能核对运行 DPI，0 和步长标记都不是档位值。
    const auto& values = s.caps.dpi_values;
    require(!values.empty() && std::all_of(values.begin(), values.end(), [](auto dpi) { return dpi && dpi < 0xe000; }),
            "Invalid sensor DPI capabilities", Errc::unsupported);
}
void validate_captures(const Snapshot& wired, const Snapshot& second) {
    validate_device_snapshot(wired);
    validate_device_snapshot(second);
    const auto links = link_support(wired.identity);
    require(links.has_value(), "Unsupported mouse model or connection", Errc::unsupported);
    const auto first = *links == LinkSupport::receiver_only ? Connection::wireless : Connection::wired;
    const auto expected = *links == LinkSupport::wired_only ? Connection::wired : Connection::wireless;
    require(wired.connection == first && second.connection == expected,
            *links == LinkSupport::receiver_only ? "Two independent receiver captures are required" :
            *links == LinkSupport::wired_and_receiver ? "Both wired and wireless captures are required" :
            "Two independent wired captures are required",
            Errc::unsupported);
    require(same_storage(wired, second), "Captures differ; repeat stable read-only validation", Errc::unsupported);
}

void Evidence::validate_for(const Snapshot& current, std::optional<std::uint16_t> damaged_sector) const {
    require(physical_layout_verified, "Physical button layout acceptance is missing", Errc::unsupported);
    validate_captures(wired, second);
    validate_device_snapshot(current, damaged_sector);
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
