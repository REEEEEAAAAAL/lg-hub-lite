#include "guide_window.hpp"
#include "physical_layout.hpp"
#include <iostream>

namespace lgh {
std::vector<ButtonLabel> button_guide_labels(const MouseModel* model, unsigned count) {
    const bool g304 = model && model->wireless_pid == 0x4074 && count >= 6;
    const bool g502 = model && model->name.starts_with("G502") && count >= 11;
    if (!g304 && !g502) {
        std::vector<ButtonLabel> labels;
        const auto* layout = physical_layout(model);
        if (layout && count >= layout->min_buttons) {
            for (unsigned i = 0; i < layout->min_buttons; ++i) {
                const std::wstring_view name(layout->names[i]);
                const int size = WideCharToMultiByte(CP_UTF8, 0, name.data(), static_cast<int>(name.size()),
                                                     nullptr, 0, nullptr, nullptr);
                std::string caption(static_cast<std::size_t>(size), ' ');
                WideCharToMultiByte(CP_UTF8, 0, name.data(), static_cast<int>(name.size()),
                                    caption.data(), size, nullptr, nullptr);
                labels.push_back({caption, caption});
            }
            return labels;
        }
        for (unsigned i = 1; i <= count; ++i)
            labels.push_back({"User button " + std::to_string(i), "自选按键 " + std::to_string(i) + "（请记下位置，每步选择不同的按键）"});
        return labels;
    }
    std::vector<ButtonLabel> labels{
        {"Left click", "鼠标左键"}, {"Right click", "鼠标右键"}, {"Wheel click", "滚轮按下（中键）"},
        {"Thumb BACK (rear)", "侧面后退键（靠后）"},
        {g304 ? "Thumb FORWARD (front)" : "Thumb FORWARD (middle)", g304 ? "侧面前进键（靠前）" : "侧面前进键（拇指区域中间）"}};
    if (g304) labels.push_back({"DPI cycle (top)", "顶部 DPI 键（滚轮后方）"});
    else labels.insert(labels.end(), {
        {"DPI SHIFT (front protruding thumb button)", "DPI Shift 键（拇指区域最前方）"},
        {"Wheel tilt LEFT", "滚轮向左倾斜"}, {"Wheel tilt RIGHT", "滚轮向右倾斜"},
        {"Volume UP (upper small button next to left click)", "左键左侧靠前的小按键"},
        {"Volume DOWN (lower small button next to left click)", "左键左侧靠后的小按键"},
        {"Profile CYCLE (top button behind wheel)", "顶部配置键（滚轮后方）"}});
    return labels;
}

/** 诊断命令独占的控制台输出。图形配置程序不需要链接这段限时监听与输出代码。 */
void HidDevice::observe_buttons(unsigned seconds) {
    require(seconds>0 && seconds<=60,"Observation duration must be 1..60 seconds");
    const auto info=button_info();
    std::cout << "0x8110 feature=" << unsigned(info.feature) << " count=" << unsigned(info.count) << " host map:";
    for(auto value:info.host_mapping) std::cout << ' ' << unsigned(value);
    std::cout << "\nPassive observation: no spy start/stop, mode or mapping changes.\n"
              << "Spy bit indexes are unverified; do not equate them with onboard slots.\n" << std::flush;
    const auto start=Clock::now(), deadline=start+std::chrono::seconds(seconds);
    const std::atomic_bool stop{false};
    std::optional<std::uint16_t> previous;
    unsigned events=0;
    while(Clock::now()<deadline) {
        Bytes report;
        try { report=transport_->receive(deadline,stop); }
        catch(const Error& e) { if(e.code==Errc::timeout) break; throw; }
        auto bits=decode_button_event(report,index_,info.feature,info.count);
        if(!bits || (previous && *previous==*bits)) continue;
        auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count();
        std::cout << ms << "ms held=0x" << std::hex << *bits << std::dec << " spy bits:";
        for(unsigned i=0;i<info.count;++i) if(*bits&(1u<<i)) std::cout << ' ' << i;
        std::cout << '\n' << std::flush;
        previous=bits; ++events;
    }
    std::cout << "Observation ended: " << events << " state transitions.\n";
    if(!events) std::cout << "No passive events received; physical mapping remains unverified.\n";
    // 本方法在命令结束前使用；调用方随后销毁会话，不能继续使用已超时的接收队列。
    protocol_.reset(); transport_.reset(); onboard_=0;
}
}
