#pragma once
#include "ui_text.hpp"
#include <cstdint>
#include <string>
#include <string_view>

namespace lgh::gui {
extern const wchar_t application_version[];
inline constexpr wchar_t repository_url[] = L"https://github.com/REEEEEAAAAAL/lg-hub-lite";

struct UpdateSettings {
    bool automatic = true;
    std::int64_t last_attempt = 0;
    std::wstring latest_tag;

    /** 自动检查按上次尝试限频，离线也生效；系统时间回拨时允许重新建立基准。 */
    bool due(std::int64_t now) const;
};
struct ReleaseResult { std::wstring tag; UiMessage error; };

/** 按主、次、补丁版本号比较仓库的稳定版标签，无法解析的标签不会触发更新提示。 */
bool newer_release(std::wstring_view tag);
/** 只读取 GitHub 最新发布页的跳转响应头，不跟随重定向或下载发布包。 */
ReleaseResult check_github_release();
}
