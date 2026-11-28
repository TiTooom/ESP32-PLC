#include <plc/memory.h>

#include <cstring>

namespace plc {

void Memory::reset(const Program& program)
{
    std::memset(&output, 0, sizeof(output));
    std::memset(memoryBits, 0, sizeof(memoryBits));
    std::memset(strings, 0, sizeof(strings));
    std::memset(pins, 0, sizeof(pins));
    std::memset(states_, 0, sizeof(states_));

    // The accessors return empty values beyond the declared counts.
    for (size_t i = 0; i < kMaxDataCells; ++i) {
        data[i] = program.initialData(i);
    }
    for (size_t i = 0; i < kMaxStrings; ++i) {
        const StringInit init = program.initialString(i);
        strings[i].capacity = init.capacity;
        strings[i].length = init.length;
        std::memcpy(strings[i].text, init.text, init.length);
    }
}

}  // namespace plc
