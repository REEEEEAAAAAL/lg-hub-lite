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
struct BatteryStatus {
    unsigned percent;
    bool charging;
};
class HidDevice : public Device {
    std::shared_ptr<void> session_lock_;
    HidCollection collection_;
    std::uint8_t index_;
    std::unique_ptr<Transport> transport_;
    std::unique_ptr<Protocol> protocol_;
    std::uint8_t onboard_ = 0;
    Bytes read_sector(std::uint16_t, std::uint16_t);
    Snapshot read_snapshot_impl(bool supported_only);
public:
    HidDevice(HidCollection collection, std::uint8_t index);
    Snapshot read() override;
    /** 发现设备时先确认型号，避免读取同一接收器上其他设备的板载数据。 */
    Snapshot read_supported();
    /** 读取设备上报的电量百分比与充电状态。没有可用百分比时返回空值。 */
    std::optional<BatteryStatus> read_battery();
    /**
     * 核对设备身份、运行配置和当前 DPI 后，仅调整传感器 DPI 并读回确认。
     * 恢复预览时可传入上次未能确认的 DPI，允许安全撤销可能已经执行的命令。
     */
    void set_runtime_dpi(const Snapshot& base, std::uint16_t expected, std::uint16_t value,
                         std::optional<std::uint16_t> alternate);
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
/** 快照式进程检查供读取界面与写入事务共用。不改变任何外部进程状态。 */
bool conflicting_tools_running();
std::wstring physical_hid_device(const std::wstring& interface_path);
// 针对已核对布局的前台实机验收；候选写入需点击确认，退出前恢复本轮原始配置。
int run_acceptance(const HidCollection&, std::uint8_t index, const Evidence&, const std::filesystem::path& log,
                   unsigned first_case=1,unsigned last_case=0);
}
