#pragma once
#include "lgh/core.hpp"

namespace lgh {
inline constexpr auto g502x_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"侧面后退键", L"侧面 DPI Shift 键", L"侧面前进键",
    L"滚轮左倾", L"滚轮右倾", L"顶部配置键", L"上方音量键", L"下方音量键"
});
inline constexpr auto g502x_stock_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"侧面后退键 (G4)", L"侧面 DPI Shift 键", L"侧面前进键 (G5)",
    L"滚轮左倾", L"滚轮右倾", L"顶部配置键 (G9)", L"左键旁上键 (G8)", L"左键旁下键 (G7)"
});
// 初代至 LIGHTSPEED 老款 G502 与 G502 X 在 0x8100 槽位 4–10 上排列顺序不同，按硬件定义单独区分。
inline constexpr auto g502_legacy_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"侧面后退键 (G4)", L"侧面前进键 (G5)", L"侧面狙击键 (DPI Shift)",
    L"左键旁下键 (G7)", L"左键旁上键 (G8)", L"顶部配置键 (G9)", L"滚轮右倾", L"滚轮左倾"
});
inline constexpr auto six_btn_top_dpi_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"后侧键", L"前侧键", L"顶部 DPI 键"
});
inline constexpr auto gpx_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"后侧键", L"前侧键"
});
inline constexpr auto gpw_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"左侧后侧键", L"左侧前侧键", L"底部 DPI 键", L"右侧后侧键", L"右侧前侧键"
});
// G903 HERO 实机描述符常报 12 个槽位，其中前 11 个对应物理按键，槽位 11 为固件预留位。
inline constexpr auto g903_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下", L"左侧后侧键", L"左侧前侧键", L"右侧后侧键 (G6)", L"右侧前侧键 (G7)",
    L"顶部 DPI- 键", L"顶部 DPI+ 键", L"滚轮左倾", L"滚轮右倾", L"保留槽位 11（无实体键）"
});
// G604 实机 0x8100 常报 16 个槽位，0–12 为实体按键，13–15 为固件内部/保留槽位。
inline constexpr auto g604_physical = std::to_array<const wchar_t*>({
    L"左键", L"右键", L"滚轮按下",
    L"拇指键 G4（下排前）", L"拇指键 G5（下排中）", L"拇指键 G6（下排后）",
    L"拇指键 G7（上排前）", L"拇指键 G8（上排中）", L"拇指键 G9（上排后）",
    L"左键旁下键 (DPI-)", L"左键旁上键 (DPI+)", L"滚轮左倾", L"滚轮右倾",
    L"保留槽位 13（无实体键）", L"保留槽位 14（无实体键）", L"保留槽位 15（无实体键）"
});

// 双视图枚举值为 gui.rc 的俯视图 ID，后一项资源是左侧视图。
enum class DiagramKind { none, g304, g502x = 201, legacy = 203, g102 = 205, g703 = 207,
                         gpx = 209, gpw = 211, g903 = 213, g604 = 215 };

struct PhysicalLayout {
    DiagramKind kind;
    std::uint16_t usb_pid;
    std::uint16_t wireless_pid;
    std::span<const wchar_t* const> names;
    std::size_t min_buttons;
};

inline constexpr std::array physical_layouts{
    PhysicalLayout{DiagramKind::g502x, 0xc098, 0x409f, g502x_physical, g502x_physical.size()},
    PhysicalLayout{DiagramKind::g502x, 0xc099, 0, g502x_stock_physical, g502x_stock_physical.size()},
    PhysicalLayout{DiagramKind::g502x, 0xc095, 0x4099, g502x_stock_physical, g502x_stock_physical.size()},
    PhysicalLayout{DiagramKind::g502x, 0xc09e, 0x40b2, g502x_stock_physical, g502x_stock_physical.size()},
    PhysicalLayout{DiagramKind::legacy, 0xc07d, 0, g502_legacy_physical, g502_legacy_physical.size()},
    PhysicalLayout{DiagramKind::legacy, 0xc332, 0, g502_legacy_physical, g502_legacy_physical.size()},
    PhysicalLayout{DiagramKind::legacy, 0xc08b, 0, g502_legacy_physical, g502_legacy_physical.size()},
    PhysicalLayout{DiagramKind::legacy, 0xc08d, 0x407f, g502_legacy_physical, g502_legacy_physical.size()},
    PhysicalLayout{DiagramKind::gpx, 0xc094, 0x4093, gpx_physical, gpx_physical.size()},
    PhysicalLayout{DiagramKind::gpw, 0xc088, 0x4079, gpw_physical, gpw_physical.size()},
    PhysicalLayout{DiagramKind::g703, 0xc087, 0x4070, six_btn_top_dpi_physical, six_btn_top_dpi_physical.size()},
    PhysicalLayout{DiagramKind::g102, 0xc092, 0, six_btn_top_dpi_physical, six_btn_top_dpi_physical.size()},
    PhysicalLayout{DiagramKind::g304, 0, 0x4074, six_btn_top_dpi_physical, six_btn_top_dpi_physical.size()},
    PhysicalLayout{DiagramKind::g903, 0xc091, 0x4087, g903_physical, 11},
    PhysicalLayout{DiagramKind::g604, 0, 0x4085, g604_physical, 13},
};

/** 按设备表标识选择外壳和槽位。0x8110 报告位的顺序仍需独立观测。 */
inline const PhysicalLayout* physical_layout(const MouseModel* model) {
    if (!model) return nullptr;
    for (const auto& item : physical_layouts)
        if ((item.usb_pid && item.usb_pid == model->usb_pid) ||
            (item.wireless_pid && item.wireless_pid == model->wireless_pid)) return &item;
    return nullptr;
}
}
