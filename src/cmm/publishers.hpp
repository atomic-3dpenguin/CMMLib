// publishers.hpp
#pragma once

#include <cstdint>
#include "source_tag.hpp"
#include "cmm.hpp"

namespace ph {

// ------------------------------
// Transport frame hints (minimal)
// ------------------------------
// You likely already have a CAN/USB framing layer.
// These are intentionally tiny and can be replaced by your real frame structs.

struct CanTxFrame {
    uint32_t can_id = 0;      // arbitration ID
    uint8_t  dlc = 0;
    uint8_t  data[8] = {0};
};

struct UsbTxPacket {
    // Could be CDC write, bulk endpoint, etc.
    // Keep it simple: a pointer/len would be typical.
    const uint8_t* data = nullptr;
    uint16_t len = 0;
};

// --------------------------------------
// CANPublisher (no heap, no virtual)
// --------------------------------------
// Requirements for CanDriverT:
//   bool send(const CanTxFrame& f);
//
// Encoding suggestion (response):
//   data[0] = response code
//   data[1] = arg echo (optional)
//   data[2..3] = cmd_id (LE)
//   data[4..7] = seq (LE, 32-bit)  (or truncate if you prefer)
//
// NOTE: You can choose a different packing; the key is correlation survives.

template <typename CanDriverT>
class CanPublisher final : public ResponsePublisherPort<CanPublisher<CanDriverT>> {
public:
    explicit CanPublisher(CanDriverT& drv, uint8_t can_bus_index, uint32_t base_resp_can_id)
        : drv_(drv), can_bus_index_(can_bus_index), base_resp_can_id_(base_resp_can_id) {}

    void publish_impl(const Command& cmd, CommandResponse resp) {
        // Only publish if this command originated from CAN (optional policy).
        if (tag::channel(cmd.corr.source_tag) != tag::Channel::CAN) {
            return;
        }

        const uint32_t node_id = tag::endpoint(cmd.corr.source_tag);
        (void)node_id; // if you want per-node routing, incorporate it into can_id

        CanTxFrame f{};
        f.can_id = base_resp_can_id_; // could also incorporate node_id or use separate reply IDs per node
        f.dlc = 8;

        f.data[0] = uint8_t(resp);
        f.data[1] = cmd.arg;
        const uint16_t cid = uint16_t(cmd.id);
        f.data[2] = uint8_t(cid & 0xFF);
        f.data[3] = uint8_t((cid >> 8) & 0xFF);

        const uint32_t seq = cmd.corr.seq;
        f.data[4] = uint8_t(seq & 0xFF);
        f.data[5] = uint8_t((seq >> 8) & 0xFF);
        f.data[6] = uint8_t((seq >> 16) & 0xFF);
        f.data[7] = uint8_t((seq >> 24) & 0xFF);

        (void)drv_.send(f);
    }

    // Helper: create correlation for incoming CAN message
    ph::CorrelationId make_corr_from_can(uint32_t can_node_id, uint32_t seq) const {
        return ph::CorrelationId{ ph::tag::can(can_bus_index_, can_node_id), seq };
    }

private:
    CanDriverT& drv_;
    uint8_t can_bus_index_ = 0;
    uint32_t base_resp_can_id_ = 0;
};

// --------------------------------------
// USBPublisher (no heap, no virtual)
// --------------------------------------
// Requirements for UsbDriverT:
//   bool write(const uint8_t* data, uint16_t len);
//
// Encoding suggestion (response packet):
//   [0]  = response code
//   [1]  = arg echo
//   [2..3] = cmd_id (LE)
//   [4..7] = seq (LE)
//   (Optional additional bytes can be appended by the comm channel for status queries)

template <typename UsbDriverT>
class UsbPublisher final : public ResponsePublisherPort<UsbPublisher<UsbDriverT>> {
public:
    explicit UsbPublisher(UsbDriverT& drv, uint8_t usb_port_or_group)
        : drv_(drv), usb_port_or_group_(usb_port_or_group) {}

    void publish_impl(const Command& cmd, CommandResponse resp) {
        if (tag::channel(cmd.corr.source_tag) != tag::Channel::USB) {
            return;
        }

        uint8_t pkt[8] = {0};
        pkt[0] = uint8_t(resp);
        pkt[1] = cmd.arg;

        const uint16_t cid = uint16_t(cmd.id);
        pkt[2] = uint8_t(cid & 0xFF);
        pkt[3] = uint8_t((cid >> 8) & 0xFF);

        const uint32_t seq = cmd.corr.seq;
        pkt[4] = uint8_t(seq & 0xFF);
        pkt[5] = uint8_t((seq >> 8) & 0xFF);
        pkt[6] = uint8_t((seq >> 16) & 0xFF);
        pkt[7] = uint8_t((seq >> 24) & 0xFF);

        (void)drv_.write(pkt, sizeof(pkt));
    }

    // Helper: create correlation for incoming USB message
    ph::CorrelationId make_corr_from_usb(uint32_t session_or_if, uint32_t seq) const {
        return ph::CorrelationId{ ph::tag::usb(usb_port_or_group_, session_or_if), seq };
    }

private:
    UsbDriverT& drv_;
    uint8_t usb_port_or_group_ = 0;
};

} // namespace ph
