#include <plc/block.h>

namespace plc {

bool fitsEngine(const BlockType& type)
{
    return type.pinCount <= kMaxPins && type.stateSize <= kBlockStateSize &&
           (type.pinCount == 0 || type.pins != nullptr);
}

bool BlockRegistry::add(const BlockType& type)
{
    if (count_ >= kMaxBlockTypes || type.step == nullptr || !fitsEngine(type) ||
        find(type.typeKey) != nullptr) {
        return false;
    }
    // A STRING pin is bound to a variable: only components have them.
    for (size_t i = 0; i < type.pinCount; ++i) {
        if (type.pins[i].type == ValueType::kString) return false;
    }
    types_[count_] = &type;
    ++count_;
    return true;
}

const BlockType* BlockRegistry::find(uint32_t typeKey) const
{
    for (size_t i = 0; i < count_; ++i) {
        if (types_[i]->typeKey == typeKey) {
            return types_[i];
        }
    }
    return nullptr;
}

}  // namespace plc
