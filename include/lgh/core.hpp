#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace lgh {
using Bytes = std::vector<std::uint8_t>;
using Clock = std::chrono::steady_clock;
enum class Errc { io, timeout, cancelled, disconnected, protocol, unsupported, conflict, invalid, backup };
struct Error : std::runtime_error {
    Errc code;
    Error(Errc c, const std::string& text) : std::runtime_error(text), code(c) {}
};
void require(bool condition, const std::string& text, Errc code = Errc::invalid);
std::uint16_t be16(std::span<const std::uint8_t> data, std::size_t offset);
std::uint16_t crc16(std::span<const std::uint8_t> data);
void seal(Bytes& sector);
bool valid_crc(const Bytes& sector);

// 每次请求共享一个截止时间；通知和错误响应均不能延长超时。调用方串行使用会话。
struct Transport {
    virtual ~Transport() = default;
    // 非阻塞地准备接收；已有接收时保持不变，必须先于发送提交。
    virtual void prepare_receive() = 0;
    virtual void send(std::span<const std::uint8_t>, Clock::time_point, const std::atomic_bool&) = 0;
    virtual Bytes receive(Clock::time_point, const std::atomic_bool&) = 0;
    virtual void discard_input() = 0;
};
struct ButtonInfo;
class Protocol {
    Transport& transport_;
    std::uint8_t device_;
    std::uint8_t next_id_ = 8;
    bool usable_ = true;
public:
    Protocol(Transport& transport, std::uint8_t device) : transport_(transport), device_(device) {}
    Bytes call(std::uint8_t feature, std::uint8_t function, std::span<const std::uint8_t> args = {},
               std::chrono::milliseconds timeout = std::chrono::milliseconds(1200),
               const std::atomic_bool* cancel = nullptr);
    std::uint8_t feature(std::uint16_t id);
    /**
     * 在接收队列就绪后提示用户，等待目标鼠标一次完整的单键按下与释放。
     * 主动检测限时开启 0x8110 报告，纯只读构建只能接收设备已开启的报告。
     */
    std::optional<unsigned> observe_button(const ButtonInfo&, unsigned seconds, bool enable_reports,
                                           const std::function<void()>& ready, const std::atomic_bool& cancel);
};
Bytes read_memory_sector(Protocol&, std::uint8_t feature, std::uint16_t sector, std::uint16_t size);
void write_memory_sector(Protocol&, std::uint8_t feature, std::uint16_t sector, const Bytes&);
struct ButtonInfo {
    std::uint8_t feature, count;
    Bytes host_mapping;
};
// 只调用 0x8110 的 get-count/get-map；不启动 spy，不改映射或运行模式。
ButtonInfo read_button_info(Protocol&);
// 返回的是 spy 位图，尚未命名的位索引不能自动当作板载绑定槽位。
std::optional<std::uint16_t> decode_button_event(std::span<const std::uint8_t>, std::uint8_t device,
                                               std::uint8_t feature, std::uint8_t count);
class ButtonPressTracker {
    std::optional<unsigned> pressed_;
public:
    // 只有单个位按下并释放才完成一条观察；多键或未释放即换键视为歧义。
    std::optional<unsigned> observe(std::uint16_t held);
};

enum class Connection : std::uint8_t { wired = 1, wireless = 2 };
enum class LinkSupport : std::uint8_t { wired_only = 1, receiver_only = 2, wired_and_receiver = 3 };
struct Identity {
    std::string name;
    Bytes unit_id, model_id, firmware;
    bool operator==(const Identity&) const = default;
};
struct MouseModel {
    // 对应连接不存在时该 PID 为 0。无线 PID 属于配对鼠标，不是接收器 USB PID。
    std::uint16_t usb_pid, wireless_pid;
    std::string_view name;
};
/** 由 USB PID 查找直接连接的型号，由 HID++ model ID 查找实际鼠标。接收器 PID 不参与型号识别。 */
const MouseModel* mouse_model(std::uint16_t usb_pid);
const MouseModel* mouse_model(const Identity&);
/** 按已收录型号表或 HID++ model ID 判定可用连接形态；冲突 ID 与非鼠标 PID 返回空。 */
std::optional<LinkSupport> link_support(const Identity&);
bool identity_has_pid(const Identity&, std::uint16_t pid);
bool same_device(const Identity&, const Identity&);
struct Capabilities {
    Bytes descriptor; // 0x8100 的完整 16 字节描述；未知格式仍保留供诊断。
    std::vector<std::uint16_t> dpi_values;
    std::uint16_t dpi_step = 0;
    std::uint8_t rate_mask = 0;
    bool operator==(const Capabilities&) const = default;
};
struct Snapshot {
    Identity identity;
    Connection connection = Connection::wireless;
    Capabilities caps;
    std::array<std::uint8_t, 2> protocol_version{};
    std::map<std::uint16_t, std::uint8_t> feature_indices;
    std::map<std::uint16_t, Bytes> sectors;
    std::uint8_t mode = 0, active_sector = 0, dpi_index = 0, rate_ms = 0;
    std::uint16_t current_dpi = 0;
    bool operator==(const Snapshot&) const = default;
};
struct Layout {
    std::uint16_t sector_size;
    std::uint8_t profiles, buttons;
    bool dpi_shift;
};
Layout layout(const Snapshot&);
void validate_snapshot(const Snapshot&, std::optional<std::uint16_t> damaged_sector = {});
bool same_storage(const Snapshot&, const Snapshot&);
std::vector<std::uint16_t> enabled_profiles(const Snapshot&);
/** 修改一个用户槽位的目录记录。新增可填入目录终止符所在的首个空槽。 */
void set_profile_enabled(Snapshot&, std::uint16_t sector, bool enabled);
std::string describe_binding(std::span<const std::uint8_t>);
enum class ActionKind { mouse, key, media, special, disabled };
struct Action {
    ActionKind kind;
    std::uint16_t value = 0;
    std::uint8_t modifiers = 0;
    bool operator==(const Action&) const = default;
};
/** 只检查动作的协议编码范围，调用方仍须检查设备验收记录与物理槽位。 */
bool encodable_action(const Action&);
struct DpiPatch {
    std::array<std::uint16_t, 5> values;
    std::uint8_t default_index, shift_index;
    bool operator==(const DpiPatch&) const = default;
};
struct ProfileSettings {
    DpiPatch dpi;
    unsigned rate_hz;
    std::vector<std::optional<Action>> buttons;
};
/** 读取已启用配置的普通层。未知绑定没有可编辑动作，仍由原始扇区保留。 */
ProfileSettings profile_settings(const Snapshot&, std::uint16_t sector);
/** 按设备报告的步长或离散列表校验 DPI 数值。 */
bool supports_dpi(const Capabilities&, std::uint16_t value);
/** 判断传感器读回值是否与请求值或 G502 X LIGHTSPEED 实测的高 DPI 取整值一致。 */
bool runtime_dpi_matches(const Snapshot&, std::uint16_t requested, std::uint16_t actual);
/** 返回设备能力中可按板载整数周期精确编码的 Hz 档位，按频率递增排序。 */
std::vector<unsigned> supported_rates(const Capabilities&);
struct Patch {
    std::uint16_t sector = 0;
    std::optional<DpiPatch> dpi;
    std::optional<unsigned> rate_hz;
    std::map<unsigned, Action> buttons; // 协议槽位，未完成物理核对前不得显示外壳按键名称。
};
Bytes apply_patch(const Snapshot&, const Patch&);
Patch read_patch(const std::filesystem::path&);

// 两份稳定快照验证存储格式。单连接型号在重新连接后独立采集第二次。
struct Evidence {
    Snapshot wired, second;
    std::vector<unsigned> verified_buttons;
    std::vector<Action> verified_actions;
    bool physical_layout_verified = false;
    bool native_keyboard_verified = false; // 原生键码及修饰符报告格式经过实体输入验收。
    void validate_for(const Snapshot&, std::optional<std::uint16_t> damaged_sector = {}) const;
    /** 原生键盘格式的验收覆盖编码器范围，其他动作必须逐项验收。字段编码由 apply_patch 校验。 */
    bool allows_action(const Action&) const;
};
/** 判断旧草稿能否继续使用。比较完整存储和运行选择，允许同一设备在两种已知连接之间切换。 */
bool same_save_baseline(const Snapshot&, const Snapshot&);
/** 验收开始前核对当前生效的用户配置、档位和运行值，确保临时修改后能按原选择恢复。 */
void validate_active_profile(const Snapshot&);
/** 校验两份捕获的连接方式、设备身份、能力及原始板载数据。 */
void validate_captures(const Snapshot& wired, const Snapshot& second);
/** second 为空时，按型号在第一份快照旁读取另一连接或同类连接重连后的快照。 */
Evidence read_evidence(const std::filesystem::path& wired, const std::filesystem::path& second,
                       const std::filesystem::path& acceptance);
struct Device {
    virtual ~Device() = default;
    virtual Snapshot read() = 0;
    virtual void write_sector(std::uint16_t sector, const Bytes&) = 0;
    virtual void write_profile_directory(const Bytes&) = 0;
    virtual void activate(std::uint16_t sector, std::optional<std::uint8_t> dpi_index) = 0;
    virtual bool conflicts_running() = 0;
    // 不确定写入后必须建立新会话，旧句柄和旧响应不能用于确认持久化结果。
    virtual void reconnect() = 0;
};
/** 切换已保存的板载配置或档位并读回核实。指定档位时，菜单所示的配置须仍在生效。 */
Snapshot switch_onboard_runtime(Device&, const Snapshot&, const Evidence&, std::uint16_t sector,
                               std::optional<std::uint8_t> slot, bool allow_mode_switch = false);
struct BackupStore {
    virtual ~BackupStore() = default;
    virtual std::filesystem::path persist(const Snapshot&) = 0;
};
enum class SaveState { unchanged, success, failed, persisted_activation_failed, uncertain };
struct SaveResult {
    SaveState state;
    std::string detail;
    std::filesystem::path backup;
    // 仅在事务验证成功或原配置已一致时携带真实读回；界面用它替换草稿基准。
    std::optional<Snapshot> verified_snapshot = {};
    // 新建失败但读回确认停用页已被副本替换，目录仍是原始内容。
    bool inactive_profile_changed = false;
};
class ConfigService {
    Device& device_;
    BackupStore& backups_;
    SaveResult transact(const Snapshot&, const Snapshot&, const Evidence&, std::uint16_t,
                        bool allow_mode_switch, std::optional<std::uint8_t>, bool restoring = false);
public:
    ConfigService(Device& device, BackupStore& backups) : device_(device), backups_(backups) {}
    /**
     * 从 source 复制到空闲槽位并启用，或在未提供 source 时禁用目标槽位。
     * 创建时先读回配置副本，再发布目录；删除生效配置前先验证备用配置已生效。
     */
    SaveResult change_profile(const Snapshot&, const Evidence&, std::uint16_t sector, std::optional<std::uint16_t> source);
    // 每个设备串行调用。前置检查失败抛 Error；开始变更设备后的失败通过 SaveResult
    // 区分持久化与激活状态。base 必须是用户编辑前的原始快照，不能传入已修改草稿。
    SaveResult save(const Snapshot& base, const Patch&, const Evidence&, bool allow_mode_switch = false,
                    std::optional<std::uint8_t> dpi_index = {});
    // 验收专用：只试验一个已核对实体槽位的原生候选动作，不把试验授权当作已验证能力。
    // 编码、左键、备份、一致性及读回保障与普通保存相同；调用方需显式恢复并记录行为结果。
    SaveResult trial_binding(const Snapshot&, std::uint16_t sector, unsigned slot, const Action&, const Evidence&);
    // 显式恢复一个原始配置扇区，允许当前目标 CRC 损坏；不会重建目录或写其他存储区。
    SaveResult restore(const Snapshot& base, const Snapshot& backup, const Evidence&,
                       std::uint16_t sector, bool allow_mode_switch = false);
};
void write_snapshot(const std::filesystem::path&, const Snapshot&, bool exclusive = true);
Snapshot read_snapshot(const std::filesystem::path&);
class FileBackups : public BackupStore {
    std::filesystem::path directory_;
public:
    explicit FileBackups(std::filesystem::path directory) : directory_(std::move(directory)) {}
    std::filesystem::path persist(const Snapshot&) override;
};
}
