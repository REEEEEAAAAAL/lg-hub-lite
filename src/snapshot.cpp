#include "lgh/core.hpp"
#include <algorithm>
#include <fstream>
#include <random>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace lgh {
namespace {
void put16(Bytes& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v >> 8)); b.push_back(static_cast<std::uint8_t>(v));
}
void put_blob(Bytes& b, std::span<const std::uint8_t> value) {
    require(value.size() <= 65535, "Snapshot field too large");
    put16(b, static_cast<std::uint16_t>(value.size())); b.insert(b.end(), value.begin(), value.end());
}
class Reader {
    std::span<const std::uint8_t> bytes_;
    std::size_t offset_ = 0;
public:
    explicit Reader(std::span<const std::uint8_t> b) : bytes_(b) {}
    std::uint8_t byte() {
        require(offset_ < bytes_.size(), "Truncated snapshot"); return bytes_[offset_++];
    }
    std::uint16_t word() {
        auto value = be16(bytes_, offset_); offset_ += 2; return value;
    }
    Bytes blob(std::size_t limit) {
        auto size = word();
        require(size <= limit && offset_ + size <= bytes_.size(), "Invalid snapshot field length");
        Bytes result(bytes_.begin() + static_cast<std::ptrdiff_t>(offset_),
                     bytes_.begin() + static_cast<std::ptrdiff_t>(offset_ + size));
        offset_ += size; return result;
    }
    bool finished() const { return offset_ == bytes_.size(); }
};
Bytes serialize(const Snapshot& s) {
    Bytes b{'L','G','H','S','N','A','P',1};
    put_blob(b, std::span(reinterpret_cast<const std::uint8_t*>(s.identity.name.data()), s.identity.name.size()));
    put_blob(b, s.identity.unit_id); put_blob(b, s.identity.model_id); put_blob(b, s.identity.firmware);
    b.push_back(static_cast<std::uint8_t>(s.connection));
    put_blob(b, s.caps.descriptor);
    require(s.caps.dpi_values.size() <= 16, "Too many DPI capabilities");
    b.push_back(static_cast<std::uint8_t>(s.caps.dpi_values.size()));
    for (auto dpi : s.caps.dpi_values) put16(b, dpi);
    put16(b, s.caps.dpi_step); b.push_back(s.caps.rate_mask);
    b.insert(b.end(), s.protocol_version.begin(), s.protocol_version.end());
    require(s.feature_indices.size() <= 255, "Too many features");
    b.push_back(static_cast<std::uint8_t>(s.feature_indices.size()));
    for (auto [id, index] : s.feature_indices) { put16(b, id); b.push_back(index); }
    b.insert(b.end(), {s.mode, s.active_sector, s.dpi_index, s.rate_ms}); put16(b, s.current_dpi);
    require(s.sectors.size() <= 17, "Too many sectors");
    b.push_back(static_cast<std::uint8_t>(s.sectors.size()));
    for (const auto& [id, data] : s.sectors) { put16(b, id); put_blob(b, data); }
    auto crc = crc16(b); put16(b, crc);
    return b;
}
// 备份采用 CREATE_NEW / O_EXCL，写完同步落盘；失败文件不能被报告为可用备份。
void durable_write(const std::filesystem::path& path, const Bytes& bytes, bool exclusive) {
#ifdef _WIN32
    auto file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            exclusive ? CREATE_NEW : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(file != INVALID_HANDLE_VALUE, "Cannot create snapshot/backup file", Errc::backup);
    DWORD written = 0;
    auto ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    auto flushed = ok && written == bytes.size() && FlushFileBuffers(file);
    auto closed = CloseHandle(file);
    require(flushed && closed, "Cannot flush snapshot/backup file", Errc::backup);
#else
    auto fd = ::open(path.c_str(), O_WRONLY | O_CREAT | (exclusive ? O_EXCL : O_TRUNC), 0600);
    require(fd >= 0, "Cannot create snapshot/backup file", Errc::backup);
    auto written = ::write(fd, bytes.data(), bytes.size());
    auto flushed = written == static_cast<ssize_t>(bytes.size()) && ::fsync(fd) == 0;
    auto closed = ::close(fd);
    require(flushed && closed == 0, "Cannot flush snapshot/backup file", Errc::backup);
#endif
}
}
void write_snapshot(const std::filesystem::path& path, const Snapshot& snapshot, bool exclusive) {
    auto bytes = serialize(snapshot);
    durable_write(path, bytes, exclusive);
    require(read_snapshot(path) == snapshot, "Snapshot disk verification failed", Errc::backup);
}
Snapshot read_snapshot(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    require(file.good(), "Cannot open snapshot");
    auto size = file.tellg();
    require(size >= 10 && size <= 1024 * 1024, "Invalid snapshot size");
    file.seekg(0);
    Bytes bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    require(file.good() && valid_crc(bytes), "Snapshot is incomplete or corrupt");
    const Bytes magic{'L','G','H','S','N','A','P',1};
    require(std::equal(magic.begin(), magic.end(), bytes.begin()), "Unsupported snapshot version");
    Reader r{std::span(bytes).subspan(8, bytes.size() - 10)};
    Snapshot s;
    auto name = r.blob(128); s.identity.name.assign(name.begin(), name.end());
    s.identity.unit_id = r.blob(4); s.identity.model_id = r.blob(6); s.identity.firmware = r.blob(256);
    auto connection = r.byte();
    require(connection == 1 || connection == 2, "Invalid snapshot connection");
    s.connection = static_cast<Connection>(connection);
    s.caps.descriptor = r.blob(16);
    auto count = r.byte(); require(count <= 16, "Invalid DPI count");
    for (unsigned i = 0; i < count; ++i) s.caps.dpi_values.push_back(r.word());
    s.caps.dpi_step = r.word(); s.caps.rate_mask = r.byte();
    s.protocol_version = {r.byte(), r.byte()};
    count = r.byte();
    for (unsigned i = 0; i < count; ++i) {
        auto id = r.word(); auto index = r.byte();
        require(s.feature_indices.emplace(id, index).second, "Duplicate feature");
    }
    s.mode = r.byte(); s.active_sector = r.byte(); s.dpi_index = r.byte(); s.rate_ms = r.byte();
    s.current_dpi = r.word();
    count = r.byte(); require(count <= 17, "Invalid sector count");
    for (unsigned i = 0; i < count; ++i) {
        auto id = r.word(); auto data = r.blob(4096);
        require(s.sectors.emplace(id, std::move(data)).second, "Duplicate sector");
    }
    require(r.finished(), "Unexpected snapshot trailing data");
    return s;
}
std::filesystem::path FileBackups::persist(const Snapshot& snapshot) {
    try {
        std::filesystem::create_directories(directory_);
        std::random_device random;
        auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
        auto path = directory_ / (std::to_string(stamp) + "-" + std::to_string(random()) + ".lghbackup");
        write_snapshot(path, snapshot);
        return path;
    } catch (const std::exception& e) {
        throw Error(Errc::backup, std::string("Backup failed; device not written: ") + e.what());
    }
}
}
