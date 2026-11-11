#pragma once
#include "lgh/core.hpp"
#include <memory>

namespace lgh {
struct HidCollection {
    std::wstring path;
    std::uint16_t vid, pid, usage_page, usage, input_size, output_size;
    std::wstring interface_id; // 父接口 ID，只用于配对同设备集合；鼠标身份仍由 HID++ 读取。
};
std::vector<HidCollection> enumerate_hid();
std::optional<HidCollection> find_short_collection(const HidCollection&, const std::vector<HidCollection>&);
std::unique_ptr<Transport> open_hid(const HidCollection&);
class HidDevice : public Device {
    std::shared_ptr<void> session_lock_;
    HidCollection collection_;
    std::uint8_t index_;
    std::unique_ptr<Transport> transport_;
    std::unique_ptr<Protocol> protocol_;
    std::uint8_t onboard_ = 0;
    Bytes read_sector(std::uint16_t, std::uint16_t);
public:
    HidDevice(HidCollection collection, std::uint8_t index);
    Snapshot read() override;
    ButtonInfo button_info();
    // 仅供验收暂时开启实体键报告。调用方负责在结束时关闭报告。
    void set_button_reports(std::uint8_t feature,bool enabled);
    // 限时被动接收；不启动设备 spy。结束后关闭会话，再次操作须 reconnect()。
    void observe_buttons(unsigned seconds);
    std::optional<unsigned> observe_button(const ButtonInfo&, unsigned seconds);
    void write_sector(std::uint16_t, const Bytes&) override;
    void activate(std::uint16_t, std::optional<std::uint8_t>) override;
    bool conflicts_running() override;
    void reconnect() override;
};
std::filesystem::path backup_directory();
bool live_writes_enabled();
std::wstring physical_hid_device(const std::wstring& interface_path);
// 针对已核对布局的前台实机验收；候选写入需点击确认，退出前恢复本轮原始配置。
int run_acceptance(const HidCollection&, std::uint8_t index, const Evidence&, const std::filesystem::path& log,
                   unsigned first_case=1,unsigned last_case=0);
}
