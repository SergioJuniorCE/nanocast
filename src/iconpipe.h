// Framing for the icon helper pipe: one type byte, 4-byte little-endian payload length, payload bytes.
// Requests carry a UTF-8 shell parsing name and pixel size; replies carry raw premultiplied BGRA pixels
// or a failure code. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace iconpipe {

enum class Type : uint8_t {
    Request = 1,
    Icon = 2,
    Failed = 3,
};

constexpr size_t kHeaderSize = 5;
constexpr uint32_t kMaxDim = 512;
constexpr uint32_t kMaxNameBytes = 16u * 1024;
constexpr size_t kMaxPayload = (size_t)kMaxDim * kMaxDim * 4 + 8;

struct Frame {
    Type type = Type::Request;
    std::string payload;
};

struct Request {
    std::wstring name;
    uint32_t size = 0;
};

inline bool validType(uint8_t value) {
    return value >= (uint8_t)Type::Request && value <= (uint8_t)Type::Failed;
}

inline uint32_t read32(const char* p) {
    const auto* b = reinterpret_cast<const unsigned char*>(p);
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

inline void write32(char* p, uint32_t value) {
    p[0] = (char)(value & 0xFF);
    p[1] = (char)((value >> 8) & 0xFF);
    p[2] = (char)((value >> 16) & 0xFF);
    p[3] = (char)((value >> 24) & 0xFF);
}

inline std::string encode(Type type, std::string_view payload) {
    std::string out;
    out.resize(kHeaderSize + payload.size());
    out[0] = (char)(uint8_t)type;
    write32(out.data() + 1, (uint32_t)payload.size());
    if (!payload.empty()) out.replace(kHeaderSize, payload.size(), payload.data(), payload.size());
    return out;
}

inline std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out((size_t)size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size, nullptr, nullptr);
    return out;
}

inline std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0);
    if (size <= 0) return {};
    std::wstring out((size_t)size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), (int)text.size(), out.data(), size);
    return out;
}

inline bool encodeRequest(const std::wstring& name, uint32_t size, std::string& out) {
    if (name.empty() || size == 0 || size > kMaxDim) return false;
    const std::string text = utf8(name);
    if (text.empty() || text.size() > kMaxNameBytes) return false;
    std::string payload(4 + text.size(), '\0');
    write32(payload.data(), size);
    payload.replace(4, text.size(), text);
    out = encode(Type::Request, payload);
    return true;
}

inline bool decodeRequest(const Frame& frame, Request& request) {
    if (frame.type != Type::Request || frame.payload.size() < 5 || frame.payload.size() > 4 + kMaxNameBytes)
        return false;
    const uint32_t size = read32(frame.payload.data());
    if (size == 0 || size > kMaxDim) return false;
    request.name = wide(frame.payload.substr(4));
    request.size = size;
    return !request.name.empty();
}

inline std::string encodeIcon(uint32_t width, uint32_t height, const void* pixels, size_t bytes) {
    if (width == 0 || height == 0 || width > kMaxDim || height > kMaxDim) return {};
    const size_t expected = (size_t)width * height * 4;
    if (bytes != expected || (!pixels && bytes)) return {};
    std::string payload(8 + bytes, '\0');
    write32(payload.data(), width);
    write32(payload.data() + 4, height);
    if (bytes) memcpy(payload.data() + 8, pixels, bytes);
    return encode(Type::Icon, payload);
}

inline bool decodeIcon(const Frame& frame, uint32_t& width, uint32_t& height, const char*& pixels, size_t& bytes) {
    if (frame.type != Type::Icon || frame.payload.size() < 8) return false;
    width = read32(frame.payload.data());
    height = read32(frame.payload.data() + 4);
    if (width == 0 || height == 0 || width > kMaxDim || height > kMaxDim) return false;
    bytes = (size_t)width * height * 4;
    if (frame.payload.size() != 8 + bytes) return false;
    pixels = frame.payload.data() + 8;
    return true;
}

inline std::string encodeFailed(uint32_t code) {
    char payload[4];
    write32(payload, code);
    return encode(Type::Failed, std::string_view(payload, sizeof payload));
}

inline bool decodeFailed(const Frame& frame, uint32_t& code) {
    if (frame.type != Type::Failed || frame.payload.size() != 4) return false;
    code = read32(frame.payload.data());
    return true;
}

// Incremental decoder: callers append bytes from ReadFile and pull complete frames.
class Parser {
public:
    // 1: frame filled, 0: need more bytes, -1: malformed framing (failed() stays true)
    int next(Frame& frame) {
        if (failed_) return -1;
        if (buffer_.size() - offset_ < kHeaderSize) return 0;
        const auto* p = reinterpret_cast<const unsigned char*>(buffer_.data() + offset_);
        if (!validType(p[0])) {
            failed_ = true;
            return -1;
        }
        const uint32_t size = read32(buffer_.data() + offset_ + 1);
        if (size > kMaxPayload) {
            failed_ = true;
            return -1;
        }
        const size_t total = kHeaderSize + (size_t)size;
        if (buffer_.size() - offset_ < total) return 0;
        frame.type = (Type)p[0];
        frame.payload.assign(buffer_.data() + offset_ + kHeaderSize, size);
        offset_ += total;
        if (offset_ == buffer_.size()) {
            buffer_.clear();
            offset_ = 0;
        } else if (offset_ > 65536) {
            buffer_.erase(0, offset_);
            offset_ = 0;
        }
        return 1;
    }

    void append(const char* data, size_t size) {
        if (failed_ || !size) return;
        buffer_.append(data, size);
    }

    bool failed() const { return failed_; }
    bool pending() const { return buffer_.size() > offset_; }

private:
    std::string buffer_;
    size_t offset_ = 0;
    bool failed_ = false;
};

}  // namespace iconpipe
