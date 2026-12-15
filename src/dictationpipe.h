// Framing for the dictation helper pipe: one type byte, 4-byte little-endian payload length, payload bytes.
// Text payloads are UTF-8 so partial hypotheses can contain any character or newline.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <string_view>

namespace dictationpipe {

enum class Type : uint8_t {
    Start = 1,
    Finish = 2,
    Cancel = 3,
    Started = 4,
    Hypothesis = 5,
    Result = 6,
    Completed = 7,
    FailedHResult = 8,
    FailedError = 9,
    FailedStatus = 10,
};

constexpr size_t kHeaderSize = 5;
constexpr size_t kMaxPayload = 4u << 20;

struct Frame {
    Type type = Type::Start;
    std::string payload;
};

inline bool validType(uint8_t value) {
    return value >= (uint8_t)Type::Start && value <= (uint8_t)Type::FailedStatus;
}

inline std::string encode(Type type, std::string_view payload) {
    std::string out;
    out.resize(kHeaderSize + payload.size());
    out[0] = (char)(uint8_t)type;
    const uint32_t size = (uint32_t)payload.size();
    out[1] = (char)(size & 0xFF);
    out[2] = (char)((size >> 8) & 0xFF);
    out[3] = (char)((size >> 16) & 0xFF);
    out[4] = (char)((size >> 24) & 0xFF);
    if (!payload.empty()) out.replace(kHeaderSize, payload.size(), payload.data(), payload.size());
    return out;
}

inline std::string encodeInt(Type type, uint32_t value) {
    char bytes[4] = {(char)(value & 0xFF), (char)((value >> 8) & 0xFF), (char)((value >> 16) & 0xFF),
                     (char)((value >> 24) & 0xFF)};
    return encode(type, std::string_view(bytes, sizeof bytes));
}

inline bool payloadInt(const Frame& frame, uint32_t& value) {
    if (frame.payload.size() != 4) return false;
    const auto* p = reinterpret_cast<const unsigned char*>(frame.payload.data());
    value = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return true;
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

inline std::string encodeText(Type type, const std::wstring& text) { return encode(type, utf8(text)); }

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
        const uint32_t size = (uint32_t)p[1] | ((uint32_t)p[2] << 8) | ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 24);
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

}  // namespace dictationpipe
