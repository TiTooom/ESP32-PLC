// Standard blocks, version 1 (docs/program-format.md).
#pragma once

#include <plc/block.h>

namespace plc {

// Adds the blocks of keys 1 to 9. False if one of them could not be added (key taken
// or registry full); the others may have been added.
bool registerStandardBlocks(BlockRegistry& registry);

}  // namespace plc
