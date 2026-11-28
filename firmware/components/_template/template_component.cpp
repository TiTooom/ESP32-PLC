#include <template_component.h>

namespace plc {
namespace {

// Inputs first, then outputs.
const PinInfo kPins[] = {
    {"ON", ValueType::kBool, PinDirection::kInput},
    {"STATE", ValueType::kBool, PinDirection::kOutput},
};

const ComponentDescriptor kDescriptor = {
    "template",  // the "type" of component.json
    1,           // version of the pins
    kPins,
    2,
    20,     // periodMs between two updates
    5,      // maxCallMs
    200,    // commandTimeoutMs: at rest if the program stops giving orders
    false,  // hasCommand
    false,  // critical
    false,  // updatesWhenStopped
};

}  // namespace

const ComponentDescriptor& TemplateComponent::descriptor() const
{
    return kDescriptor;
}

bool TemplateComponent::begin()
{
    return drive(false);
}

UpdateStatus TemplateComponent::update(const int32_t* inputs, int32_t* outputs, bool)
{
    const bool on = inputs[0] != 0;
    if (!drive(on)) return UpdateStatus::kError;
    outputs[0] = on ? 1 : 0;
    return UpdateStatus::kOk;
}

void TemplateComponent::safeState()
{
    drive(false);
}

bool TemplateComponent::drive(bool on)
{
    return output_ != nullptr && output_->write(on != inverted_);
}

}  // namespace plc
