#include "updates.hpp"
#include <array>
#include <limits>
#include <optional>
#include <windows.h>
#include <winhttp.h>

namespace lgh::gui {
const wchar_t application_version[] = LGH_VERSION;
namespace {
using Version = std::array<unsigned, 3>;
std::optional<Version> version_number(std::wstring_view tag) {
    if (tag.starts_with(L'v')) tag.remove_prefix(1);
    Version parts{};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i && !tag.starts_with(L'.')) return {};
        if (i) tag.remove_prefix(1);
        const auto digits = tag.find_first_not_of(L"0123456789");
        const auto part = tag.substr(0, digits);
        if (part.empty() || (part.size() > 1 && part.front() == L'0')) return {};
        for (const wchar_t c : part) {
            const auto digit = static_cast<unsigned>(c - L'0');
            if (parts[i] > (std::numeric_limits<unsigned>::max() - digit) / 10) return {};
            parts[i] = parts[i] * 10 + digit;
        }
        tag.remove_prefix(part.size());
    }
    return tag.empty() ? std::optional{parts} : std::nullopt;
}

struct HttpHandle {
    HINTERNET value;
    ~HttpHandle() { if (value) WinHttpCloseHandle(value); }
};
}

bool UpdateSettings::due(std::int64_t now) const {
    return automatic && (last_attempt <= 0 || last_attempt > now || now - last_attempt >= 24 * 60 * 60);
}

bool newer_release(std::wstring_view tag) {
    const auto latest = version_number(tag);
    return latest && *latest > version_number(application_version).value();
}

ReleaseResult check_github_release() {
    const ReleaseResult offline{{}, L"无法连接 GitHub，请检查网络后重试。"};
    HttpHandle session{WinHttpOpen(L"LG Hub Lite/" LGH_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.value || !WinHttpSetTimeouts(session.value, 5000, 5000, 5000, 8000)) return offline;
    HttpHandle connection{WinHttpConnect(session.value, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.value) return offline;
    HttpHandle request{WinHttpOpenRequest(connection.value, L"HEAD", L"/REEEEEAAAAAL/lg-hub-lite/releases/latest",
                                          nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
    DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    if (!request.value || !WinHttpSetOption(request.value, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) ||
        !WinHttpSendRequest(request.value, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr)) return offline;
    DWORD status = 0, bytes = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr, &status, &bytes, nullptr)) return offline;
    if (status != 302 && status != 301 && status != 307 && status != 308)
        return {{}, L"无法读取 GitHub 发布信息（HTTP " + std::to_wstring(status) + L"）。"};
    wchar_t location[512]{};
    bytes = sizeof(location);
    const auto prefix = std::wstring(repository_url) + L"/releases/tag/";
    if (WinHttpQueryHeaders(request.value, WINHTTP_QUERY_LOCATION, nullptr, location, &bytes, nullptr)) {
        std::wstring_view url(location);
        if (url.starts_with(prefix)) {
            const auto tag = url.substr(prefix.size());
            if (version_number(tag)) return {std::wstring(tag), {}};
        }
    }
    return {{}, L"无法识别发布版本，请前往 GitHub 仓库查看。"};
}
}
