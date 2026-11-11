#pragma once
#include "lgh/core.hpp"

namespace lgh {
/** 单个已启用配置的编辑草稿。仅保存相对原始快照的改动，选择运行档位独立于板载字段。 */
struct EditorDraft {
    ProfileSettings original;
    DpiPatch dpi;
    unsigned rate_hz;
    std::map<unsigned, Action> buttons;
    std::optional<std::uint8_t> active_dpi;
    bool activate_profile = false;

    explicit EditorDraft(ProfileSettings settings);
    /** 用于 ConfigService::save。调用方保留创建草稿时的原始快照，并单独传入运行档位。 */
    Patch patch(std::uint16_t sector) const;
    bool dirty() const;
    /** 空动作撤销该槽位的草稿。与原绑定相同的动作也无需改写扇区。 */
    void set_binding(unsigned slot, std::optional<Action> action);
};

/** 仅将单个已启用配置的 CRC 损坏标记为可恢复。其他格式错误仍为只读。 */
std::optional<std::uint16_t> recoverable_sector(const Snapshot&);
/** 将标尺坐标对应的 DPI 吸附到设备报告的步长或离散值。缺失能力时返回 0。 */
std::uint16_t snap_dpi(const Capabilities&, double value);
}
