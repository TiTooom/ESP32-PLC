// The JSON of the web API: one flat object read in place, and a bounded writer.
#include <plc/json.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../common/random.h"

using plc::FlatJson;
using plc::JsonType;
using plc::JsonWriter;

static uint32_t seed = 0;

void setUp() {}
void tearDown() {}

// Parses a copy of the text, of its exact size.
struct Parsed {
    std::vector<char> text;
    FlatJson json;
    bool ok;

    explicit Parsed(const std::string& given) : text(given.begin(), given.end())
    {
        ok = json.parse(text.data(), text.size());
    }
    std::string string(const char* key)
    {
        const FlatJson::Member* member = json.find(key);
        TEST_ASSERT_NOT_NULL_MESSAGE(member, key);
        TEST_ASSERT_TRUE(member->type == JsonType::kString);
        return std::string(member->text);
    }
};

static void test_every_kind_of_value()
{
    Parsed parsed(" {\r\n\t\"a\" : \"text\" , \"b\":true,\"c\":false, \"d\":0,\"e\":4294967295 } ");
    TEST_ASSERT_TRUE(parsed.ok);
    TEST_ASSERT_EQUAL(5, parsed.json.count());
    TEST_ASSERT_EQUAL_STRING("text", parsed.string("a").c_str());
    TEST_ASSERT_TRUE(parsed.json.find("b")->type == JsonType::kBool);
    TEST_ASSERT_TRUE(parsed.json.find("b")->flag);
    TEST_ASSERT_FALSE(parsed.json.find("c")->flag);
    TEST_ASSERT_TRUE(parsed.json.find("d")->type == JsonType::kNumber);
    TEST_ASSERT_EQUAL_UINT32(0, parsed.json.find("d")->number);
    TEST_ASSERT_EQUAL_UINT32(4294967295u, parsed.json.find("e")->number);
    TEST_ASSERT_NULL(parsed.json.find("f"));
    TEST_ASSERT_NULL(parsed.json.find(""));
    Parsed empty("{}");
    TEST_ASSERT_TRUE(empty.ok);
    TEST_ASSERT_EQUAL(0, empty.json.count());
}

static void test_escapes()
{
    Parsed parsed(R"({"k":"q\" b\\ s\/ \b\f\n\r\t \u0041\u00e9\u20AC"})");
    TEST_ASSERT_TRUE(parsed.ok);
    TEST_ASSERT_EQUAL_STRING("q\" b\\ s/ \b\f\n\r\t A\xC3\xA9\xE2\x82\xAC",
                             parsed.string("k").c_str());
    Parsed raw("{\"k\\u0041\":\"\xC3\xA9\"}");
    TEST_ASSERT_TRUE(raw.ok);
    TEST_ASSERT_EQUAL_STRING("\xC3\xA9", raw.string("kA").c_str());
}

static void test_refused_texts()
{
    const char* const refused[] = {
        "", " ", "{", "}", "[]", "\"a\"", "1", "null", "{\"a\"}", "{\"a\":}", "{\"a\":1,}",
        "{,}", "{\"a\":1 \"b\":2}", "{\"a\":1}x", "{\"a\":1}{}", "{a:1}", "{'a':1}",
        "{\"a\":null}", "{\"a\":-1}", "{\"a\":1.5}", "{\"a\":1e3}", "{\"a\":01}",
        "{\"a\":4294967296}", "{\"a\":99999999999999999999}", "{\"a\":tru}", "{\"a\":truex}",
        "{\"a\":True}", "{\"a\":{}}", "{\"a\":[1]}", "{\"a\":\"x}", "{\"a\":\"x\\\"}",
        "{\"a\":\"\n\"}", "{\"a\":\"\x01\"}", "{\"a\":\"\\x\"}", "{\"a\":\"\\u12\"}",
        "{\"a\":\"\\u12G4\"}", "{\"a\":\"\\u0000\"}", "{\"a\":\"\\uD800\"}",
        "{\"a\":\"\\uDFFF\"}", "{\"a\":1,\"a\":2}", "{\"a\":1,\"\\u0061\":2}"};
    for (const char* text : refused) {
        Parsed parsed(text);
        TEST_ASSERT_FALSE_MESSAGE(parsed.ok, text);
        TEST_ASSERT_EQUAL_MESSAGE(0, parsed.json.count(), text);
    }
    TEST_ASSERT_FALSE(Parsed(std::string("{\"a\":\"\0\"}", 9)).ok);
    TEST_ASSERT_FALSE(Parsed(std::string("{}\0", 3)).ok);
}

static void test_member_limit()
{
    std::string text = "{";
    for (size_t i = 0; i < FlatJson::kMaxMembers; ++i) {
        text += (i ? "," : "") + std::string("\"k") + std::to_string(i) + "\":1";
    }
    TEST_ASSERT_TRUE(Parsed(text + "}").ok);
    TEST_ASSERT_FALSE(Parsed(text + ",\"more\":1}").ok);
}

// Truncated and mutated texts are refused or read, and nothing is read outside.
static void test_random_texts()
{
    const std::string base =
        R"({"password":"correct \u00e9 horse","enabled":true,"retryS":60,"x":""})";
    for (size_t size = 0; size < base.size(); ++size) {
        TEST_ASSERT_FALSE(Parsed(base.substr(0, size)).ok);
    }
    Rng rng(seed);
    for (int round = 0; round < 50000; ++round) {
        std::string text = base;
        const uint32_t changes = 1 + rng.below(6);
        for (uint32_t i = 0; i < changes; ++i) {
            const uint32_t at = rng.below(static_cast<uint32_t>(text.size()));
            const char pool[] = "{}\",:\\u0123456789truefalse ";
            const char c = rng.below(4) == 0 ? static_cast<char>(rng.byte())
                                             : pool[rng.below(sizeof(pool) - 1)];
            if (rng.below(5) == 0) {
                text.erase(at, 1);
            } else if (rng.below(5) == 0) {
                text.insert(at, 1, c);
            } else {
                text[at] = c;
            }
        }
        Parsed parsed(text);
        for (size_t i = 0; i < parsed.json.count(); ++i) {
            const FlatJson::Member& member = parsed.json.member(i);
            const char* begin = parsed.text.data();
            const char* end = begin + parsed.text.size();
            TEST_ASSERT_TRUE(member.key.data() >= begin &&
                             member.key.data() + member.key.size() <= end);
            if (member.type == JsonType::kString) {
                TEST_ASSERT_TRUE(member.text.data() >= begin &&
                                 member.text.data() + member.text.size() <= end);
            }
        }
    }
}

static void test_writer()
{
    char buffer[256];
    JsonWriter json(buffer, sizeof(buffer));
    json.beginObject();
    json.text("a", "q\" b\\ \n \x01 \xC3\xA9");
    json.number("b", 4294967295u);
    json.signedNumber("c", -2147483647 - 1);
    json.boolean("d", false);
    json.beginArray("e");
    json.number(nullptr, 1);
    json.beginObject();
    json.endObject();
    json.beginObject();
    json.boolean("f", true);
    json.endObject();
    json.endArray();
    json.beginArray("g");
    json.endArray();
    json.endObject();
    TEST_ASSERT_TRUE(json.ok());
    TEST_ASSERT_EQUAL_STRING(
        "{\"a\":\"q\\\" b\\\\ \\u000a \\u0001 \xC3\xA9\",\"b\":4294967295,"
        "\"c\":-2147483648,\"d\":false,\"e\":[1,{},{\"f\":true}],\"g\":[]}",
        std::string(buffer, json.size()).c_str());
}

static void test_writer_never_overflows()
{
    char full[64];
    JsonWriter whole(full, sizeof(full));
    whole.beginObject();
    whole.text("key", "a value\n");
    whole.number("n", 123456);
    whole.endObject();
    TEST_ASSERT_TRUE(whole.ok());
    for (size_t capacity = 0; capacity < whole.size(); ++capacity) {
        std::vector<char> exact(capacity);
        JsonWriter json(exact.data(), capacity);
        json.beginObject();
        json.text("key", "a value\n");
        json.number("n", 123456);
        json.endObject();
        TEST_ASSERT_FALSE(json.ok());
        TEST_ASSERT_TRUE(json.size() <= capacity);
    }
    std::vector<char> exact(whole.size());
    JsonWriter json(exact.data(), exact.size());
    json.beginObject();
    json.text("key", "a value\n");
    json.number("n", 123456);
    json.endObject();
    TEST_ASSERT_TRUE(json.ok());
}

int main()
{
    seed = testSeed(0x00A91150u);
    UNITY_BEGIN();
    RUN_TEST(test_every_kind_of_value);
    RUN_TEST(test_escapes);
    RUN_TEST(test_refused_texts);
    RUN_TEST(test_member_limit);
    RUN_TEST(test_random_texts);
    RUN_TEST(test_writer);
    RUN_TEST(test_writer_never_overflows);
    return UNITY_END();
}
