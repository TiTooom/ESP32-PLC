// STRING pins of components, each bound to a string variable by the program.
#include <unity.h>

#include <plc/component_host.h>
#include <plc/memory.h>
#include <plc/program.h>
#include <plc/vm.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../common/fake_ports.h"
#include "../common/program_builder.h"

using plc::LoadError;
using plc::PinDirection;
using plc::PinInfo;
using plc::StringSlot;
using plc::ValueType;

namespace {

// COMMAND (text) and N in, ANSWER (text), LENGTH and ECHO (text) out.
const PinInfo kPins[] = {
    {"COMMAND", ValueType::kString, PinDirection::kInput},
    {"N", ValueType::kDint, PinDirection::kInput},
    {"ANSWER", ValueType::kString, PinDirection::kOutput},
    {"LENGTH", ValueType::kDint, PinDirection::kOutput},
    {"ECHO", ValueType::kString, PinDirection::kOutput},
};

class Talker final : public plc::Component {
public:
    plc::ComponentDescriptor desc{"talker", 1, kPins, 5, 10, 5, 0, false, false, false};
    std::string received;
    int capacity = -1;
    std::string answer = "ready";
    int textCalls = 0;
    size_t inputCount = 0;
    size_t outputCount = 0;
    bool overrun = false;  // writes a length beyond the buffer
    plc::UpdateStatus status = plc::UpdateStatus::kOk;

    const plc::ComponentDescriptor& descriptor() const override { return desc; }
    bool begin() override { return true; }
    void safeState() override {}

    void textInputs(const StringSlot* texts, size_t count) override
    {
        ++textCalls;
        inputCount = count;
        capacity = texts[0].capacity;
        received.assign(texts[0].text, texts[0].length);
        TEST_ASSERT_EQUAL_INT(0, texts[0].text[texts[0].length]);
    }
    plc::UpdateStatus update(const int32_t*, int32_t* outputs, bool) override
    {
        outputs[1] = static_cast<int32_t>(received.size());
        return status;
    }
    void textOutputs(StringSlot* texts, size_t count) override
    {
        outputCount = count;
        std::memcpy(texts[0].text, answer.data(), answer.size());
        texts[0].length = static_cast<uint8_t>(answer.size());
        texts[1].length = static_cast<uint8_t>(received.size());
        std::memcpy(texts[1].text, received.data(), received.size());
        if (overrun) texts[0].length = 255;
    }
};

// Strings: 0 command (capacity 20), 1 answer (capacity 4), 2 echo (capacity 80).
pb::ProgramBuilder program(std::vector<uint16_t> bindings = {0, 1, 2})
{
    pb::ProgramBuilder builder = pb::minimalProgram();
    builder.strings = {{20, "go"}, {4, "old"}, {80, ""}};
    pb::BlockEntry entry;
    entry.typeKey = plc::componentTypeKey("talker");
    entry.name = "t";
    entry.texts = std::move(bindings);
    builder.blocks = {entry};
    return builder;
}

struct Rig {
    FakeClock clock;
    Talker talker;
    plc::ComponentHost host{clock};
    plc::BlockRegistry blocks;
    plc::Program loaded;
    plc::Memory memory;
    std::vector<uint8_t> bytes;

    plc::LoadResult load(const pb::ProgramBuilder& builder)
    {
        bytes = builder.build().bytes;
        return loaded.load(bytes.data(), bytes.size(), blocks, &host);
    }
    void start()
    {
        TEST_ASSERT_TRUE(load(program()).ok());
        memory.reset(loaded);
        host.bind(loaded);
    }
    void cycle(bool running = true)
    {
        host.beginScan(memory);
        host.endScan(memory, running);
    }
    void service()
    {
        clock.advanceMs(10);
        host.serviceAll();
    }
    std::string text(int index) const
    {
        const StringSlot& slot = memory.strings[index];
        TEST_ASSERT_EQUAL_INT(0, slot.text[slot.length]);
        return {slot.text, slot.length};
    }
};

std::unique_ptr<Rig> rig;

}  // namespace

void setUp()
{
    rig.reset(new Rig);
    TEST_ASSERT_TRUE(rig->host.add("t", rig->talker));
}
void tearDown() { rig.reset(); }

static void test_program_binds_each_text_pin()
{
    rig->start();
    TEST_ASSERT_EQUAL_INT(0, rig->loaded.boundString(0, 0));
    TEST_ASSERT_EQUAL_INT(-1, rig->loaded.boundString(0, 1));
    TEST_ASSERT_EQUAL_INT(1, rig->loaded.boundString(0, 2));
    TEST_ASSERT_EQUAL_INT(2, rig->loaded.boundString(0, 4));
    TEST_ASSERT_EQUAL_INT(-1, rig->loaded.boundString(0, 5));
    TEST_ASSERT_EQUAL_INT(-1, rig->loaded.boundString(1, 0));
}

static void test_binding_must_name_a_string()
{
    TEST_ASSERT_TRUE(rig->load(program({0, 1, 3})).error == LoadError::kBadString);
    TEST_ASSERT_FALSE(rig->loaded.valid());
    TEST_ASSERT_TRUE(rig->load(program({0xFFFF, 1, 2})).error == LoadError::kBadString);
}

static void test_missing_or_extra_bindings_are_refused()
{
    TEST_ASSERT_FALSE(rig->load(program({0})).ok());
    TEST_ASSERT_FALSE(rig->load(program({0, 1, 2, 0, 1})).ok());
}

static void test_padding_of_the_bindings_is_zero()
{
    pb::Binary binary = program().build();
    // Three bindings and two bytes of padding follow the name "t".
    const size_t padding = binary.blockOffsets[0] + 8 + 4 + 6;
    binary.setU8(padding, 1);
    binary.fixCrc();
    TEST_ASSERT_TRUE(rig->loaded
                         .load(binary.bytes.data(), binary.size(), rig->blocks, &rig->host)
                         .error == LoadError::kReserved);
}

static void test_truncated_bindings_are_refused()
{
    pb::ProgramBuilder builder = program();
    builder.strings.clear();
    pb::Binary binary = builder.build();
    binary.bytes.resize(binary.blockOffsets[0] + 8 + 4);
    binary.seal();
    TEST_ASSERT_FALSE(
        rig->loaded.load(binary.bytes.data(), binary.size(), rig->blocks, &rig->host).ok());
}

static void test_number_pins_cannot_reach_a_text_pin()
{
    for (const pb::Instruction& bad : {pb::setPin(0, 0), pb::getPin(2, 0)}) {
        pb::ProgramBuilder builder = program();
        const bool set = bad.opcode == pb::op::SETPIN;
        builder.code = set ? std::vector<pb::Instruction>{pb::push(1), bad, pb::end()}
                           : std::vector<pb::Instruction>{bad, pb::ins(pb::op::DROP), pb::end()};
        TEST_ASSERT_TRUE(rig->load(builder).error == LoadError::kBadOperand);
    }
}

static void test_standard_block_cannot_have_a_text_pin()
{
    static const PinInfo pins[] = {{"T", ValueType::kString, PinDirection::kInput}};
    static const plc::BlockType type = {200, 1, "BAD", pins, 1, 0,
                                        [](void*, int32_t*, uint32_t) {}, 0};
    TEST_ASSERT_FALSE(rig->blocks.add(type));
}

static void test_text_goes_to_the_component_and_back()
{
    rig->start();
    TEST_ASSERT_EQUAL_STRING("old", rig->text(1).c_str());
    rig->service();  // begin
    rig->cycle();
    rig->service();
    rig->cycle();
    TEST_ASSERT_EQUAL_STRING("go", rig->talker.received.c_str());
    TEST_ASSERT_EQUAL_INT(20, rig->talker.capacity);  // that of the bound variable
    TEST_ASSERT_EQUAL_size_t(1, rig->talker.inputCount);
    TEST_ASSERT_EQUAL_size_t(2, rig->talker.outputCount);
    TEST_ASSERT_EQUAL_STRING("read", rig->text(1).c_str());  // cut to the capacity
    TEST_ASSERT_EQUAL_STRING("go", rig->text(2).c_str());
    TEST_ASSERT_EQUAL_INT32(2, rig->memory.pins[0][3]);
}

static void test_inputs_are_empty_out_of_run()
{
    rig->talker.desc.updatesWhenStopped = true;
    rig.reset(new Rig);
    rig->talker.desc.updatesWhenStopped = true;
    TEST_ASSERT_TRUE(rig->host.add("t", rig->talker));
    rig->start();
    rig->service();
    rig->cycle(false);
    rig->service();
    TEST_ASSERT_EQUAL_STRING("", rig->talker.received.c_str());
    TEST_ASSERT_EQUAL_INT(plc::kMaxStringCapacity, rig->talker.capacity);
    TEST_ASSERT_TRUE(rig->talker.textCalls > 0);
}

static void test_failed_update_publishes_no_text()
{
    rig->start();
    rig->service();
    rig->cycle();
    rig->service();
    rig->cycle();
    rig->talker.answer = "new";
    rig->talker.status = plc::UpdateStatus::kError;
    rig->service();
    rig->cycle();
    TEST_ASSERT_EQUAL_STRING("read", rig->text(1).c_str());
}

static void test_length_beyond_the_buffer_is_cut()
{
    rig->talker.overrun = true;
    rig->talker.answer = std::string(plc::kMaxStringCapacity, 'x');
    TEST_ASSERT_TRUE(rig->load(program({0, 2, 1})).ok());
    rig->memory.reset(rig->loaded);
    rig->host.bind(rig->loaded);
    rig->service();
    rig->cycle();
    rig->service();
    rig->cycle();
    TEST_ASSERT_EQUAL_size_t(plc::kMaxStringCapacity, rig->text(2).size());
}

static void test_too_many_text_pins_are_refused()
{
    static const PinInfo pins[] = {{"A", ValueType::kString, PinDirection::kInput},
                                   {"B", ValueType::kString, PinDirection::kInput},
                                   {"C", ValueType::kString, PinDirection::kInput}};
    static Talker other;
    other.desc = {"other", 1, pins, 3, 10, 5, 0, false, false, false};
    plc::ComponentHost host(rig->clock);
    TEST_ASSERT_FALSE(host.add("o", other));
    other.desc.pinCount = 2;
    TEST_ASSERT_TRUE(host.add("o", other));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_program_binds_each_text_pin);
    RUN_TEST(test_binding_must_name_a_string);
    RUN_TEST(test_missing_or_extra_bindings_are_refused);
    RUN_TEST(test_padding_of_the_bindings_is_zero);
    RUN_TEST(test_truncated_bindings_are_refused);
    RUN_TEST(test_number_pins_cannot_reach_a_text_pin);
    RUN_TEST(test_standard_block_cannot_have_a_text_pin);
    RUN_TEST(test_text_goes_to_the_component_and_back);
    RUN_TEST(test_inputs_are_empty_out_of_run);
    RUN_TEST(test_failed_update_publishes_no_text);
    RUN_TEST(test_length_beyond_the_buffer_is_cut);
    RUN_TEST(test_too_many_text_pins_are_refused);
    return UNITY_END();
}
