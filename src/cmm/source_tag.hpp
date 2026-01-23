// source_tag.hpp
#pragma once
#include <cstdint>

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

enum class Channel : uint8_t {
    CAN = 0x1,
    USB = 0x2,
    // Reserve more:
    // SPARKS = 0x3,
    // TEST   = 0x4,
};

constexpr uint32_t CHANNEL_SHIFT  = 28;
constexpr uint32_t INSTANCE_SHIFT = 20;

constexpr uint32_t CHANNEL_MASK   = 0xFu;
constexpr uint32_t INSTANCE_MASK  = 0xFFu;
constexpr uint32_t ENDPOINT_MASK  = 0xFFFFFu;

constexpr uint32_t make(Channel ch, uint8_t instance, uint32_t endpoint) {
    return ( (uint32_t(ch) & CHANNEL_MASK)   << CHANNEL_SHIFT  ) |
           ( (uint32_t(instance) & INSTANCE_MASK) << INSTANCE_SHIFT ) |
           ( endpoint & ENDPOINT_MASK );
}

constexpr Channel  channel(uint32_t source_tag) {
    return Channel((source_tag >> CHANNEL_SHIFT) & CHANNEL_MASK);
}

constexpr uint8_t  instance(uint32_t source_tag) {
    return uint8_t((source_tag >> INSTANCE_SHIFT) & INSTANCE_MASK);
}

constexpr uint32_t endpoint(uint32_t source_tag) {
    return (source_tag & ENDPOINT_MASK);
}

// Convenience constructors (semantic naming)
constexpr uint32_t can(uint8_t can_bus_index, uint32_t can_node_id) {
    // can_node_id can be 11-bit (standard) or 29-bit (extended) — you choose how you store it.
    // If you want strictness, clamp/validate at the caller.
    return make(Channel::CAN, can_bus_index, can_node_id);
}

constexpr uint32_t usb(uint8_t usb_port_or_group, uint32_t usb_session_or_if) {
    return make(Channel::USB, usb_port_or_group, usb_session_or_if);
}

} // namespace ph::tag
