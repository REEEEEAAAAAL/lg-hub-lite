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
    transport_.send(request, deadline, stop);
    while (Clock::now() < deadline) {
        if (stop) throw Error(Errc::cancelled, "Cancelled");
        auto response = transport_.receive(deadline, stop);
        if (response.size() < 7 || (response[0] != 0x10 && response[0] != 0x11) || response[1] != device_)
            continue;
        if ((response[2] == 0xff || response[2] == 0x8f) && response[3] == feature && response[4] == address)
            throw Error(Errc::protocol, "HID++ device error " + std::to_string(response[5]));
        if (response[2] != feature || response[3] != address) continue;
        const std::size_t size = response[0] == 0x10 ? 7 : 20;
        require(response.size() >= size, "Truncated HID++ response", Errc::protocol);
        return Bytes(response.begin() + 4, response.begin() + static_cast<std::ptrdiff_t>(size));
    }
    throw Error(Errc::timeout, "HID++ response timed out");
}
std::uint8_t Protocol::feature(std::uint16_t id) {
    const std::array<std::uint8_t, 2> args{static_cast<std::uint8_t>(id >> 8), static_cast<std::uint8_t>(id)};
    return call(0, 0, args).at(0);
}
}
