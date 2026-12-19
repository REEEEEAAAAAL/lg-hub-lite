#include "lgh/windows.hpp"
#include <windows.h>
#include <setupapi.h>
#include <tlhelp32.h>
#include <cwctype>
#include <hidsdi.h>
#include <hidpi.h>
#include <cfgmgr32.h>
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
    // 先建立短报告接收，再打开长集合，以覆盖重连时的短错误和通知报告。
    std::unique_ptr<WindowsTransport> short_channel_;
    Handle file_;
    std::uint16_t input_size_, output_size_;
    Handle input_event_{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED input_operation_{};
    Bytes input_buffer_;
    DWORD input_count_ = 0;
    enum class InputState { idle, pending, ready } input_state_ = InputState::idle;
    void cancel_input() noexcept {
        if(short_channel_) short_channel_->cancel_input();
        if(input_state_ == InputState::pending) {
            CancelIoEx(file_, &input_operation_);
            DWORD ignored=0;
            GetOverlappedResult(file_, &input_operation_, &ignored, TRUE);
        }
        input_state_=InputState::idle;
    }
    DWORD transfer(Bytes& buffer, Clock::time_point deadline, const std::atomic_bool& cancel) {
        Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!event) io_error("CreateEvent");
        OVERLAPPED operation{};
        operation.hEvent = event;
        DWORD count = 0;
        // WriteFile 可以同步完成。在提交前核对截止时间，不能只检查异步等待阶段。
        if (cancel) throw Error(Errc::cancelled, "Cancelled");
        if (Clock::now() >= deadline) throw Error(Errc::timeout, "HID write expired");
        BOOL done = WriteFile(file_, buffer.data(), static_cast<DWORD>(buffer.size()), &count, &operation);
        if (!done && GetLastError() != ERROR_IO_PENDING) io_error("WriteFile");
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
    void prepare_local() {
        if (input_state_ == InputState::pending) {
            DWORD count = 0;
            if (GetOverlappedResult(file_, &input_operation_, &count, FALSE)) {
                input_count_ = count;
                input_state_ = InputState::ready;
                return;
            }
            const auto error = GetLastError();
            if (error == ERROR_IO_INCOMPLETE) return;
            // 发起挂起 ReadFile 的线程退出时，Windows 会以 ERROR_OPERATION_ABORTED 取消该 IRP；
            // 在发送下次请求前重新发起接收，避免后续读回直接报错。
            input_state_ = InputState::idle;
            if (error != ERROR_OPERATION_ABORTED) io_error("Complete HID input", error);
        }
        if (input_state_ != InputState::idle) return;
        ResetEvent(input_event_);
        input_operation_={}; input_operation_.hEvent=input_event_;
        input_buffer_.assign(input_size_,0); input_count_=0;
        auto done=ReadFile(file_,input_buffer_.data(),input_size_,&input_count_,&input_operation_);
        if(done) input_state_=InputState::ready;
        else if(GetLastError()==ERROR_IO_PENDING) input_state_=InputState::pending;
        else io_error("Begin HID receive");
    }
    Bytes consume_local() {
        if(input_state_==InputState::pending && !GetOverlappedResult(file_,&input_operation_,&input_count_,FALSE)) {
            auto error=GetLastError(); input_state_=InputState::idle; io_error("Complete HID input",error);
        }
        Bytes result(input_buffer_.begin(),input_buffer_.begin()+input_count_);
        input_state_=InputState::idle;
        prepare_local();
        return result;
    }
public:
    explicit WindowsTransport(const HidCollection& c,const HidCollection* short_collection=nullptr)
        : short_channel_(short_collection ? std::make_unique<WindowsTransport>(*short_collection) : nullptr),
          file_(CreateFileW(c.path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr)),
          input_size_(c.input_size), output_size_(c.output_size) {
        if (file_ == INVALID_HANDLE_VALUE) io_error("Open HID");
        if (!input_event_) io_error("Create input event");
        require(input_size_ >= 7 && output_size_ >= 7 && input_size_ <= 4096 && output_size_ <= 4096,
                "Collection does not support HID++ reports", Errc::unsupported);
        if(input_size_==7) prepare_local();
    }
    ~WindowsTransport() override {
        // 持久接收的 OVERLAPPED、事件和缓冲区必须在取消完成后才能销毁。
        cancel_input();
    }
    void prepare_receive() override {
        // 接收器的错误响应可能走短集合；短/长集合都保持接收。
        // 两个通道已按同一 USB 接口配对，回复仍由协议层检查设备索引和请求标识。
        if(short_channel_) short_channel_->prepare_local();
        prepare_local();
    }
    void send(std::span<const std::uint8_t> report, Clock::time_point deadline, const std::atomic_bool& cancel) override {
        require(report.size() <= output_size_, "HID report too long");
        Bytes buffer(output_size_, 0);
        std::copy(report.begin(), report.end(), buffer.begin());
        require(transfer(buffer, deadline, cancel) == buffer.size(), "Short HID write", Errc::io);
    }
    Bytes receive(Clock::time_point deadline, const std::atomic_bool& cancel) override {
        prepare_receive();
        const std::array<HANDLE,2> events{input_event_,short_channel_ ? static_cast<HANDLE>(short_channel_->input_event_) : nullptr};
        const DWORD count=short_channel_ ? 2:1;
        for(;;) {
            const auto remaining=std::chrono::duration_cast<std::chrono::milliseconds>(deadline-Clock::now()).count();
            if(cancel || remaining<=0) {
                cancel_input();
                throw Error(cancel ? Errc::cancelled : Errc::timeout,cancel ? "Cancelled" : "HID I/O timed out");
            }
            if(input_state_==InputState::ready) return consume_local();
            if(short_channel_ && short_channel_->input_state_==InputState::ready) return short_channel_->consume_local();
            auto result=WaitForMultipleObjects(count,events.data(),FALSE,static_cast<DWORD>(std::min<std::int64_t>(remaining,25)));
            if(result==WAIT_FAILED) {
                auto error=GetLastError(); cancel_input(); io_error("Wait for HID input",error);
            }
            if(result==WAIT_OBJECT_0) return consume_local();
            if(short_channel_ && result==WAIT_OBJECT_0+1) return short_channel_->consume_local();
        }
    }
    void discard_input() override {
        // 只清理本句柄的输入队列，防止聚焦诊断窗口时的点击被记为下一步测试。
        cancel_input();
        if(!HidD_FlushQueue(file_)) io_error("Flush HID input queue");
        if(short_channel_ && !HidD_FlushQueue(short_channel_->file_)) io_error("Flush short HID input queue");
        prepare_receive();
    }
};
}
/** 查询瞬时进程列表，失败时报告错误。事务仍须用实际设备读回检测外部更改。 */
bool conflicting_tools_running() {
    auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    require(snapshot != INVALID_HANDLE_VALUE, "Cannot inspect conflicting processes", Errc::io);
    struct Close { HANDLE handle; ~Close() { CloseHandle(handle); } } close{snapshot};
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    require(Process32FirstW(snapshot, &entry) != FALSE, "Cannot enumerate processes", Errc::io);
    do {
        std::wstring name(entry.szExeFile);
        std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (name == L"lghub.exe" || name == L"lghub_agent.exe" || name == L"lghub_system_tray.exe" ||
            name == L"onboardmemorymanager.exe" || name == L"omm.exe" || name == L"lcore.exe") return true;
    } while (Process32NextW(snapshot, &entry));
    require(GetLastError() == ERROR_NO_MORE_FILES, "Incomplete process enumeration", Errc::io);
    return false;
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
        SP_DEVINFO_DATA device_info{}; device_info.cbSize=sizeof(device_info);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &data, detail, size, nullptr, &device_info)) io_error("HID path");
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
        DEVINST parent=0;
        std::array<wchar_t,MAX_DEVICE_ID_LEN> interface_id{};
        require(CM_Get_Parent(&parent,device_info.DevInst,0)==CR_SUCCESS &&
                CM_Get_Device_IDW(parent,interface_id.data(),static_cast<ULONG>(interface_id.size()),0)==CR_SUCCESS,
                "Cannot identify HID collection parent",Errc::io);
        result.push_back({detail->DevicePath, attributes.VendorID, attributes.ProductID,
                          caps.UsagePage, caps.Usage, caps.InputReportByteLength, caps.OutputReportByteLength,interface_id.data()});
    }
    return result;
}
std::unique_ptr<Transport> open_hid(const HidCollection& collection) {
    require(collection.input_size>=20 && collection.output_size>=20,"Select the long HID++ collection",Errc::unsupported);
    const auto short_collection=find_short_collection(collection,enumerate_hid());
    require(collection.pid!=0xc547 || short_collection.has_value(),"Receiver short HID collection is missing",Errc::unsupported);
    return std::make_unique<WindowsTransport>(collection,short_collection ? &*short_collection : nullptr);
}

std::optional<Connection> mouse_usb_connection(std::uint16_t vid, std::uint16_t pid) {
    if (vid != 0x046d) return {};
    if (mouse_model(pid)) return Connection::wired;
    // 共享接收器可能配对多种设备，只用作探测入口。具体型号由鼠标的 0x0003 应答决定。
    switch (pid) {
    case 0xc539: case 0xc53a: case 0xc53d: case 0xc53f:
    case 0xc541: case 0xc545: case 0xc547: case 0xc54d:
        return Connection::wireless;
    default:
        // 允许探测未收录的有线罗技 HID++ 鼠标（0xc0xx–0xcfxx，排除 0xc5xx 接收器段），
        // 随后在 HID++ 握手阶段根据 0x0003/0x2201/0x8100 过滤键盘、耳机与不兼容型号。
        return (pid >= 0xc000 && pid <= 0xcfff && (pid & 0xff00) != 0xc500)
            ? std::optional(Connection::wired)
            : std::nullopt;
    }
}

std::optional<HidCollection> find_short_collection(const HidCollection& selected,const std::vector<HidCollection>& all) {
    require(!selected.interface_id.empty(),"Missing HID parent identity",Errc::unsupported);
    std::optional<HidCollection> result;
    for(const auto& candidate:all) {
        if(candidate.path==selected.path || candidate.vid!=selected.vid || candidate.pid!=selected.pid ||
           candidate.usage_page!=selected.usage_page || candidate.interface_id!=selected.interface_id ||
           candidate.input_size!=7 || candidate.output_size!=7) continue;
        require(!result,"Ambiguous short HID collection",Errc::unsupported);
        result=candidate;
    }
    return result;
}
std::wstring physical_hid_device(const std::wstring& path) {
    // Raw Input 的系统鼠标/键盘集合与厂商集合属于不同接口，向上找到同一物理 USB 设备。
    std::wstring instance=path;
    require(instance.starts_with(L"\\\\?\\"),"Unexpected HID interface path",Errc::unsupported);
    instance.erase(0,4);
    auto suffix=instance.rfind(L"#{"); require(suffix!=std::wstring::npos,"Unexpected HID interface suffix");
    instance.resize(suffix); std::replace(instance.begin(),instance.end(),L'#',L'\\');
    DEVINST node=0;
    require(CM_Locate_DevNodeW(&node,instance.data(),CM_LOCATE_DEVNODE_NORMAL)==CR_SUCCESS,"Cannot locate raw HID device",Errc::io);
    for(unsigned depth=0;depth<16;++depth) {
        std::array<wchar_t,MAX_DEVICE_ID_LEN> buffer{};
        require(CM_Get_Device_IDW(node,buffer.data(),static_cast<ULONG>(buffer.size()),0)==CR_SUCCESS,"Cannot read raw HID parent",Errc::io);
        std::wstring id(buffer.data());
        auto slash=id.find(L'\\',4);
        if(id.starts_with(L"USB\\VID_") && id.substr(0,slash).find(L"&MI_")==std::wstring::npos) return id;
        DEVINST parent=0;
        if(CM_Get_Parent(&parent,node,0)!=CR_SUCCESS) break;
        node=parent;
    }
    throw Error(Errc::unsupported,"Raw HID device is not on the selected USB device");
}
}
