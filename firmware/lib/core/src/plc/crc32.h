// CRC-32, reflected, polynomial 0xEDB88320.
#pragma once

#include <cstddef>
#include <cstdint>

namespace plc {

// Chainable: pass the result of a previous call as seed to continue it.
uint32_t crc32(const void* data, size_t size, uint32_t seed = 0);

}  // namespace plc
