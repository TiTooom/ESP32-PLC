// The component template and the SHT3x sensor, alone and behind the component host.
#include <unity.h>

#include <plc/component_host.h>
#include <sht3x.h>
#include <template_component.h>

#include <cstring>
#include <memory>
#include <vector>

#include "../common/fake_ports.h"

using plc::UpdateStatus;

namespace {

struct FakePin final : plc::OutputPin {
    bool level = false;
    bool fails = false;
    int writes = 0;
    bool write(bool value) override
    {
        ++writes;
        if (fails) return false;
        level = value;
        return true;
    }
};

struct FakeDevice final : plc::I2cDevice {
    std::vector<std::vector<uint8_t>> written;
    std::vector<uint8_t> answer;
    bool failWrite = false;
    bool failRead = false;

    bool write(const uint8_t* data, size_t size) override
    {
        if (failWrite) return false;
        written.emplace_back(data, data + size);
        return true;
    }
    bool read(uint8_t* data, size_t size) override
    {
        if (failRead || answer.size() != size) return false;
        std::memcpy(data, answer.data(), size);
        return true;
    }
    void measure(uint16_t temperature, uint16_t humidity)
    {
        answer.clear();
        for (uint16_t word : {temperature, humidity}) {
            const uint8_t bytes[2] = {static_cast<uint8_t>(word >> 8),
                                      static_cast<uint8_t>(word)};
            answer.insert(answer.end(), {bytes[0], bytes[1], plc::sht3xCrc(bytes, 2)});
        }
    }
};

float real(int32_t cell)
{
    float value = 0;
    std::memcpy(&value, &cell, sizeof(value));
    return value;
}

}  // namespace

void setUp() {}
void tearDown() {}

// ---- template

static void test_template_follows_its_input()
{
    FakePin pin;
    plc::TemplateComponent component(&pin, false);
    TEST_ASSERT_TRUE(component.begin());
    int32_t in = 1;
    int32_t out = 0;
    TEST_ASSERT_TRUE(component.update(&in, &out, false) == UpdateStatus::kOk);
    TEST_ASSERT_TRUE(pin.level);
    TEST_ASSERT_EQUAL_INT32(1, out);
    component.safeState();
    TEST_ASSERT_FALSE(pin.level);
}

static void test_inverted_template_rests_high()
{
    FakePin pin;
    plc::TemplateComponent component(&pin, true);
    TEST_ASSERT_TRUE(component.begin());
    TEST_ASSERT_TRUE(pin.level);
    int32_t in = 1;
    int32_t out = 0;
    component.update(&in, &out, false);
    TEST_ASSERT_FALSE(pin.level);
    component.safeState();
    TEST_ASSERT_TRUE(pin.level);
}

static void test_template_reports_a_missing_or_failing_pin()
{
    plc::TemplateComponent none(nullptr, false);
    TEST_ASSERT_FALSE(none.begin());
    none.safeState();
    FakePin pin;
    pin.fails = true;
    plc::TemplateComponent component(&pin, false);
    TEST_ASSERT_FALSE(component.begin());
    int32_t in = 1;
    int32_t out = 0;
    TEST_ASSERT_TRUE(component.update(&in, &out, false) == UpdateStatus::kError);
    TEST_ASSERT_EQUAL_INT32(0, out);
}

// ---- sht3x

static void test_crc_of_the_data_sheet()
{
    const uint8_t data[2] = {0xBE, 0xEF};
    TEST_ASSERT_EQUAL_HEX8(0x92, plc::sht3xCrc(data, 2));
}

static void test_begin_starts_a_measurement()
{
    FakeDevice device;
    plc::Sht3x sensor(&device);
    TEST_ASSERT_TRUE(sensor.begin());
    TEST_ASSERT_EQUAL_size_t(1, device.written.size());
    const std::vector<uint8_t> command = {0x24, 0x00};
    TEST_ASSERT_TRUE(device.written[0] == command);
}

static void test_update_converts_and_starts_the_next()
{
    FakeDevice device;
    plc::Sht3x sensor(&device);
    sensor.begin();
    int32_t out[2] = {};
    device.measure(0, 0);
    TEST_ASSERT_TRUE(sensor.update(nullptr, out, false) == UpdateStatus::kOk);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -45.0f, real(out[0]));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, real(out[1]));
    device.measure(0xFFFF, 0xFFFF);
    sensor.update(nullptr, out, false);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 130.0f, real(out[0]));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, real(out[1]));
    device.measure(0x6666, 0x8000);  // 25 degrees, 50 %
    sensor.update(nullptr, out, false);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 25.0f, real(out[0]));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 50.0f, real(out[1]));
    TEST_ASSERT_EQUAL_size_t(4, device.written.size());
}

static void test_bad_answers_are_errors_and_keep_the_values()
{
    FakeDevice device;
    plc::Sht3x sensor(&device);
    sensor.begin();
    for (size_t byte = 0; byte < 6; ++byte) {
        device.measure(0x6666, 0x8000);
        device.answer[byte] ^= 1;
        int32_t out[2] = {7, 8};
        TEST_ASSERT_TRUE(sensor.update(nullptr, out, false) == UpdateStatus::kError);
        TEST_ASSERT_EQUAL_INT32(7, out[0]);
        TEST_ASSERT_EQUAL_INT32(8, out[1]);
    }
    device.measure(1, 2);
    int32_t out[2] = {};
    device.failRead = true;
    TEST_ASSERT_TRUE(sensor.update(nullptr, out, false) == UpdateStatus::kError);
    device.failRead = false;
    device.failWrite = true;
    TEST_ASSERT_TRUE(sensor.update(nullptr, out, false) == UpdateStatus::kError);
    TEST_ASSERT_FALSE(sensor.begin());
}

static void test_absent_sensor_fails()
{
    plc::Sht3x sensor(nullptr);
    TEST_ASSERT_FALSE(sensor.begin());
    int32_t out[2] = {};
    TEST_ASSERT_TRUE(sensor.update(nullptr, out, false) == UpdateStatus::kError);
}

// ---- both are accepted by the host, with valid descriptors

static void test_the_host_takes_both_and_serves_them()
{
    FakeClock clock;
    FakePin pin;
    FakeDevice device;
    device.measure(0x6666, 0x8000);
    plc::TemplateComponent lamp(&pin, false);
    plc::Sht3x sensor(&device);
    std::unique_ptr<plc::ComponentHost> host{new plc::ComponentHost(clock)};
    TEST_ASSERT_TRUE(host->add("lamp", lamp));
    TEST_ASSERT_TRUE(host->add("ambient", sensor));
    TEST_ASSERT_EQUAL_size_t(2, host->firstShortCommandTimeout(10));
    TEST_ASSERT_NOT_NULL(host->find(plc::componentTypeKey("sht3x"), "ambient", 7));
    TEST_ASSERT_NOT_NULL(host->find(plc::componentTypeKey("template"), "lamp", 4));
    for (int i = 0; i < 100; ++i) {
        host->serviceAll();
        clock.advanceMs(10);
    }
    // One begin, then a command at each period of 500 ms.
    TEST_ASSERT_EQUAL_size_t(2, device.written.size());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_template_follows_its_input);
    RUN_TEST(test_inverted_template_rests_high);
    RUN_TEST(test_template_reports_a_missing_or_failing_pin);
    RUN_TEST(test_crc_of_the_data_sheet);
    RUN_TEST(test_begin_starts_a_measurement);
    RUN_TEST(test_update_converts_and_starts_the_next);
    RUN_TEST(test_bad_answers_are_errors_and_keep_the_values);
    RUN_TEST(test_absent_sensor_fails);
    RUN_TEST(test_the_host_takes_both_and_serves_them);
    return UNITY_END();
}
