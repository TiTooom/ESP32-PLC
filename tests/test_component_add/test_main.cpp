// ComponentHost::add: names, capacity, descriptor limits, refusal once the host is in use.
// componentTypeKey and constants.
#include <plc/component.h>
#include <plc/component_host.h>
#include <plc/config.h>
#include <plc/controller.h>
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../common/component_fixture.h"

using cf::SimComponent;
using cf::Spec;

namespace {

struct Bench {
    FakeClock clock;
    std::vector<std::unique_ptr<SimComponent>> parts;
    std::unique_ptr<plc::ComponentHost> host{new plc::ComponentHost(clock)};

    SimComponent& make(const Spec& spec = cf::motorSpec())
    {
        parts.emplace_back(new SimComponent(clock, spec));
        return *parts.back();
    }
    bool add(const std::string& name, const Spec& spec = cf::motorSpec())
    {
        return host->add(name.c_str(), make(spec));
    }
    const plc::BlockType* find(const std::string& type, const std::string& name) const
    {
        return host->find(cf::keyOf(type), name.data(), name.size());
    }
};

std::unique_ptr<Bench> bench;

}  // namespace

void setUp() { bench.reset(new Bench); }
void tearDown() { bench.reset(); }

// The refused component leaves no trace.
static void expectRefused(SimComponent& component, const char* what, int line)
{
    const size_t before = bench->host->count();
    UNITY_TEST_ASSERT(!bench->host->add("refused", component), static_cast<UNITY_LINE_TYPE>(line),
                      what);
    UNITY_TEST_ASSERT_EQUAL_INT(static_cast<int>(before),
                                static_cast<int>(bench->host->count()),
                                static_cast<UNITY_LINE_TYPE>(line), what);
    UNITY_TEST_ASSERT(bench->host->find(cf::keyOf(component.spec.type), "refused", 7) == nullptr,
                      static_cast<UNITY_LINE_TYPE>(line), what);
}

static Spec withPins(size_t inputs, size_t outputs, bool command)
{
    Spec spec;
    spec.inputs.assign(inputs, sim::in("I"));
    spec.outputs.assign(outputs, sim::out("O"));
    spec.command = command;
    return spec;
}

static void test_constants()
{
    TEST_ASSERT_EQUAL_INT(16, static_cast<int>(plc::kMaxPins));
    TEST_ASSERT_EQUAL_INT(16, static_cast<int>(plc::kMaxComponents));
    TEST_ASSERT_EQUAL_UINT32(1000, plc::kBeginRetryMs);
    TEST_ASSERT_EQUAL_UINT32(1000, plc::kServiceSilenceMs);
    TEST_ASSERT_EQUAL_UINT32(100, plc::kDefaultMaxCallMs);
}

static void test_error_codes()
{
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(plc::ComponentError::kNone));
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(plc::ComponentError::kBeginFailed));
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(plc::ComponentError::kUpdateFailed));
    TEST_ASSERT_EQUAL_INT(3, static_cast<int>(plc::ComponentError::kTimeout));
    TEST_ASSERT_EQUAL_INT(4, static_cast<int>(plc::ComponentError::kNoCommand));
}

static void test_type_key_is_the_crc_of_the_name()
{
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, plc::componentTypeKey("123456789"));
    for (const char* name : {"Motor", "Sensor", "m", "a longer component type name_42"}) {
        TEST_ASSERT_EQUAL_HEX32(cf::keyOf(name), plc::componentTypeKey(name));
    }
    TEST_ASSERT_TRUE(plc::componentTypeKey("Motor") != plc::componentTypeKey("motor"));
}

static void test_empty_host()
{
    plc::ComponentHost& host = *bench->host;
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(host.count()));
    TEST_ASSERT_NULL(host.find(cf::keyOf("Motor"), "m", 1));
    host.serviceAll();
    host.service(0);
    std::unique_ptr<plc::Memory> memory(new plc::Memory);
    host.beginScan(*memory);
    host.endScan(*memory, true);
    TEST_ASSERT_FALSE(host.criticalFailure());
}

static void test_add_a_component()
{
    TEST_ASSERT_TRUE(bench->add("motor1"));
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(bench->host->count()));
    TEST_ASSERT_NOT_NULL(bench->find("Motor", "motor1"));
    TEST_ASSERT_TRUE(bench->add("level", cf::sensorSpec()));
    TEST_ASSERT_EQUAL_INT(2, static_cast<int>(bench->host->count()));
    TEST_ASSERT_NOT_NULL(bench->find("Sensor", "level"));
}

static void test_add_calls_no_component_method()
{
    SimComponent& component = bench->make();
    TEST_ASSERT_TRUE(bench->host->add("motor1", component));
    TEST_ASSERT_TRUE(component.log.empty());
}

static void test_name_is_required()
{
    SimComponent& component = bench->make();
    TEST_ASSERT_FALSE(bench->host->add(nullptr, component));
    TEST_ASSERT_FALSE(bench->host->add("", component));
    TEST_ASSERT_EQUAL_INT(0, static_cast<int>(bench->host->count()));
    TEST_ASSERT_TRUE_MESSAGE(bench->host->add("m", component), "a refused add keeps nothing");
}

static void test_name_length_limit()
{
    const std::string longest(47, 'n');
    TEST_ASSERT_TRUE(bench->add(longest));
    TEST_ASSERT_FALSE(bench->add(std::string(48, 'n')));
    TEST_ASSERT_FALSE(bench->add(std::string(200, 'x')));
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(bench->host->count()));
    TEST_ASSERT_NOT_NULL(bench->find("Motor", longest));
    TEST_ASSERT_NULL(bench->find("Motor", std::string(48, 'n')));
    TEST_ASSERT_NULL(bench->find("Motor", std::string(46, 'n')));
}

// The host does not rely on the caller's name buffer.
static void test_name_is_copied()
{
    char name[16] = "pump";
    SimComponent& component = bench->make();
    TEST_ASSERT_TRUE(bench->host->add(name, component));
    std::strcpy(name, "zzzz");
    TEST_ASSERT_NOT_NULL(bench->find("Motor", "pump"));
    TEST_ASSERT_NULL(bench->find("Motor", "zzzz"));
}

static void test_duplicate_name()
{
    TEST_ASSERT_TRUE(bench->add("motor1"));
    TEST_ASSERT_FALSE(bench->add("motor1"));
    TEST_ASSERT_FALSE_MESSAGE(bench->add("motor1", cf::sensorSpec()),
                              "names are unique across types");
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(bench->host->count()));
    TEST_ASSERT_NULL(bench->find("Sensor", "motor1"));
    TEST_ASSERT_TRUE_MESSAGE(bench->add("Motor1"), "names are compared byte for byte");
    TEST_ASSERT_TRUE(bench->add("motor"));
    TEST_ASSERT_TRUE(bench->add("motor10"));
}

// Two names on one object would give it two schedules.
static void test_same_object_twice()
{
    SimComponent& component = bench->make();
    TEST_ASSERT_TRUE(bench->host->add("a", component));
    TEST_ASSERT_FALSE(bench->host->add("b", component));
    TEST_ASSERT_EQUAL_INT(1, static_cast<int>(bench->host->count()));
}

static void test_sixteen_components_at_most()
{
    for (int i = 0; i < 16; ++i) {
        TEST_ASSERT_TRUE(bench->add("c" + std::to_string(i)));
    }
    SimComponent& extra = bench->make();
    TEST_ASSERT_FALSE(bench->host->add("c16", extra));
    TEST_ASSERT_FALSE(bench->host->add("c17", extra));
    TEST_ASSERT_EQUAL_INT(16, static_cast<int>(bench->host->count()));
    TEST_ASSERT_NULL(bench->find("Motor", "c16"));
    for (int i = 0; i < 16; ++i) {
        TEST_ASSERT_NOT_NULL(bench->find("Motor", "c" + std::to_string(i)));
    }
    // All of them are served.
    bench->host->serviceAll();
    for (int i = 0; i < 16; ++i) {
        EXPECT_CALLS(*bench->parts[static_cast<size_t>(i)], 1, 0);
    }
    TEST_ASSERT_TRUE(extra.log.empty());
}

static void test_type_name_is_required()
{
    SimComponent& missing = bench->make();
    missing.desc.type = nullptr;
    expectRefused(missing, "type nullptr", __LINE__);
    SimComponent& empty = bench->make();
    empty.desc.type = "";
    expectRefused(empty, "empty type", __LINE__);
}

static void test_pins_must_be_given_when_counted()
{
    SimComponent& component = bench->make();
    component.desc.pins = nullptr;
    expectRefused(component, "null pins", __LINE__);
}

static void test_component_without_own_pins()
{
    TEST_ASSERT_TRUE(bench->add("bare", withPins(0, 0, false)));
    TEST_ASSERT_TRUE(bench->add("command", withPins(0, 0, true)));
}

// 16 pins in all: valid and error, and three more with a command.
static void test_pin_limit_without_command()
{
    TEST_ASSERT_TRUE(bench->add("inputs", withPins(14, 0, false)));
    TEST_ASSERT_TRUE(bench->add("outputs", withPins(0, 14, false)));
    TEST_ASSERT_TRUE(bench->add("mixed", withPins(7, 7, false)));
    expectRefused(bench->make(withPins(15, 0, false)), "15 inputs", __LINE__);
    expectRefused(bench->make(withPins(0, 15, false)), "15 outputs", __LINE__);
    expectRefused(bench->make(withPins(8, 7, false)), "15 pins", __LINE__);
    expectRefused(bench->make(withPins(16, 0, false)), "16 pins", __LINE__);
    expectRefused(bench->make(withPins(17, 0, false)), "17 pins", __LINE__);
}

static void test_pin_limit_with_command()
{
    TEST_ASSERT_TRUE(bench->add("inputs", withPins(11, 0, true)));
    TEST_ASSERT_TRUE(bench->add("outputs", withPins(0, 11, true)));
    TEST_ASSERT_TRUE(bench->add("mixed", withPins(5, 6, true)));
    expectRefused(bench->make(withPins(12, 0, true)), "12 inputs", __LINE__);
    expectRefused(bench->make(withPins(0, 12, true)), "12 outputs", __LINE__);
    expectRefused(bench->make(withPins(7, 7, true)), "14 own pins", __LINE__);
}

// A pin count near 255 must not wrap into an acceptable total.
static void test_huge_pin_count()
{
    for (int count : {128, 200, 251, 252, 253, 254, 255}) {
        for (bool command : {false, true}) {
            SimComponent& component =
                bench->make(withPins(static_cast<size_t>(count), 0, command));
            expectRefused(component, "huge pin count", __LINE__);
        }
    }
}

static void test_inputs_come_before_outputs()
{
    Spec spec;
    spec.inputs = {sim::in("A")};
    spec.outputs = {sim::out("B")};
    SimComponent& swapped = bench->make(spec);
    swapped.pins = {sim::out("B"), sim::in("A")};
    swapped.desc.pins = swapped.pins.data();
    expectRefused(swapped, "output before input", __LINE__);

    SimComponent& interleaved = bench->make(withPins(2, 2, true));
    interleaved.pins = {sim::in("a"), sim::out("b"), sim::in("c"), sim::out("d")};
    interleaved.desc.pins = interleaved.pins.data();
    expectRefused(interleaved, "interleaved pins", __LINE__);
}

static void test_every_scalar_type_is_accepted()
{
    using T = plc::ValueType;
    Spec spec;
    for (T type : {T::kBool, T::kInt, T::kDint, T::kReal, T::kTime}) {
        spec.inputs.push_back(sim::in("I", type));
        spec.outputs.push_back(sim::out("O", type));
    }
    TEST_ASSERT_TRUE(bench->add("all", spec));
}

static void test_more_text_pins_than_the_limit_are_refused()
{
    const auto string = plc::ValueType::kString;
    Spec input;
    input.inputs = {sim::in("A", string), sim::in("B", string), sim::in("C", string)};
    expectRefused(bench->make(input), "STRING inputs", __LINE__);
    Spec output;
    output.outputs = {sim::out("A", string), sim::out("B", string), sim::out("C", string)};
    expectRefused(bench->make(output), "STRING outputs", __LINE__);
}

static void test_unknown_pin_type_or_direction()
{
    for (int code : {6, 7, 128, 255}) {
        Spec spec;
        spec.inputs = {sim::in("A", static_cast<plc::ValueType>(code))};
        expectRefused(bench->make(spec), "unknown type", __LINE__);
    }
    for (int code : {2, 255}) {
        Spec spec;
        spec.outputs = {{"A", plc::ValueType::kDint, static_cast<plc::PinDirection>(code)}};
        expectRefused(bench->make(spec), "unknown direction", __LINE__);
    }
}

static void test_period_and_limits_may_be_zero()
{
    Spec spec = cf::motorSpec();
    spec.periodMs = 0;
    spec.maxCallMs = 0;
    spec.commandTimeoutMs = 0;
    TEST_ASSERT_TRUE(bench->add("zero", spec));
    spec.periodMs = spec.maxCallMs = spec.commandTimeoutMs = 0xFFFFFFFFu;
    TEST_ASSERT_TRUE(bench->add("max", spec));
}

// ---- add comes before any use

enum class Use { kBind, kService, kServiceOutOfRange, kServiceAll, kBeginScan, kEndScanStop,
                 kEndScanRun };
static const Use kUses[] = {Use::kBind,      Use::kService,    Use::kServiceOutOfRange,
                            Use::kServiceAll, Use::kBeginScan, Use::kEndScanStop,
                            Use::kEndScanRun};

static void use(Use what)
{
    plc::ComponentHost& host = *bench->host;
    std::unique_ptr<plc::Memory> memory(new plc::Memory);
    std::unique_ptr<plc::Program> program(new plc::Program);
    std::vector<uint8_t> bytes;
    plc::BlockRegistry blocks;
    switch (what) {
        case Use::kBind:
            bytes = pb::minimalProgram().build().bytes;
            TEST_ASSERT_TRUE(program->load(bytes.data(), bytes.size(), blocks, &host).ok());
            host.bind(*program);
            break;
        case Use::kService: host.service(0); break;
        case Use::kServiceOutOfRange: host.service(1000); break;
        case Use::kServiceAll: host.serviceAll(); break;
        case Use::kBeginScan: host.beginScan(*memory); break;
        case Use::kEndScanStop: host.endScan(*memory, false); break;
        case Use::kEndScanRun: host.endScan(*memory, true); break;
    }
}

static void expectLateAddRefused(size_t count, const char* what)
{
    SimComponent& late = bench->make();
    TEST_ASSERT_FALSE_MESSAGE(bench->host->add("late", late), what);
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(count),
                                  static_cast<int>(bench->host->count()), what);
    TEST_ASSERT_NULL_MESSAGE(bench->find("Motor", "late"), what);
    // Never served either.
    bench->host->serviceAll();
    bench->clock.advanceMs(2000);
    bench->host->serviceAll();
    bench->host->service(count);
    TEST_ASSERT_TRUE_MESSAGE(late.log.empty(), what);
}

static void test_no_add_after_a_use()
{
    for (Use what : kUses) {
        setUp();
        TEST_ASSERT_TRUE(bench->add("first"));
        use(what);
        char message[32];
        std::snprintf(message, sizeof(message), "use %d", static_cast<int>(what));
        expectLateAddRefused(1, message);
        TEST_ASSERT_NOT_NULL_MESSAGE(bench->find("Motor", "first"), message);
    }
}

// Even a use which found no component closes the host.
static void test_no_add_after_a_use_of_an_empty_host()
{
    for (Use what : kUses) {
        setUp();
        use(what);
        char message[32];
        std::snprintf(message, sizeof(message), "use %d", static_cast<int>(what));
        expectLateAddRefused(0, message);
    }
}

static void test_the_refusal_is_for_good()
{
    TEST_ASSERT_TRUE(bench->add("first"));
    bench->host->serviceAll();
    for (int i = 0; i < 3; ++i) {
        bench->clock.advanceMs(5000);
        expectLateAddRefused(1, "later");
    }
}

// A program which is checked, accepted or not, asks the host for its components only.
static void test_reading_the_host_is_not_a_use()
{
    TEST_ASSERT_TRUE(bench->add("first"));
    for (int i = 0; i < 3; ++i) {
        TEST_ASSERT_EQUAL_INT(i + 1, static_cast<int>(bench->host->count()));
        TEST_ASSERT_NOT_NULL(bench->find("Motor", "first"));
        TEST_ASSERT_NULL(bench->find("Motor", "absent"));
        TEST_ASSERT_FALSE(bench->host->criticalFailure());
        std::unique_ptr<plc::Program> program(new plc::Program);
        plc::BlockRegistry blocks;
        pb::ProgramBuilder builder = pb::minimalProgram();
        builder.blocks = {cf::entryOf(cf::motorSpec(), i == 0 ? "first" : "absent")};
        const std::vector<uint8_t> bytes = builder.build().bytes;
        TEST_ASSERT_TRUE(program->load(bytes.data(), bytes.size(), blocks, bench->host.get())
                             .ok() == (i == 0));
        TEST_ASSERT_TRUE_MESSAGE(bench->add("n" + std::to_string(i)), "still open");
    }
}

// Through the controller: a refused load binds nothing, a cycle uses the host.
static void test_no_add_once_the_controller_runs()
{
    for (bool cycle : {false, true}) {
        setUp();
        TEST_ASSERT_TRUE(bench->add("first"));
        FakeIo io{bench->clock};
        FakeWatchdog watchdog;
        plc::BlockRegistry blocks;
        std::unique_ptr<plc::Controller> controller(new plc::Controller(
            bench->clock, io, watchdog, blocks, plc::ControllerConfig{}, bench->host.get()));
        pb::ProgramBuilder builder = pb::minimalProgram();
        builder.blocks = {cf::entryOf(cf::motorSpec(), "absent")};
        std::vector<uint8_t> bytes = builder.build().bytes;
        TEST_ASSERT_FALSE(controller->load(bytes.data(), bytes.size()).ok());
        TEST_ASSERT_TRUE_MESSAGE(bench->add("second"), "nothing used yet");
        if (cycle) {
            controller->scan();  // without a program
        } else {
            bytes = pb::minimalProgram().build().bytes;
            TEST_ASSERT_TRUE(controller->load(bytes.data(), bytes.size()).ok());
        }
        expectLateAddRefused(2, cycle ? "after a cycle" : "after a load");
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_constants);
    RUN_TEST(test_error_codes);
    RUN_TEST(test_type_key_is_the_crc_of_the_name);
    RUN_TEST(test_empty_host);
    RUN_TEST(test_add_a_component);
    RUN_TEST(test_add_calls_no_component_method);
    RUN_TEST(test_name_is_required);
    RUN_TEST(test_name_length_limit);
    RUN_TEST(test_name_is_copied);
    RUN_TEST(test_duplicate_name);
    RUN_TEST(test_same_object_twice);
    RUN_TEST(test_sixteen_components_at_most);
    RUN_TEST(test_type_name_is_required);
    RUN_TEST(test_pins_must_be_given_when_counted);
    RUN_TEST(test_component_without_own_pins);
    RUN_TEST(test_pin_limit_without_command);
    RUN_TEST(test_pin_limit_with_command);
    RUN_TEST(test_huge_pin_count);
    RUN_TEST(test_inputs_come_before_outputs);
    RUN_TEST(test_every_scalar_type_is_accepted);
    RUN_TEST(test_more_text_pins_than_the_limit_are_refused);
    RUN_TEST(test_unknown_pin_type_or_direction);
    RUN_TEST(test_period_and_limits_may_be_zero);
    RUN_TEST(test_no_add_after_a_use);
    RUN_TEST(test_no_add_after_a_use_of_an_empty_host);
    RUN_TEST(test_the_refusal_is_for_good);
    RUN_TEST(test_reading_the_host_is_not_a_use);
    RUN_TEST(test_no_add_once_the_controller_runs);
    return UNITY_END();
}
