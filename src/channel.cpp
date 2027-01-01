//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
// c++
#include <utility>
#include <iterator>
#include <mutex>

#include "hce/channel.hpp"
#include "hce/fatal.hpp"

namespace hce {
namespace channel {

bool acquire_default(void* /*noop*/) { return true; }

} // channel
} // hce
