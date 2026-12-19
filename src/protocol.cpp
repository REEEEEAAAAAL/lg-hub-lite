#include "lgh/core.hpp"
#include <algorithm>
#include <bit>

namespace lgh {
void require(bool condition, const std::string& text, Errc code) {
    if (!condition) throw Error(code, text);
}
std::uint16_t be16(std::span<const std::uint8_t> data, std::size_t offset) {
    require(offset + 1 < data.size(), "Truncated 16-bit field", Errc::protocol);
    return static_cast<std::uint16_t>((data[offset] << 8) | data[offset + 1]);
}
Bytes Protocol::call(std::uint8_t feature, std::uint8_t function, std::span<const std::uint8_t> args,
                     std::chrono::milliseconds timeout, const std::atomic_bool* cancel) {
    require(args.size() <= 16 && function <= 15, "Invalid HID++ request");
    require(usable_, "HID++ session requires reconnect after interrupted I/O", Errc::disconnected);
    static const std::atomic_bool never_cancel{false};
    const auto& stop = cancel ? *cancel : never_cancel;
    if (stop) throw Error(Errc::cancelled, "Cancelled");
    if (timeout <= std::chrono::milliseconds::zero()) throw Error(Errc::timeout, "HID++ request expired");
    const auto start = Clock::now();
    require(timeout <= std::chrono::duration_cast<std::chrono::milliseconds>(Clock::time_point::max() - start),
            "HID++ timeout exceeds clock range");
    const auto deadline = start + timeout;
    // 使用用户态软件 ID 8..15，避开驱动常用的 1；轮换以区分延迟响应。
    const auto address = static_cast<std::uint8_t>((function << 4) | next_id_);
    next_id_ = static_cast<std::uint8_t>(next_id_ == 15 ? 8 : next_id_ + 1);
    Bytes request(20, 0);
    request[0] = 0x11; request[1] = device_; request[2] = feature; request[3] = address;
    std::copy(args.begin(), args.end(), request.begin() + 4);
    const auto context = "HID++ device=" + std::to_string(device_) + " feature=" + std::to_string(feature) +
                         " function=" + std::to_string(function) + ": ";
    try {
        // Windows HID 的首条接收须先就绪，再发请求；不能依赖回复到达后的临时 ReadFile。
        transport_.prepare_receive();
        // 调度暂停或取消可能发生在准备接收期间。此时不能再把过期的命令交给设备。
        if (stop) throw Error(Errc::cancelled, "Cancelled");
        if (Clock::now() >= deadline) throw Error(Errc::timeout, "HID++ request expired");
        transport_.send(request, deadline, stop);
    }
    catch (const Error& e) { usable_ = false; throw Error(e.code, context + e.what()); }
    catch (...) { usable_ = false; throw; }
    while (Clock::now() < deadline) {
        if (stop) { usable_ = false; throw Error(Errc::cancelled, "Cancelled"); }
        Bytes response;
        try { response = transport_.receive(deadline, stop); }
        catch (const Error& e) { usable_ = false; throw Error(e.code, context + e.what()); }
        catch (...) { usable_ = false; throw; }
        if (response.size() < 4 || (response[0] != 0x10 && response[0] != 0x11) || response[1] != device_)
            continue;
        const bool error = response.size() >= 5 && (response[2] == 0xff || response[2] == 0x8f) &&
                           response[3] == feature && response[4] == address;
        if (!error && (response[2] != feature || response[3] != address)) continue;
        // 一旦报头已匹配当前命令，残缺的应答或错误帧都不能当作无关通知跳过。
        const std::size_t size = response[0] == 0x10 ? 7 : 20;
        if (response.size() < size) { usable_ = false; throw Error(Errc::protocol, context + "Truncated HID++ response"); }
        if (error) {
            // HID++ 1.0 的 UNKNOWN_DEVICE 表示接收器当前无法路由到鼠标，
            // 常见于休眠/重连。让调用方重新建立会话，不能自动重发写命令。
            if(response[2]==0x8f && response[5]==8) {
                usable_=false;
                throw Error(Errc::disconnected,context+"目标鼠标暂不可用，请移动鼠标唤醒或等待重连后重新读取");
            }
            throw Error(Errc::protocol, context + (response[2]==0x8f ? "HID++ 1.0 error " : "HID++ 2.0 error ") + std::to_string(response[5]));
        }
        return Bytes(response.begin() + 4, response.begin() + static_cast<std::ptrdiff_t>(size));
    }
    // 超时后响应可能仍在设备/驱动队列中；禁止继续使用会话直至关闭句柄并重连。
    usable_ = false;
    throw Error(Errc::timeout, "HID++ response timed out");
}
std::uint8_t Protocol::feature(std::uint16_t id) {
    const std::array<std::uint8_t, 2> args{static_cast<std::uint8_t>(id >> 8), static_cast<std::uint8_t>(id)};
    return call(0, 0, args).at(0);
}
Bytes read_memory_sector(Protocol& protocol, std::uint8_t feature, std::uint16_t sector, std::uint16_t size) {
    require(feature && size >= 16 && size <= 4096, "Unsafe sector geometry", Errc::unsupported);
    Bytes data(size);
    for (unsigned offset = 0; offset < size; offset += 16) {
        // 固件拒绝跨末尾的读取，255 字节扇区最后一次从 239 开始，覆盖前一块的末字节。
        auto start = std::min<unsigned>(offset, size - 16);
        std::array<std::uint8_t, 4> args{static_cast<std::uint8_t>(sector >> 8), static_cast<std::uint8_t>(sector),
                                       static_cast<std::uint8_t>(start >> 8), static_cast<std::uint8_t>(start)};
        auto reply = protocol.call(feature, 5, args);
        require(reply.size() == 16, "Short sector response", Errc::protocol);
        // 末块会再次读取已返回过的字节。两份不一致时不能用后一次覆盖前一次，
        // 否则恰好通过 CRC 的拼接数据可能被误用作写入基准或备份。
        require(std::equal(data.begin() + start, data.begin() + offset, reply.begin()),
                "Inconsistent overlapping sector reads", Errc::protocol);
        std::copy(reply.begin(), reply.end(), data.begin() + start);
    }
    return data;
}
void write_memory_sector(Protocol& protocol, std::uint8_t feature, std::uint16_t sector, const Bytes& data) {
    require(feature && sector <= 16 && (data.size() == 255 || data.size() == 256) && valid_crc(data),
            "Invalid sector write");
    const auto size = static_cast<std::uint16_t>(data.size());
    std::array<std::uint8_t, 6> start{static_cast<std::uint8_t>(sector >> 8), static_cast<std::uint8_t>(sector),
                                    0, 0, static_cast<std::uint8_t>(size >> 8), static_cast<std::uint8_t>(size)};
    protocol.call(feature, 6, start);
    for (std::size_t offset = 0; offset < data.size(); offset += 16) {
        // write-start 限定实际长度。末块仅传剩余数据，call() 补零，禁止越界读取源缓冲区。
        auto count = std::min<std::size_t>(16, data.size() - offset);
        protocol.call(feature, 7, std::span(data).subspan(offset, count));
    }
    protocol.call(feature, 8);
}
std::optional<unsigned> Protocol::observe_button(const ButtonInfo& info, unsigned seconds, bool enable_reports,
                                                 const std::function<void()>& ready, const std::atomic_bool& cancel) {
    require(seconds > 0 && seconds <= 60, "Observation duration must be 1..60 seconds");
    require(info.feature && info.count && info.count <= 16, "Invalid physical button metadata");
    if (cancel) throw Error(Errc::cancelled, "Cancelled");
    // 开始命令的回复与按键通知共用输入队列。先完成命令，再清除准备阶段的点击，最后提示用户。
    if (enable_reports) {
        try { call(info.feature, 1); }
        catch (const Error& e) {
            throw Error(e.code, std::string("未确认按键报告已开启，请重新连接或开关鼠标后再检测。") + e.what());
        }
    }
    std::optional<unsigned> bit;
    std::exception_ptr failure;
    try {
        transport_.discard_input();
        // 等待开启应答时用户可能已关闭引导窗口。跳过提示，仍须走下面的关闭报告流程。
        if (cancel) throw Error(Errc::cancelled, "Cancelled");
        ready();
        const auto deadline = Clock::now() + std::chrono::seconds(seconds);
        ButtonPressTracker tracker;
        while (!bit && Clock::now() < deadline) {
            Bytes report;
            try { report = transport_.receive(deadline, cancel); }
            catch (const Error& e) { if (e.code == Errc::timeout) break; throw; }
            if (auto held = decode_button_event(report, device_, info.feature, info.count))
                bit = tracker.observe(*held);
        }
    } catch (...) { failure = std::current_exception(); }
    // 取消只中断接收；超时、多键、关闭窗口等路径都要等停止报告的应答。
    if (enable_reports) {
        try { call(info.feature, 2); }
        catch (const Error& e) {
            throw Error(e.code, std::string("未确认按键报告已关闭，请重新连接或开关鼠标后再检测。") + e.what());
        }
    }
    if (failure) std::rethrow_exception(failure);
    return bit;
}
ButtonInfo read_button_info(Protocol& protocol) {
    auto feature=protocol.feature(0x8110);
    require(feature!=0,"Physical button state feature 0x8110 is unavailable",Errc::unsupported);
    auto count=protocol.call(feature,0).at(0);
    require(count>0 && count<=16,"Unsupported physical button count",Errc::unsupported);
    auto mapping=protocol.call(feature,3);
    require(mapping.size()>=count,"Truncated host button map",Errc::protocol);
    mapping.resize(count);
    return {feature,count,std::move(mapping)};
}
std::optional<std::uint16_t> decode_button_event(std::span<const std::uint8_t> report,std::uint8_t device,
                                               std::uint8_t feature,std::uint8_t count) {
    require(count>0 && count<=16,"Invalid physical button count");
    if(report.size()<4 || report[0]!=0x11 || report[1]!=device || report[2]!=feature || report[3]!=0) return {};
    require(report.size()>=20,"Truncated physical button event",Errc::protocol);
    auto bits=be16(report,4);
    require((static_cast<unsigned>(bits)>>count)==0,"Button event exceeds advertised count",Errc::unsupported);
    return bits;
}
std::optional<unsigned> ButtonPressTracker::observe(std::uint16_t held) {
    if(!held) { auto completed=pressed_; pressed_.reset(); return completed; }
    require(std::popcount(held)==1,"Multiple buttons held; repeat this step",Errc::conflict);
    auto bit=static_cast<unsigned>(std::countr_zero(held));
    require(!pressed_ || *pressed_==bit,"Different button before release; repeat this step",Errc::conflict);
    pressed_=bit;
    return {};
}
}
