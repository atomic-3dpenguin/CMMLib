// cmmlib.hpp
#pragma once

/** @file cmmlib.hpp
 *  @brief Umbrella header that includes the full public CMMLib API.
 */

#include "can_publisher.hpp"
#include "cmm.hpp"
#include "publishers.hpp"
#include "source_tag.hpp"
#include "usb_publisher.hpp"

namespace ph::tag {

static_assert(channels_are_unique_v<CanChannel, UsbChannel>,
              "Built-in channels must use unique channel numbers");

} // namespace ph::tag
