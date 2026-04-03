// usb_publisher.hpp
#pragma once

/** @file usb_publisher.hpp
 *  @brief Built-in USB transport publisher specialization.
 */

#include <cstdint>

#include "publishers.hpp"

namespace ph::tag {

/** @brief Built-in source-tag channel number reserved for USB transports. */
constexpr Channel kUsbChannel = 0x2u;
/** @brief Compile-time channel ID wrapper for USB transports. */
using UsbChannel = channel_id<kUsbChannel>;

/** @brief Convenience constructor for a source tag originating from USB. */
constexpr uint32_t usb(uint8_t usb_port_or_group, uint32_t usb_session_or_if) {
    return make(kUsbChannel, usb_port_or_group, usb_session_or_if);
}

} // namespace ph::tag

namespace ph {

/** @brief Minimal USB response packet used by the built-in USB publisher. */
struct UsbTxPacket {
    const uint8_t* data = nullptr;
    uint16_t len = 0;
};

/**
 * @brief Built-in USB response publisher.
 *
 * This specialization emits packets only for commands whose correlation tag identifies
 * the USB channel.
 */
template <typename CommandT, typename UsbDriverT>
class TransportPublisher<tag::kUsbChannel, CommandT, UsbDriverT> final
    : public TaggedFramePublisher<TransportPublisher<tag::kUsbChannel, CommandT, UsbDriverT>, CommandT, UsbTxPacket> {
public:
    /** @brief Construct a USB publisher using a caller-owned USB driver. */
    explicit TransportPublisher(UsbDriverT& drv, uint8_t usb_port_or_group)
        : drv_(drv), usb_port_or_group_(usb_port_or_group) {}

    /** @brief Return the channel number handled by this publisher. */
    tag::Channel channel_impl() const { return tag::kUsbChannel; }

    /** @brief Encode a command response into a USB packet. */
    bool encode_frame_impl(const CommandT& cmd, CommandResponse resp, UsbTxPacket& packet) {
        this->encode_topic_and_seq(cmd, tx_buffer_, resp);
        packet.data = tx_buffer_;
        packet.len = sizeof(tx_buffer_);
        return true;
    }

    /** @brief Send an encoded USB packet using the driver. */
    void send_frame_impl(const UsbTxPacket& packet) {
        (void)drv_.write(packet.data, packet.len);
    }

    /** @brief Build a correlation ID for an inbound USB command. */
    CorrelationId make_corr_from_usb(uint32_t session_or_if, uint32_t seq) const {
        return CorrelationId{tag::usb(usb_port_or_group_, session_or_if), seq};
    }

private:
    UsbDriverT& drv_;
    uint8_t usb_port_or_group_ = 0;
    uint8_t tx_buffer_[8] = {0};
};

/** @brief Alias for the built-in USB transport publisher specialization. */
template <typename CommandT, typename UsbDriverT>
using UsbPublisher = TransportPublisher<tag::kUsbChannel, CommandT, UsbDriverT>;

} // namespace ph
