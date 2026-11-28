// Little-endian reads, one byte at a time: no alignment requirement.
#pragma once

#include <cstdint>

namespace plc {

inline uint16_t readU16(const uint8_t* at)
{
    return static_cast<uint16_t>(at[0] | (at[1] << 8));
}

inline uint32_t readU32(const uint8_t* at)
{
    return static_cast<uint32_t>(readU16(at)) | (static_cast<uint32_t>(readU16(at + 2)) << 16);
}

inline int32_t readI32(const uint8_t* at) { return static_cast<int32_t>(readU32(at)); }

}  // namespace plc
