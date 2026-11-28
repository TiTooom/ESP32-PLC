// ESP32 PLC firmware entry point.
#include <Arduino.h>

#include <plc/block.h>
#include <plc/controller.h>
#include <plc/memory.h>
#include <plc/ports.h>
#include <plc/program.h>
#include <plc/standard_blocks.h>

#include <generated_board.h>  // the board profile of the build environment

namespace {

// Engine objects live in static storage: they are too large for a task stack.
[[gnu::used]] plc::BlockRegistry blockRegistry;
[[gnu::used]] plc::Program program;
[[gnu::used]] plc::Memory memory;

}  // namespace

void setup()
{
    Serial.begin(115200);
    Serial.println(plc::generated::kBoard.name);
}

void loop()
{
    delay(1000);
}
