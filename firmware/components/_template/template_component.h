// Model of a component: copy this folder, rename it and its files, then write your own.
// This one drives a pin from a program, with an optional inversion.
#pragma once

#include <cstdint>

#include <plc/component.h>
#include <plc/resources.h>

namespace plc {

class TemplateComponent final : public Component {
public:
    // The resources then the parameters, in the order of component.json.
    TemplateComponent(OutputPin* output, bool inverted)
        : output_(output), inverted_(inverted)
    {
    }

    const ComponentDescriptor& descriptor() const override;
    bool begin() override;
    UpdateStatus update(const int32_t* inputs, int32_t* outputs, bool start) override;
    void safeState() override;

private:
    bool drive(bool on);

    OutputPin* const output_;  // nullptr if the board could not give it
    const bool inverted_;
};

}  // namespace plc
