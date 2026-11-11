#include "lgh/editor.hpp"
#include <algorithm>
#include <cmath>

namespace lgh {
/** 保留完整的可编辑基准，用于判断撤销后的输入是否仍需写入。 */
EditorDraft::EditorDraft(ProfileSettings settings)
    : original(std::move(settings)), dpi(original.dpi), rate_hz(original.rate_hz) {}

/** 将界面草稿收敛为稀疏补丁。运行档位与配置激活由调用方单独提交。 */
Patch EditorDraft::patch(std::uint16_t sector) const {
    Patch result;
    result.sector = sector;
    if (dpi != original.dpi) result.dpi = dpi;
    if (rate_hz != original.rate_hz) result.rate_hz = rate_hz;
    result.buttons = buttons;
    return result;
}

bool EditorDraft::dirty() const {
    return activate_profile || active_dpi || dpi != original.dpi || rate_hz != original.rate_hz || !buttons.empty();
}

/** 对照解码前的原绑定决定是否保留补丁。空值表示撤销，未知绑定由原始扇区保留。 */
void EditorDraft::set_binding(unsigned slot, std::optional<Action> action) {
    if (action && action != original.buttons.at(slot)) buttons.insert_or_assign(slot, *action);
    else buttons.erase(slot);
}

/**
 * 显式恢复只允许一个已启用的目标配置存在 CRC 错误。用正式快照校验确认目录、身份、
 * 扇区几何和其余 CRC 均有效。无损坏、目标未启用或无法确定唯一安全目标时返回空值。
 */
std::optional<std::uint16_t> recoverable_sector(const Snapshot& s) {
    try {
        for (const auto sector : enabled_profiles(s)) {
            if (valid_crc(s.sectors.at(sector))) continue;
            validate_snapshot(s, sector);
            return sector;
        }
    } catch (const std::exception&) {
        // 缺失目录、额外 CRC 错误等情况无法通过单扇区恢复修复。
    }
    return {};
}

/** 离散 DPI 选择最接近的设备值；步进 DPI 从设备最小值算步数并限制在可编码范围内。 */
std::uint16_t snap_dpi(const Capabilities& caps, double value) {
    if (caps.dpi_values.empty()) return 0;
    const auto [low, high] = std::minmax_element(caps.dpi_values.begin(), caps.dpi_values.end());
    if (caps.dpi_step) {
        const auto max_step = (*high - *low) / caps.dpi_step;
        const auto step = std::clamp(std::lround((value - *low) / caps.dpi_step), 0L, static_cast<long>(max_step));
        return static_cast<std::uint16_t>(*low + step * caps.dpi_step);
    }
    return *std::min_element(caps.dpi_values.begin(), caps.dpi_values.end(),
        [value](auto a, auto b) { return std::abs(a - value) < std::abs(b - value); });
}
}
