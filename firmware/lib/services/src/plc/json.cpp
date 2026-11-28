#include <plc/json.h>

#include <cstdio>

namespace plc {
namespace {

int hexValue(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

bool FlatJson::parse(char* text, size_t size)
{
    count_ = 0;
    if (text == nullptr) return false;
    at_ = text;
    end_ = text + size;
    if (read()) return true;
    count_ = 0;
    return false;
}

const FlatJson::Member* FlatJson::find(std::string_view key) const
{
    for (size_t i = 0; i < count_; ++i) {
        if (members_[i].key == key) return &members_[i];
    }
    return nullptr;
}

bool FlatJson::read()
{
    skipSpaces();
    if (!take('{')) return false;
    skipSpaces();
    if (!take('}')) {
        do {
            if (count_ == kMaxMembers) return false;
            Member member;
            if (!readMember(member) || find(member.key) != nullptr) return false;
            members_[count_++] = member;
            skipSpaces();
        } while (take(','));
        if (!take('}')) return false;
    }
    skipSpaces();
    return at_ == end_;
}

bool FlatJson::readMember(Member& member)
{
    skipSpaces();
    if (!readString(member.key)) return false;
    skipSpaces();
    if (!take(':')) return false;
    skipSpaces();
    if (at_ == end_) return false;
    if (*at_ == '"') {
        member.type = JsonType::kString;
        return readString(member.text);
    }
    if (*at_ == 't' || *at_ == 'f') {
        member.type = JsonType::kBool;
        member.flag = *at_ == 't';
        return takeWord(member.flag ? "true" : "false");
    }
    member.type = JsonType::kNumber;
    return readNumber(member.number);
}

// The decoded text is never longer than the encoded one: it is written over it.
bool FlatJson::readString(std::string_view& result)
{
    if (!take('"')) return false;
    char* const begin = at_;
    char* out = at_;
    while (at_ != end_) {
        const char c = *at_++;
        if (c == '"') {
            result = std::string_view(begin, static_cast<size_t>(out - begin));
            return true;
        }
        if (static_cast<uint8_t>(c) < 0x20) return false;
        if (c != '\\') {
            *out++ = c;
        } else if (!readEscape(out)) {
            return false;
        }
    }
    return false;
}

bool FlatJson::readEscape(char*& out)
{
    if (at_ == end_) return false;
    const char c = *at_++;
    switch (c) {
        case '"':
        case '\\':
        case '/': *out++ = c; return true;
        case 'b': *out++ = '\b'; return true;
        case 'f': *out++ = '\f'; return true;
        case 'n': *out++ = '\n'; return true;
        case 'r': *out++ = '\r'; return true;
        case 't': *out++ = '\t'; return true;
        case 'u': break;
        default: return false;
    }
    if (end_ - at_ < 4) return false;
    uint32_t code = 0;
    for (int i = 0; i < 4; ++i) {
        const int digit = hexValue(*at_++);
        if (digit < 0) return false;
        code = code * 16 + static_cast<uint32_t>(digit);
    }
    // No zero, and no half of a pair: a browser sends the characters they make as they are.
    if (code == 0 || (code >= 0xD800 && code <= 0xDFFF)) return false;
    if (code < 0x80) {
        *out++ = static_cast<char>(code);
    } else if (code < 0x800) {
        *out++ = static_cast<char>(0xC0 | (code >> 6));
        *out++ = static_cast<char>(0x80 | (code & 0x3F));
    } else {
        *out++ = static_cast<char>(0xE0 | (code >> 12));
        *out++ = static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        *out++ = static_cast<char>(0x80 | (code & 0x3F));
    }
    return true;
}

bool FlatJson::readNumber(uint32_t& result)
{
    const char* const begin = at_;
    uint64_t value = 0;
    while (at_ != end_ && *at_ >= '0' && *at_ <= '9') {
        value = value * 10 + static_cast<uint32_t>(*at_++ - '0');
        if (value > UINT32_MAX) return false;
    }
    if (at_ == begin || (*begin == '0' && at_ - begin > 1)) return false;
    result = static_cast<uint32_t>(value);
    return true;
}

bool FlatJson::take(char expected)
{
    if (at_ == end_ || *at_ != expected) return false;
    ++at_;
    return true;
}

bool FlatJson::takeWord(std::string_view word)
{
    for (const char c : word) {
        if (!take(c)) return false;
    }
    return true;
}

void FlatJson::skipSpaces()
{
    while (at_ != end_ && (*at_ == ' ' || *at_ == '\t' || *at_ == '\r' || *at_ == '\n')) ++at_;
}

void JsonWriter::text(const char* key, std::string_view value)
{
    start(key);
    quoted(value);
}

void JsonWriter::number(const char* key, uint32_t value)
{
    start(key);
    char digits[12];
    const int length =
        std::snprintf(digits, sizeof(digits), "%lu", static_cast<unsigned long>(value));
    put(std::string_view(digits, static_cast<size_t>(length)));
}

void JsonWriter::signedNumber(const char* key, int32_t value)
{
    start(key);
    char digits[12];
    const int length =
        std::snprintf(digits, sizeof(digits), "%ld", static_cast<long>(value));
    put(std::string_view(digits, static_cast<size_t>(length)));
}

void JsonWriter::boolean(const char* key, bool value)
{
    start(key);
    put(value ? "true" : "false");
}

void JsonWriter::open(const char* key, char bracket)
{
    start(key);
    put(bracket);
    comma_ = false;
}

void JsonWriter::close(char bracket)
{
    put(bracket);
    comma_ = true;
}

void JsonWriter::start(const char* key)
{
    if (comma_) put(',');
    comma_ = true;
    if (key != nullptr) {
        quoted(key);
        put(':');
    }
}

void JsonWriter::quoted(std::string_view value)
{
    put('"');
    for (const char c : value) {
        if (c == '"' || c == '\\') {
            put('\\');
            put(c);
        } else if (static_cast<uint8_t>(c) < 0x20) {
            char escape[8];
            std::snprintf(escape, sizeof(escape), "\\u%04x", static_cast<unsigned>(c));
            put(std::string_view(escape, 6));
        } else {
            put(c);
        }
    }
    put('"');
}

void JsonWriter::put(char c)
{
    if (!ok_ || size_ >= capacity_) {
        ok_ = false;
        return;
    }
    buffer_[size_++] = c;
}

void JsonWriter::put(std::string_view text)
{
    for (const char c : text) put(c);
}

}  // namespace plc
