#pragma once
#include "ui_text.hpp"
#include <windows.h>

namespace lgh {
inline constexpr auto app_settings_key = L"Software\\LGHubLite";

/** 桌面编辑器和单独启动的验证工具读取同一用户偏好。缺失、未知或旧版配置沿用简体中文。 */
inline Language preferred_language() {
    DWORD value = 0, bytes = sizeof(value);
    const auto status = RegGetValueW(HKEY_CURRENT_USER, app_settings_key, L"Language", RRF_RT_REG_DWORD,
                                     nullptr, &value, &bytes);
    return status == ERROR_SUCCESS && value == static_cast<DWORD>(Language::english)
        ? Language::english : Language::chinese;
}

inline bool save_language_preference(Language language) {
    const auto value = static_cast<DWORD>(language);
    return RegSetKeyValueW(HKEY_CURRENT_USER, app_settings_key, L"Language", REG_DWORD,
                           &value, sizeof(value)) == ERROR_SUCCESS;
}
}
