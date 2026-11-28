// The JSON of the web API: one flat object read in place, and a writer into a buffer.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace plc {

enum class JsonType : uint8_t { kString, kBool, kNumber };

// One object whose values are strings, booleans or whole numbers up to 4294967295.
// Keys and strings are decoded inside the text given, which they point into: nothing is
// copied, and wiping the text wipes them.
class FlatJson {
public:
    static constexpr size_t kMaxMembers = 32;

    struct Member {
        std::string_view key;
        JsonType type = JsonType::kBool;
        std::string_view text;  // of a string
        uint32_t number = 0;    // of a number
        bool flag = false;      // of a boolean
    };

    // Changes the text. False, with no member, if it is not such an object or repeats a
    // key. Strings hold no control character unless escaped, and never a zero.
    bool parse(char* text, size_t size);
    size_t count() const { return count_; }
    const Member& member(size_t index) const { return members_[index]; }
    const Member* find(std::string_view key) const;

private:
    bool read();
    bool readMember(Member& member);
    bool readString(std::string_view& result);
    bool readEscape(char*& out);
    bool readNumber(uint32_t& result);
    bool take(char expected);
    bool takeWord(std::string_view word);
    void skipSpaces();

    char* at_ = nullptr;
    const char* end_ = nullptr;
    Member members_[kMaxMembers];
    size_t count_ = 0;
};

// Writes JSON into a buffer, never past its end: ok is false once something did not fit.
// The key is null inside an array and for the outermost value.
class JsonWriter {
public:
    JsonWriter(char* buffer, size_t capacity) : buffer_(buffer), capacity_(capacity) {}

    void beginObject(const char* key = nullptr) { open(key, '{'); }
    void endObject() { close('}'); }
    void beginArray(const char* key = nullptr) { open(key, '['); }
    void endArray() { close(']'); }
    void text(const char* key, std::string_view value);
    void number(const char* key, uint32_t value);
    void signedNumber(const char* key, int32_t value);
    void boolean(const char* key, bool value);

    bool ok() const { return ok_; }
    size_t size() const { return size_; }

private:
    void open(const char* key, char bracket);
    void close(char bracket);
    void start(const char* key);  // the comma and the key of a value
    void quoted(std::string_view value);
    void put(char c);
    void put(std::string_view text);

    char* const buffer_;
    const size_t capacity_;
    size_t size_ = 0;
    bool comma_ = false;
    bool ok_ = true;
};

}  // namespace plc
