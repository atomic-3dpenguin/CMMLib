// can_publisher.hpp
#pragma once

/** @file can_publisher.hpp
 *  @brief Built-in CAN transport publisher specialization.
 */

#include <cstdint>

#include "publishers.hpp"

namespace ph::tag {

/** @brief Built-in source-tag channel number reserved for CAN transports. */
constexpr Channel kCanChannel = 0x1u;
/** @brief Compile-time channel ID wrapper for CAN transports. */
using CanChannel = channel_id<kCanChannel>;

/** @brief Convenience constructor for a source tag originating from CAN. */
constexpr uint32_t can(uint8_t can_bus_index, uint32_t can_node_id) {
    return make(kCanChannel, can_bus_index, can_node_id);
}

} // namespace ph::tag

namespace ph {

/** @brief Minimal CAN response frame used by the built-in CAN publisher. */
struct CanTxFrame {
    uint32_t can_id = 0;
    uint8_t dlc = 0;
    uint8_t data[8] = {0};
};

/**
 * @brief Built-in CAN response publisher.
 *
 * This specialization emits frames only for commands whose correlation tag identifies
 * the CAN channel.
 */
template <typename CommandT, typename CanDriverT>
class TransportPublisher<tag::kCanChannel, CommandT, CanDriverT> final
    : public TaggedFramePublisher<TransportPublisher<tag::kCanChannel, CommandT, CanDriverT>, CommandT, CanTxFrame> {
public:
    /** @brief Construct a CAN publisher using a caller-owned CAN driver. */
    explicit TransportPublisher(CanDriverT& drv, uint8_t can_bus_index, uint32_t base_resp_can_id)
        : drv_(drv), can_bus_index_(can_bus_index), base_resp_can_id_(base_resp_can_id) {}

    /** @brief Return the channel number handled by this publisher. */
    tag::Channel channel_impl() const { return tag::kCanChannel; }

    /** @brief Encode a command response into a CAN frame. */
    bool encode_frame_impl(const CommandT& cmd, CommandResponse resp, CanTxFrame& frame) const {
        frame.can_id = base_resp_can_id_;
        frame.dlc = 8;
        this->encode_topic_and_seq(cmd, frame.data, resp);
        return true;
    }

    /** @brief Send an encoded CAN frame using the driver. */
    void send_frame_impl(const CanTxFrame& frame) {
        (void)drv_.send(frame);
    }

    /** @brief Build a correlation ID for an inbound CAN command. */
    CorrelationId make_corr_from_can(uint32_t can_node_id, uint32_t seq) const {
        return CorrelationId{tag::can(can_bus_index_, can_node_id), seq};
    }

private:
    CanDriverT& drv_;
    uint8_t can_bus_index_ = 0;
    uint32_t base_resp_can_id_ = 0;
};

/** @brief Alias for the built-in CAN transport publisher specialization. */
template <typename CommandT, typename CanDriverT>
using CanPublisher = TransportPublisher<tag::kCanChannel, CommandT, CanDriverT>;

} // namespace ph
