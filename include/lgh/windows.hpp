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
/** 识别已支持鼠标的直连 USB 端点和可转发 HID++ 的 LIGHTSPEED/POWERPLAY 接收器。 */
std::optional<Connection> mouse_usb_connection(std::uint16_t vid, std::uint16_t pid);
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
    Snapshot read_snapshot_impl(bool supported_only);
public:
    HidDevice(HidCollection collection, std::uint8_t index);
    Snapshot read() override;
    /** 仅供只读诊断，允许读取尚未支持的格式和端点。 */
    Snapshot read_diagnostic();
    /**
     * 核对设备身份、板载模式、生效槽位和 DPI 档位。已知配置沿用上次读取的板载字节，
     * 新槽位缺少缓存时才重新读取。调用方在写入前仍须核对完整板载数据。
     */
    std::optional<Snapshot> read_profile_change(const Snapshot& previous);
    /** 读取设备上报的电量百分比与充电状态。没有可用百分比时返回空值。 */
    std::optional<BatteryStatus> read_battery();
    /**
     * 仅调整传感器 DPI，返回实际读回值。恢复时若运行选择或已确认的预览值被外部更改，返回空值。
     * 仅在恢复未收到应答的预览时允许 expected 为空，此时须核对完整板载存储和运行读数。
     * 可选的 submitted 在尝试发出命令前置为 true。调用方在本次恢复的所有连接间共享此标记，
     * 以便区分可重试的前置读取失败与只能只读核实的写入中断。
     */
    std::optional<std::uint16_t> set_runtime_dpi(const Snapshot& base, std::optional<std::uint16_t> expected,
                                                 std::uint16_t value, bool restoring, bool* submitted = nullptr);
    ButtonInfo button_info();
    /** 按配对设备的型号选择实体按键提示，同一接收器 PID 可用于不同鼠标。 */
    const MouseModel* button_model();
    // 仅供验收暂时开启实体键报告。调用方负责在结束时关闭报告。
    void set_button_reports(std::uint8_t feature,bool enabled);
    // 限时被动接收；不启动设备 spy。结束后关闭会话，再次操作须 reconnect()。
    void observe_buttons(unsigned seconds);
    std::optional<unsigned> observe_button(const ButtonInfo&, unsigned seconds,
                                           const std::function<void()>& ready, const std::atomic_bool& cancel);
    void write_sector(std::uint16_t, const Bytes&) override;
    void write_profile_directory(const Bytes&) override;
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
