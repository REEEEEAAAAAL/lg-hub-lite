#pragma once
#include "gui_strings.hpp"
#include "lgh/core.hpp"

namespace lgh {
inline constexpr auto g502x_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick, ui::sideBack, ui::sideShift, ui::sideForward,
    ui::tiltLeft, ui::tiltRight, ui::profileButton, ui::upperVolume, ui::lowerVolume
});
inline constexpr auto g502x_stock_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick, ui::sideBackG4, ui::sideShift, ui::sideForwardG5,
    ui::tiltLeft, ui::tiltRight, ui::profileG9, ui::upperLeftG8, ui::lowerLeftG7
});
// 初代至 LIGHTSPEED 老款 G502 与 G502 X 在 0x8100 槽位 4–10 上排列顺序不同，按硬件定义单独区分。
inline constexpr auto g502_legacy_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick, ui::sideBackG4, ui::sideForwardG5, ui::sniper,
    ui::lowerLeftG7, ui::upperLeftG8, ui::profileG9, ui::tiltRight, ui::tiltLeft
});
inline constexpr auto six_btn_top_dpi_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick, ui::rearSide, ui::frontSide, ui::topDpi
});
inline constexpr auto gpx_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick, ui::rearSide, ui::frontSide
});
inline constexpr auto gpw_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick, ui::leftRear, ui::leftFront, ui::bottomDpi, ui::rightRear, ui::rightFront
});
// G903 HERO 实机描述符常报 12 个槽位，其中前 11 个对应物理按键，槽位 11 为固件预留位。
inline constexpr auto g903_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick, ui::leftRear, ui::leftFront, ui::rightRearG6, ui::rightFrontG7,
    ui::topDpiDown, ui::topDpiUp, ui::tiltLeft, ui::tiltRight, ui::reserved11
});
// G604 实机 0x8100 常报 16 个槽位，0–12 为实体按键，13–15 为固件内部/保留槽位。
inline constexpr auto g604_physical = std::to_array<UiText>({
    ui::leftButton, ui::rightButton, ui::wheelClick,
    ui::thumbG4, ui::thumbG5, ui::thumbG6,
    ui::thumbG7, ui::thumbG8, ui::thumbG9,
    ui::lowerLeftDpi, ui::upperLeftDpi, ui::tiltLeft, ui::tiltRight,
    ui::reserved13, ui::reserved14, ui::reserved15
});

// 双视图枚举值为 gui.rc 的俯视图 ID，后一项资源是左侧视图。
enum class DiagramKind { none, g502x = 201, legacy = 203, g102 = 205, g703 = 207,
                         gpx = 209, gpw = 211, g903 = 213, g604 = 215, g304 = 217 };

struct PhysicalLayout {
    DiagramKind kind;
    std::uint16_t usb_pid;
    std::uint16_t wireless_pid;
    std::span<const UiText> names;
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
