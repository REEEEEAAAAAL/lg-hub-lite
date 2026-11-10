#include "lgh/windows.hpp"
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <limits>

namespace lgh {
namespace {
class Handle {
    HANDLE value_;
public:
    explicit Handle(HANDLE value) : value_(value) {}
    ~Handle() { if (value_ && value_ != INVALID_HANDLE_VALUE) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    operator HANDLE() const { return value_; }
};
[[noreturn]] void io_error(const char* operation, DWORD code = GetLastError()) {
    throw Error(code == ERROR_DEVICE_NOT_CONNECTED || code == ERROR_INVALID_HANDLE ? Errc::disconnected : Errc::io,
                std::string(operation) + " (Windows " + std::to_string(code) + ")");
}
class WindowsTransport : public Transport {
    Handle file_;
    std::uint16_t input_size_, output_size_;
    DWORD transfer(bool write, Bytes& buffer, Clock::time_point deadline, const std::atomic_bool& cancel) {
        if (cancel) throw Error(Errc::cancelled, "Cancelled");
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event) io_error("CreateEvent");
        OVERLAPPED operation{};
        operation.hEvent = event;
        DWORD count = 0;
        BOOL done = write ? WriteFile(file_, buffer.data(), static_cast<DWORD>(buffer.size()), &count, &operation)
                          : ReadFile(file_, buffer.data(), static_cast<DWORD>(buffer.size()), &count, &operation);
        if (!done && GetLastError() != ERROR_IO_PENDING) io_error(write ? "WriteFile" : "ReadFile");
        if (!done) {
            for (;;) {
                auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
                if (cancel || remaining <= 0) {
                    // OVERLAPPED 和缓冲区必须活到取消完成；不能 CancelIoEx 后立即离开栈帧。
                    CancelIoEx(file_, &operation);
                    GetOverlappedResult(file_, &operation, &count, TRUE);
                    throw Error(cancel ? Errc::cancelled : Errc::timeout, cancel ? "Cancelled" : "HID I/O timed out");
                }
                auto result = WaitForSingleObject(event, static_cast<DWORD>(std::min<std::int64_t>(remaining, 25)));
                if (result == WAIT_OBJECT_0) break;
                if (result == WAIT_FAILED) {
                    auto error = GetLastError();
                    CancelIoEx(file_, &operation);
                    GetOverlappedResult(file_, &operation, &count, TRUE);
                    io_error("WaitForSingleObject", error);
                }
            }
            if (!GetOverlappedResult(file_, &operation, &count, FALSE)) io_error("GetOverlappedResult");
        }
        return count;
    }
public:
    explicit WindowsTransport(const HidCollection& c)
        : file_(CreateFileW(c.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr)),
          input_size_(c.input_size), output_size_(c.output_size) {
        if (file_ == INVALID_HANDLE_VALUE) io_error("Open HID");
        require(input_size_ >= 20 && output_size_ >= 20 && input_size_ <= 4096 && output_size_ <= 4096,
                "Collection does not support HID++ long reports", Errc::unsupported);
    }
    void send(std::span<const std::uint8_t> report, Clock::time_point deadline, const std::atomic_bool& cancel) override {
        require(report.size() <= output_size_, "HID report too long");
        Bytes buffer(output_size_, 0);
        std::copy(report.begin(), report.end(), buffer.begin());
        require(transfer(true, buffer, deadline, cancel) == buffer.size(), "Short HID write", Errc::io);
    }
    Bytes receive(Clock::time_point deadline, const std::atomic_bool& cancel) override {
        Bytes buffer(input_size_);
        auto size = transfer(false, buffer, deadline, cancel);
        buffer.resize(size);
        return buffer;
    }
    void discard_input() override {
        // 只清理本句柄的输入队列，防止聚焦诊断窗口时的点击被记为下一步测试。
        if(!HidD_FlushQueue(file_)) io_error("Flush HID input queue");
    }
};
}
std::vector<HidCollection> enumerate_hid() {
    GUID guid{};
    HidD_GetHidGuid(&guid);
    auto set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) io_error("SetupDiGetClassDevs");
    struct Cleanup { HDEVINFO set; ~Cleanup() { SetupDiDestroyDeviceInfoList(set); } } cleanup{set};
    std::vector<HidCollection> result;
    for (DWORD index = 0;; ++index) {
        SP_DEVICE_INTERFACE_DATA data{}; data.cbSize = sizeof(data);
        if (!SetupDiEnumDeviceInterfaces(set, nullptr, &guid, index, &data)) {
            if (GetLastError() == ERROR_NO_MORE_ITEMS) break;
            io_error("SetupDiEnumDeviceInterfaces");
        }
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &data, nullptr, 0, &size, nullptr);
        require(size >= sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W), "Invalid HID path size", Errc::io);
        Bytes storage(size);
        auto detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &data, detail, size, nullptr, nullptr)) io_error("HID path");
        Handle file(CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_EXISTING, 0, nullptr));
        if (file == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES attributes{}; attributes.Size = sizeof(attributes);
        if (!HidD_GetAttributes(file, &attributes) || attributes.VendorID != 0x046d) continue;
        PHIDP_PREPARSED_DATA parsed = nullptr;
        if (!HidD_GetPreparsedData(file, &parsed)) continue;
        HIDP_CAPS caps{};
        auto status = HidP_GetCaps(parsed, &caps);
        HidD_FreePreparsedData(parsed);
        if (status != HIDP_STATUS_SUCCESS || caps.UsagePage < 0xff00) continue;
        result.push_back({detail->DevicePath, attributes.VendorID, attributes.ProductID,
                          caps.UsagePage, caps.Usage, caps.InputReportByteLength, caps.OutputReportByteLength});
    }
    return result;
}
std::unique_ptr<Transport> open_hid(const HidCollection& collection) {
    return std::make_unique<WindowsTransport>(collection);
}
}
