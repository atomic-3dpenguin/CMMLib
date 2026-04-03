// source_tag.hpp
#pragma once

/** @file source_tag.hpp
 *  @brief Helpers for packing and validating transport source tags.
 */

#include <cstdint>
#include <type_traits>

namespace ph::tag {

// 32-bit source_tag layout (deterministic, fixed):
// [31:28] Channel (4 bits)  -> CAN, USB, etc.
// [27:20] Instance (8 bits) -> CAN bus index, USB port/interface group, etc.
// [19:0 ] Endpoint (20 bits)-> CAN node-id, USB session-id, interface#, etc.
//
// Rationale:
// - top nibble quickly selects the publisher without lookups
// - instance supports multiple CAN buses / multiple USB interfaces
// - endpoint is big enough for most practical IDs

/** @brief Channel identifier type stored in the upper nibble of a source tag. */
using Channel = uint8_t;

/** @brief Compile-time wrapper for a channel identifier value. */
template <Channel Value>
using channel_id = std::integral_constant<Channel, Value>;

/** @brief Compile-time predicate that checks whether a pack of channel IDs is unique. */
template <typename... ChannelIds>
struct channels_are_unique : std::true_type {};

template <typename First, typename... Rest>
struct channels_are_unique<First, Rest...>
    : std::bool_constant<((First::value != Rest::value) && ...) &&
                         channels_are_unique<Rest...>::value> {};

template <typename... ChannelIds>
inline constexpr bool channels_are_unique_v = channels_are_unique<ChannelIds...>::value;

/** @brief Trigger a compile-time error if any channel IDs in the pack are reused. */
template <typename... ChannelIds>
constexpr void assert_unique_channels() {
    static_assert(channels_are_unique_v<ChannelIds...>,
                  "Duplicate channel number assigned to multiple implementations");
}

constexpr uint32_t CHANNEL_SHIFT  = 28;
constexpr uint32_t INSTANCE_SHIFT = 20;

constexpr uint32_t CHANNEL_MASK   = 0xFu;
constexpr uint32_t INSTANCE_MASK  = 0xFFu;
constexpr uint32_t ENDPOINT_MASK  = 0xFFFFFu;

/** @brief Pack a channel, instance, and endpoint into a 32-bit source tag. */
constexpr uint32_t make(Channel ch, uint8_t instance, uint32_t endpoint) {
    return ( (uint32_t(ch) & CHANNEL_MASK)   << CHANNEL_SHIFT  ) |
           ( (uint32_t(instance) & INSTANCE_MASK) << INSTANCE_SHIFT ) |
           ( endpoint & ENDPOINT_MASK );
}

/** @brief Extract the channel field from a packed source tag. */
constexpr Channel  channel(uint32_t source_tag) {
    return Channel((source_tag >> CHANNEL_SHIFT) & CHANNEL_MASK);
}

/** @brief Extract the transport instance field from a packed source tag. */
constexpr uint8_t  instance(uint32_t source_tag) {
    return uint8_t((source_tag >> INSTANCE_SHIFT) & INSTANCE_MASK);
}

/** @brief Extract the endpoint field from a packed source tag. */
constexpr uint32_t endpoint(uint32_t source_tag) {
    return (source_tag & ENDPOINT_MASK);
}

} // namespace ph::tag
