#pragma once
#include <string>

namespace lgh {
enum class Language { chinese = 0, english = 1 };

/** 字面文案的两个语言版本。键名、产品名等通用文字可以共用一个字面量。 */
template<class Char>
struct BasicUiText {
    const Char* chinese;
    const Char* english;
    constexpr BasicUiText(const Char* zh, const Char* en) : chinese(zh), english(en) {}
    constexpr BasicUiText(const Char* both) : BasicUiText(both, both) {}
};

using UiText = BasicUiText<wchar_t>;
using Utf8Text = BasicUiText<char>;

struct UiLocale {
    Language language;
    template<class Char>
    constexpr const Char* operator()(BasicUiText<Char> text) const {
        return language == Language::english ? text.english : text.chinese;
    }
};

/** 异步结果和持续显示的消息保留两种文案，切换语言时无需重读设备或重启任务。
 * 设备名、路径和原始错误按原样拼入两个版本，不参与翻译。
 */
struct UiMessage {
    std::wstring chinese, english;
    UiMessage() = default;
    UiMessage(UiText text) : chinese(text.chinese), english(text.english) {}
    UiMessage(const wchar_t* both) : UiMessage(UiText(both)) {}
    UiMessage(const std::wstring& both) : chinese(both), english(both) {}
    const std::wstring& get(UiLocale locale) const {
        return locale.language == Language::english ? english : chinese;
    }
    bool empty() const { return chinese.empty() && english.empty(); }
    void clear() { chinese.clear(); english.clear(); }
};

inline UiMessage operator+(UiMessage left, const UiMessage& right) {
    left.chinese += right.chinese;
    left.english += right.english;
    return left;
}
}
