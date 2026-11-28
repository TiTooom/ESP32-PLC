// ESP32 PLC firmware entry point.
#include <Arduino.h>
#include <Wire.h>

#include <plc/block.h>
#include <plc/board_io.h>
#include <plc/controller.h>
#include <plc/esp32_hardware.h>
#include <plc/memory.h>
#include <plc/ports.h>
#include <plc/program.h>
#include <plc/standard_blocks.h>

#include <generated_board.h>  // the board profile of the build environment

namespace {

using plc::generated::kBoard;

// Engine objects live in static storage: they are too large for a task stack.
[[gnu::used]] plc::BlockRegistry blockRegistry;
[[gnu::used]] plc::Program program;
[[gnu::used]] plc::Memory memory;

plc::Esp32Pins pins;
plc::Esp32Clock boardClock;
plc::Esp32I2cBus firstBus(Wire);
#if SOC_I2C_NUM > 1
plc::Esp32I2cBus secondBus(Wire1);
plc::Esp32I2cBus* const chipBuses[] = {&firstBus, &secondBus};
plc::I2cBus* const buses[] = {&firstBus, &secondBus};
#else
plc::Esp32I2cBus* const chipBuses[] = {&firstBus};
plc::I2cBus* const buses[] = {&firstBus};
#endif
static_assert(kBoard.i2cBusCount <= sizeof(buses) / sizeof(buses[0]),
              "the board has more I2C buses than the chip");

plc::BoardIo boardIo(kBoard, pins, buses, kBoard.i2cBusCount, boardClock);
const plc::OutputImage rest = plc::safeOutputImage(kBoard);
bool outputsDriven = false;

}  // namespace

void setup()
{
    // The outputs go to rest before anything else: an expander keeps what it drove
    // before a restart. A bus that fails to start makes its transactions fail.
    for (size_t i = 0; i < kBoard.i2cBusCount; ++i) {
        chipBuses[i]->begin(kBoard.i2cBuses[i]);
    }
    const bool ready = boardIo.begin();
    outputsDriven = boardIo.writeOutputs(rest);

    Serial.begin(115200);
    Serial.println(kBoard.name);
    if (!ready || !outputsDriven) Serial.println("Board inputs or outputs not ready");
}

// No program runs yet: the outputs are held at rest.
void loop()
{
    const bool driven = boardIo.writeOutputs(rest);
    if (driven != outputsDriven) {
        outputsDriven = driven;
        Serial.println(driven ? "Outputs at rest" : "Outputs not driven");
    }
    delay(100);
}
