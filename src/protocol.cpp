#include "lgh/core.hpp"
#include <algorithm>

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
    const auto deadline = Clock::now() + timeout;
    // 软件 ID 轮换，避免前一个超时请求的延迟响应直接匹配下一个同类请求。
    const auto address = static_cast<std::uint8_t>((function << 4) | next_id_);
    next_id_ = static_cast<std::uint8_t>(next_id_ % 15 + 1);
    Bytes request(20, 0);
    request[0] = 0x11; request[1] = device_; request[2] = feature; request[3] = address;
    std::copy(args.begin(), args.end(), request.begin() + 4);
    const auto context = "HID++ device=" + std::to_string(device_) + " feature=" + std::to_string(feature) +
                         " function=" + std::to_string(function) + ": ";
    try { transport_.send(request, deadline, stop); }
    catch (const Error& e) { usable_ = false; throw Error(e.code, context + e.what()); }
    catch (...) { usable_ = false; throw; }
    while (Clock::now() < deadline) {
        if (stop) { usable_ = false; throw Error(Errc::cancelled, "Cancelled"); }
        Bytes response;
        try { response = transport_.receive(deadline, stop); }
        catch (const Error& e) { usable_ = false; throw Error(e.code, context + e.what()); }
        catch (...) { usable_ = false; throw; }
        if (response.size() < 7 || (response[0] != 0x10 && response[0] != 0x11) || response[1] != device_)
            continue;
        if ((response[2] == 0xff || response[2] == 0x8f) && response[3] == feature && response[4] == address)
            throw Error(Errc::protocol, "HID++ device error " + std::to_string(response[5]));
        if (response[2] != feature || response[3] != address) continue;
        const std::size_t size = response[0] == 0x10 ? 7 : 20;
        if (response.size() < size) { usable_ = false; throw Error(Errc::protocol, "Truncated HID++ response"); }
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
        std::copy(reply.begin(), reply.end(), data.begin() + start);
    }
    return data;
}
void write_memory_sector(Protocol& protocol, std::uint8_t feature, std::uint16_t sector, const Bytes& data) {
    require(feature && sector > 0 && sector <= 16 && (data.size() == 255 || data.size() == 256) && valid_crc(data),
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
}
