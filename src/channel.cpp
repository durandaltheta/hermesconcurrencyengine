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

interface::cancellable_t::~cancellable_t() { }

} // channel
} // hce
