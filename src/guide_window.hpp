#pragma once
#include "lgh/windows.hpp"
#include "window_theme.hpp"
#include "ui_text.hpp"
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>

namespace lgh {
/** 功能验收和逐键核对共用的前台窗口。调用方提供消息处理和按钮文案。 */
struct GuideFrame {
    HWND window{}, text{};
    std::array<HWND, 4> buttons{};
    HFONT font{};
    UINT dpi = 96;
    int client_width = 850, client_height = 500;
    const wchar_t* class_name;
    GuideFrame(const wchar_t* name, const wchar_t* title, WNDPROC procedure, void* context,
               const std::array<const wchar_t*, 4>& captions, int width = 850, int height = 500);
    ~GuideFrame();
    GuideFrame(const GuideFrame&) = delete;
    GuideFrame& operator=(const GuideFrame&) = delete;
    int scale(int logical) const { return MulDiv(logical, static_cast<int>(dpi), 96); }
    void layout_default();
    void handle_dpi_changed(WPARAM w, LPARAM l);
    void dispatch(MSG& message) const;
};

struct ButtonLabel { std::string id, caption; };
/** 日志标识沿用已有记录；实体布局未知时仅提示按用户自己记下的顺序逐键测试。 */
std::vector<ButtonLabel> button_guide_labels(const MouseModel* model, unsigned reported_count, UiLocale tr);

/**
 * 同一套逐键记录逻辑可由控制台或前台窗口驱动。窗口关闭或失去焦点会取消当前采集。
 * 复用单个持久后台线程执行 HID++ 读取，避免步间线程退出触发 Windows 取消挂起的异步读取。
 */
class ButtonGuideWindow {
    enum class Choice { waiting, start, skip, finish };
    struct WorkerState {
        std::mutex mutex;
        std::condition_variable cv;
        bool stop = false;
        bool has_job = false;
        HidDevice* device = nullptr;
        const ButtonInfo* info = nullptr;
        std::promise<std::optional<unsigned>> promise;
    };
    Choice choice_ = Choice::waiting;
    bool listening_ = false;
    std::atomic_bool cancelled_{false};
    bool styled_ = false;
    gui::Palette palette_{};
    HWND heading_{};
    HFONT heading_font_{};
    void draw_button(const DRAWITEMSTRUCT&) const;
    void apply_scale();
    UiLocale tr;
    GuideFrame frame_;
    WorkerState worker_state_;
    std::jthread worker_;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    bool pump();
public:
    explicit ButtonGuideWindow(UiLocale locale);
    ~ButtonGuideWindow();
    std::string choose(const std::string& step, const std::string& status);
    std::optional<unsigned> observe(HidDevice&, const ButtonInfo&);
    void finish(const std::string& status);
};
}
