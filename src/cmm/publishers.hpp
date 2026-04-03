// publishers.hpp
#pragma once

/** @file publishers.hpp
 *  @brief Generic CRTP publisher base and transport specialization point.
 */

#include <cstdint>

#include "cmm.hpp"
#include "source_tag.hpp"

namespace ph {

/**
 * @brief Generic CRTP base for response publishers that emit transport-specific frames.
 *
 * @tparam Derived Concrete publisher type.
 * @tparam CommandT Command envelope type.
 * @tparam FrameT Transport frame type assembled before transmission.
 */
template <typename Derived, typename CommandT, typename FrameT>
class TaggedFramePublisher : public ResponsePublisherPort<Derived, CommandT> {
public:
    /** @brief Publish a response if the command correlation channel matches the transport. */
    void publish_impl(const CommandT& cmd, CommandResponse resp) {
        Derived& derived = static_cast<Derived&>(*this);
        if (tag::channel(cmd.corr.source_tag) != derived.channel_impl()) {
            return;
        }

        FrameT frame{};
        if (!derived.encode_frame_impl(cmd, resp, frame)) {
            return;
        }

        derived.send_frame_impl(frame);
    }

protected:
    /** @brief Return the first payload byte or zero if the command payload is empty. */
    static uint8_t first_payload_byte(const CommandT& cmd) {
        return (cmd.payload_size > 0u) ? cmd.payload[0] : 0u;
    }

    /** @brief Encode the standard 8-byte response payload shared by the built-in transports. */
    static void encode_topic_and_seq(const CommandT& cmd, uint8_t (&data)[8], CommandResponse resp) {
        data[0] = static_cast<uint8_t>(resp);
        data[1] = first_payload_byte(cmd);
        data[2] = static_cast<uint8_t>(cmd.topic & 0xFFu);
        data[3] = static_cast<uint8_t>((cmd.topic >> 8) & 0xFFu);

        const uint32_t seq = cmd.corr.seq;
        data[4] = static_cast<uint8_t>(seq & 0xFFu);
        data[5] = static_cast<uint8_t>((seq >> 8) & 0xFFu);
        data[6] = static_cast<uint8_t>((seq >> 16) & 0xFFu);
        data[7] = static_cast<uint8_t>((seq >> 24) & 0xFFu);
    }
};

/** @brief Primary template for transport-specific response publishers. */
template <tag::Channel ChannelV, typename CommandT, typename DriverT>
class TransportPublisher;

} // namespace ph
