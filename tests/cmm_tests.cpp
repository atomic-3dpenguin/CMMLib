#include <array>
#include <algorithm>
#include <vector>

#include <gtest/gtest.h>

#include "cmm/cmmlib.hpp"

namespace {

using Command = ph::BasicCommand<4>;

constexpr ph::TopicId kApplicationTopic = 0x1001u;
constexpr ph::TopicId kControlTopic = 0x1002u;
constexpr ph::TopicId kDiagnosticsTopic = 0x1003u;
constexpr ph::TopicId kRecoveryTopic = 0x1004u;

struct TestPolicy {
    static constexpr ph::CommandClass classify(ph::TopicId topic) {
        switch (topic) {
            case kControlTopic:
                return ph::CommandClass::CONTROL;
            case kDiagnosticsTopic:
                return ph::CommandClass::DIAGNOSTICS;
            case kRecoveryTopic:
                return ph::CommandClass::RECOVERY;
            default:
                return ph::CommandClass::APPLICATION;
        }
    }

    static constexpr bool is_allowed_in_mode(ph::CommandClass cls, ph::OperatingMode mode) {
        if (cls == ph::CommandClass::RECOVERY || cls == ph::CommandClass::CONTROL) {
            return true;
        }
        if (cls == ph::CommandClass::DIAGNOSTICS) {
            return mode == ph::OperatingMode::SELF_TEST || mode == ph::OperatingMode::SERVICE;
        }
        return mode == ph::OperatingMode::MANUAL || mode == ph::OperatingMode::AUTOMATIC;
    }
};

Command make_command(ph::TopicId topic,
                     ph::EndpointId source,
                     ph::EndpointId destination,
                     ph::DeliveryMode delivery,
                     uint32_t source_tag,
                     uint32_t seq) {
    Command cmd{};
    cmd.topic = topic;
    cmd.source = source;
    cmd.destination = destination;
    cmd.delivery = delivery;
    cmd.payload_size = 2;
    cmd.payload[0] = 0xABu;
    cmd.payload[1] = 0xCDu;
    cmd.corr = ph::CorrelationId{source_tag, seq};
    return cmd;
}

struct RecordingResponsePublisher final : public ph::ResponsePublisherPort<RecordingResponsePublisher, Command> {
    struct Event {
        Command command{};
        ph::CommandResponse response = ph::CommandResponse::ACK;
    };

    void publish_impl(const Command& cmd, ph::CommandResponse resp) {
        events.push_back(Event{cmd, resp});
    }

    std::vector<Event> events{};
};

struct RecordingHandler {
    bool return_value = true;
    size_t call_count = 0;
    Command last_command{};

    bool accept(const Command& cmd) {
        ++call_count;
        last_command = cmd;
        return return_value;
    }
};

struct StateRecorder {
    void on_state(ph::SystemState state) {
        seen.push_back(state);
    }

    std::vector<ph::SystemState> seen{};
};

struct ModeRecorder {
    void on_mode(ph::OperatingMode mode) {
        seen.push_back(mode);
    }

    std::vector<ph::OperatingMode> seen{};
};

struct FakeCanDriver {
    bool send(const ph::CanTxFrame& frame) {
        ++send_count;
        last_frame = frame;
        return true;
    }

    size_t send_count = 0;
    ph::CanTxFrame last_frame{};
};

struct FakeUsbDriver {
    bool write(const uint8_t* data, uint16_t len) {
        ++write_count;
        last_len = len;
        std::fill(last_payload.begin(), last_payload.end(), 0u);
        std::copy_n(data, len, last_payload.begin());
        return true;
    }

    size_t write_count = 0;
    uint16_t last_len = 0;
    std::array<uint8_t, 8> last_payload{};
};

struct TestFrame {
    uint8_t data[8] = {0};
};

class TestTaggedPublisher final
    : public ph::TaggedFramePublisher<TestTaggedPublisher, Command, TestFrame> {
public:
    explicit TestTaggedPublisher(ph::tag::Channel channel)
        : channel_(channel) {}

    ph::tag::Channel channel_impl() const { return channel_; }

    bool encode_frame_impl(const Command& cmd, ph::CommandResponse resp, TestFrame& frame) const {
        encode_topic_and_seq(cmd, frame.data, resp);
        return true;
    }

    void send_frame_impl(const TestFrame& frame) {
        ++send_count;
        last_frame = frame;
    }

    size_t send_count = 0;
    TestFrame last_frame{};

private:
    ph::tag::Channel channel_;
};

TEST(SourceTagTest, RoundTripsChannelInstanceAndEndpoint) {
    constexpr uint32_t tag_value = ph::tag::can(3u, 0x51u);

    EXPECT_EQ(ph::tag::channel(tag_value), ph::tag::kCanChannel);
    EXPECT_EQ(ph::tag::instance(tag_value), 3u);
    EXPECT_EQ(ph::tag::endpoint(tag_value), 0x51u);
}

TEST(SourceTagTest, ReportsUniqueChannelAssignmentsAtCompileTime) {
    EXPECT_TRUE((ph::tag::channels_are_unique_v<ph::tag::CanChannel, ph::tag::UsbChannel>));
    EXPECT_FALSE((ph::tag::channels_are_unique_v<ph::tag::CanChannel, ph::tag::channel_id<ph::tag::kCanChannel>>));
}

TEST(StaticCommandRouterTest, RoutesPointToPointToMatchingEndpoint) {
    RecordingHandler endpoint{};
    auto routes = std::array{
        ph::make_endpoint_route<Command, RecordingHandler, &RecordingHandler::accept>(0x11u, endpoint),
    };

    ph::StaticCommandRouter<Command> router(routes.data(), routes.size());
    const Command cmd = make_command(kApplicationTopic, 0x01u, 0x11u, ph::DeliveryMode::POINT_TO_POINT, 1u, 7u);

    EXPECT_TRUE(router.route(cmd));
    EXPECT_EQ(endpoint.call_count, 1u);
    EXPECT_EQ(endpoint.last_command.destination, 0x11u);
}

TEST(StaticCommandRouterTest, BroadcastDeliversToAllMatchingSubscribers) {
    RecordingHandler a{};
    RecordingHandler b{};
    auto subscriptions = std::array{
        ph::make_topic_subscription<Command, RecordingHandler, &RecordingHandler::accept>(kApplicationTopic, a),
        ph::make_topic_subscription<Command, RecordingHandler, &RecordingHandler::accept>(kApplicationTopic, b),
    };

    ph::StaticCommandRouter<Command> router(nullptr, 0u, subscriptions.data(), subscriptions.size());
    const Command cmd = make_command(kApplicationTopic,
                                     0x01u,
                                     ph::ENDPOINT_BROADCAST,
                                     ph::DeliveryMode::BROADCAST,
                                     1u,
                                     8u);

    EXPECT_TRUE(router.route(cmd));
    EXPECT_EQ(a.call_count, 1u);
    EXPECT_EQ(b.call_count, 1u);
}

TEST(StaticCommandRouterTest, BroadcastReturnsFailureIfAnySubscriberFails) {
    RecordingHandler a{};
    RecordingHandler b{};
    b.return_value = false;

    auto subscriptions = std::array{
        ph::make_topic_subscription<Command, RecordingHandler, &RecordingHandler::accept>(kApplicationTopic, a),
        ph::make_topic_subscription<Command, RecordingHandler, &RecordingHandler::accept>(kApplicationTopic, b),
    };

    ph::StaticCommandRouter<Command> router(nullptr, 0u, subscriptions.data(), subscriptions.size());
    const Command cmd = make_command(kApplicationTopic,
                                     0x01u,
                                     ph::ENDPOINT_BROADCAST,
                                     ph::DeliveryMode::BROADCAST,
                                     1u,
                                     9u);

    EXPECT_FALSE(router.route(cmd));
    EXPECT_EQ(a.call_count, 1u);
    EXPECT_EQ(b.call_count, 1u);
}

TEST(StaticCommandRouterTest, NotifiesStateAndModeListeners) {
    StateRecorder state{};
    ModeRecorder mode{};

    auto state_listeners = std::array{
        ph::make_state_listener<Command, StateRecorder, &StateRecorder::on_state>(state),
    };
    auto mode_listeners = std::array{
        ph::make_mode_listener<Command, ModeRecorder, &ModeRecorder::on_mode>(mode),
    };

    ph::StaticCommandRouter<Command> router(nullptr,
                                            0u,
                                            nullptr,
                                            0u,
                                            state_listeners.data(),
                                            state_listeners.size(),
                                            mode_listeners.data(),
                                            mode_listeners.size());

    router.on_system_state_changed(ph::SystemState::BUSY);
    router.on_operating_mode_changed(ph::OperatingMode::SELF_TEST);

    ASSERT_EQ(state.seen.size(), 1u);
    ASSERT_EQ(mode.seen.size(), 1u);
    EXPECT_EQ(state.seen[0], ph::SystemState::BUSY);
    EXPECT_EQ(mode.seen[0], ph::OperatingMode::SELF_TEST);
}

TEST(CommandModeManagerTest, CompletesDirectCommandAfterMatchingResult) {
    RecordingHandler endpoint{};
    RecordingResponsePublisher publisher{};
    StateRecorder state{};
    ModeRecorder mode{};

    auto routes = std::array{
        ph::make_endpoint_route<Command, RecordingHandler, &RecordingHandler::accept>(0x22u, endpoint),
    };
    auto state_listeners = std::array{
        ph::make_state_listener<Command, StateRecorder, &StateRecorder::on_state>(state),
    };
    auto mode_listeners = std::array{
        ph::make_mode_listener<Command, ModeRecorder, &ModeRecorder::on_mode>(mode),
    };

    ph::StaticCommandRouter<Command> router(routes.data(),
                                            routes.size(),
                                            nullptr,
                                            0u,
                                            state_listeners.data(),
                                            state_listeners.size(),
                                            mode_listeners.data(),
                                            mode_listeners.size());

    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher);

    manager.set_boot_complete(ph::OperatingMode::MANUAL);
    const Command cmd = make_command(kApplicationTopic, 0x01u, 0x22u, ph::DeliveryMode::POINT_TO_POINT, 2u, 17u);

    manager.on_command_received(cmd);

    ASSERT_EQ(publisher.events.size(), 2u);
    EXPECT_EQ(publisher.events[0].response, ph::CommandResponse::ACK);
    EXPECT_EQ(publisher.events[1].response, ph::CommandResponse::IN_PROGRESS);
    EXPECT_EQ(endpoint.call_count, 1u);
    EXPECT_EQ(manager.state(), ph::SystemState::BUSY);

    manager.on_command_result(ph::CommandResultEvent{cmd.corr, cmd.topic, 0x22u, cmd.source, true, 0u});

    ASSERT_EQ(publisher.events.size(), 3u);
    EXPECT_EQ(publisher.events[2].response, ph::CommandResponse::COMPLETED);
    EXPECT_EQ(manager.state(), ph::SystemState::IDLE);

    ASSERT_EQ(state.seen.size(), 3u);
    EXPECT_EQ(state.seen[0], ph::SystemState::IDLE);
    EXPECT_EQ(state.seen[1], ph::SystemState::BUSY);
    EXPECT_EQ(state.seen[2], ph::SystemState::IDLE);
    ASSERT_EQ(mode.seen.size(), 1u);
    EXPECT_EQ(mode.seen[0], ph::OperatingMode::MANUAL);
}

TEST(CommandModeManagerTest, RejectsPointToPointCommandWithoutEndpoint) {
    RecordingResponsePublisher publisher{};
    ph::StaticCommandRouter<Command> router(nullptr, 0u);
    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher);

    manager.set_boot_complete();
    Command cmd = make_command(kApplicationTopic, 0x01u, ph::ENDPOINT_NONE, ph::DeliveryMode::POINT_TO_POINT, 2u, 18u);

    manager.on_command_received(cmd);

    ASSERT_EQ(publisher.events.size(), 1u);
    EXPECT_EQ(publisher.events[0].response, ph::CommandResponse::ERROR_INVALID_PARAMETER);
}

TEST(CommandModeManagerTest, RejectsSecondDirectCommandWhileBusy) {
    RecordingHandler endpoint{};
    RecordingResponsePublisher publisher{};
    auto routes = std::array{
        ph::make_endpoint_route<Command, RecordingHandler, &RecordingHandler::accept>(0x31u, endpoint),
    };

    ph::StaticCommandRouter<Command> router(routes.data(), routes.size());
    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher);

    manager.set_boot_complete();
    const Command first = make_command(kApplicationTopic, 0x01u, 0x31u, ph::DeliveryMode::POINT_TO_POINT, 3u, 20u);
    const Command second = make_command(kApplicationTopic, 0x01u, 0x31u, ph::DeliveryMode::POINT_TO_POINT, 3u, 21u);

    manager.on_command_received(first);
    manager.on_command_received(second);

    ASSERT_EQ(publisher.events.size(), 3u);
    EXPECT_EQ(publisher.events[0].response, ph::CommandResponse::ACK);
    EXPECT_EQ(publisher.events[1].response, ph::CommandResponse::IN_PROGRESS);
    EXPECT_EQ(publisher.events[2].response, ph::CommandResponse::ERROR_BUSY);
    EXPECT_EQ(endpoint.call_count, 1u);
}

TEST(CommandModeManagerTest, AllowsBroadcastWhileBusyWhenConfigured) {
    RecordingHandler endpoint{};
    RecordingHandler subscriber{};
    RecordingResponsePublisher publisher{};

    auto routes = std::array{
        ph::make_endpoint_route<Command, RecordingHandler, &RecordingHandler::accept>(0x41u, endpoint),
    };
    auto subscriptions = std::array{
        ph::make_topic_subscription<Command, RecordingHandler, &RecordingHandler::accept>(kApplicationTopic, subscriber),
    };

    ph::StaticCommandRouter<Command> router(routes.data(), routes.size(), subscriptions.data(), subscriptions.size());
    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher, ph::CmmConfig{true});

    manager.set_boot_complete();
    const Command direct = make_command(kApplicationTopic, 0x01u, 0x41u, ph::DeliveryMode::POINT_TO_POINT, 4u, 30u);
    const Command broadcast = make_command(kApplicationTopic,
                                           0x01u,
                                           ph::ENDPOINT_BROADCAST,
                                           ph::DeliveryMode::BROADCAST,
                                           4u,
                                           31u);

    manager.on_command_received(direct);
    manager.on_command_received(broadcast);

    ASSERT_EQ(publisher.events.size(), 4u);
    EXPECT_EQ(publisher.events[0].response, ph::CommandResponse::ACK);
    EXPECT_EQ(publisher.events[1].response, ph::CommandResponse::IN_PROGRESS);
    EXPECT_EQ(publisher.events[2].response, ph::CommandResponse::ACK);
    EXPECT_EQ(publisher.events[3].response, ph::CommandResponse::COMPLETED);
    EXPECT_EQ(endpoint.call_count, 1u);
    EXPECT_EQ(subscriber.call_count, 1u);
}

TEST(CommandModeManagerTest, RouteFailureTransitionsToError) {
    RecordingResponsePublisher publisher{};
    ph::StaticCommandRouter<Command> router(nullptr, 0u);
    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher);

    manager.set_boot_complete();
    const Command cmd = make_command(kApplicationTopic, 0x01u, 0x55u, ph::DeliveryMode::POINT_TO_POINT, 5u, 40u);

    manager.on_command_received(cmd);

    ASSERT_EQ(publisher.events.size(), 3u);
    EXPECT_EQ(publisher.events[0].response, ph::CommandResponse::ACK);
    EXPECT_EQ(publisher.events[1].response, ph::CommandResponse::IN_PROGRESS);
    EXPECT_EQ(publisher.events[2].response, ph::CommandResponse::ERROR_COMMAND_FAILURE);
    EXPECT_EQ(manager.state(), ph::SystemState::ERROR);
}

TEST(CommandModeManagerTest, FaultFailsInflightCommand) {
    RecordingHandler endpoint{};
    RecordingResponsePublisher publisher{};
    auto routes = std::array{
        ph::make_endpoint_route<Command, RecordingHandler, &RecordingHandler::accept>(0x61u, endpoint),
    };

    ph::StaticCommandRouter<Command> router(routes.data(), routes.size());
    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher);

    manager.set_boot_complete();
    const Command cmd = make_command(kApplicationTopic, 0x01u, 0x61u, ph::DeliveryMode::POINT_TO_POINT, 6u, 50u);

    manager.on_command_received(cmd);
    manager.on_fault(ph::FaultEvent{0x22u, ph::FaultSeverity::ERROR, 0x61u});

    ASSERT_EQ(publisher.events.size(), 3u);
    EXPECT_EQ(publisher.events[2].response, ph::CommandResponse::ERROR_COMMAND_FAILURE);
    EXPECT_EQ(manager.state(), ph::SystemState::ERROR);
}

TEST(CommandModeManagerTest, ErrorStateAllowsRecoveryTopic) {
    RecordingHandler endpoint{};
    RecordingResponsePublisher publisher{};
    auto routes = std::array{
        ph::make_endpoint_route<Command, RecordingHandler, &RecordingHandler::accept>(0x71u, endpoint),
    };

    ph::StaticCommandRouter<Command> router(routes.data(), routes.size());
    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher);

    manager.set_boot_complete();
    manager.on_fault(ph::FaultEvent{0x44u, ph::FaultSeverity::CRITICAL, 0x71u});

    const Command recovery = make_command(kRecoveryTopic, 0x01u, 0x71u, ph::DeliveryMode::POINT_TO_POINT, 7u, 60u);
    manager.on_command_received(recovery);

    ASSERT_EQ(publisher.events.size(), 2u);
    EXPECT_EQ(publisher.events[0].response, ph::CommandResponse::ACK);
    EXPECT_EQ(publisher.events[1].response, ph::CommandResponse::IN_PROGRESS);
    EXPECT_EQ(endpoint.call_count, 1u);
}

TEST(CommandModeManagerTest, RejectsApplicationTopicInDisallowedMode) {
    RecordingHandler endpoint{};
    RecordingResponsePublisher publisher{};
    auto routes = std::array{
        ph::make_endpoint_route<Command, RecordingHandler, &RecordingHandler::accept>(0x81u, endpoint),
    };

    ph::StaticCommandRouter<Command> router(routes.data(), routes.size());
    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           RecordingResponsePublisher,
                           TestPolicy> manager(router, publisher);

    manager.set_boot_complete(ph::OperatingMode::SERVICE);
    const Command cmd = make_command(kApplicationTopic, 0x01u, 0x81u, ph::DeliveryMode::POINT_TO_POINT, 8u, 70u);

    manager.on_command_received(cmd);

    ASSERT_EQ(publisher.events.size(), 1u);
    EXPECT_EQ(publisher.events[0].response, ph::CommandResponse::ERROR_INVALID_COMMAND);
    EXPECT_EQ(endpoint.call_count, 0u);
}

TEST(TaggedFramePublisherTest, PublishesOnlyForMatchingChannel) {
    TestTaggedPublisher publisher(ph::tag::kCanChannel);

    const Command matching = make_command(kApplicationTopic,
                                          0x01u,
                                          0x11u,
                                          ph::DeliveryMode::POINT_TO_POINT,
                                          ph::tag::can(0u, 0x12u),
                                          0x11223344u);
    const Command mismatched = make_command(kApplicationTopic,
                                            0x01u,
                                            0x11u,
                                            ph::DeliveryMode::POINT_TO_POINT,
                                            ph::tag::usb(0u, 0x22u),
                                            0x99u);

    publisher.publish(matching, ph::CommandResponse::COMPLETED);
    publisher.publish(mismatched, ph::CommandResponse::COMPLETED);

    ASSERT_EQ(publisher.send_count, 1u);
    EXPECT_EQ(publisher.last_frame.data[0], static_cast<uint8_t>(ph::CommandResponse::COMPLETED));
    EXPECT_EQ(publisher.last_frame.data[1], 0xABu);
    EXPECT_EQ(publisher.last_frame.data[2], static_cast<uint8_t>(kApplicationTopic & 0xFFu));
    EXPECT_EQ(publisher.last_frame.data[3], static_cast<uint8_t>((kApplicationTopic >> 8) & 0xFFu));
    EXPECT_EQ(publisher.last_frame.data[4], 0x44u);
    EXPECT_EQ(publisher.last_frame.data[5], 0x33u);
    EXPECT_EQ(publisher.last_frame.data[6], 0x22u);
    EXPECT_EQ(publisher.last_frame.data[7], 0x11u);
}

TEST(CanPublisherTest, EncodesAndSendsCanFrame) {
    FakeCanDriver driver{};
    ph::CanPublisher<Command, FakeCanDriver> publisher(driver, 2u, 0x600u);
    const Command cmd = make_command(kControlTopic,
                                     0x01u,
                                     0x11u,
                                     ph::DeliveryMode::POINT_TO_POINT,
                                     ph::tag::can(2u, 0x55u),
                                     0x01020304u);

    publisher.publish(cmd, ph::CommandResponse::ACK);

    ASSERT_EQ(driver.send_count, 1u);
    EXPECT_EQ(driver.last_frame.can_id, 0x600u);
    EXPECT_EQ(driver.last_frame.dlc, 8u);
    EXPECT_EQ(driver.last_frame.data[0], static_cast<uint8_t>(ph::CommandResponse::ACK));
    EXPECT_EQ(driver.last_frame.data[1], 0xABu);
    EXPECT_EQ(driver.last_frame.data[2], static_cast<uint8_t>(kControlTopic & 0xFFu));
    EXPECT_EQ(driver.last_frame.data[3], static_cast<uint8_t>((kControlTopic >> 8) & 0xFFu));
    EXPECT_EQ(driver.last_frame.data[4], 0x04u);
    EXPECT_EQ(driver.last_frame.data[5], 0x03u);
    EXPECT_EQ(driver.last_frame.data[6], 0x02u);
    EXPECT_EQ(driver.last_frame.data[7], 0x01u);
}

TEST(UsbPublisherTest, EncodesAndSendsUsbPacket) {
    FakeUsbDriver driver{};
    ph::UsbPublisher<Command, FakeUsbDriver> publisher(driver, 3u);
    const Command cmd = make_command(kDiagnosticsTopic,
                                     0x01u,
                                     0x11u,
                                     ph::DeliveryMode::POINT_TO_POINT,
                                     ph::tag::usb(3u, 0x99u),
                                     0xA1B2C3D4u);

    publisher.publish(cmd, ph::CommandResponse::IN_PROGRESS);

    ASSERT_EQ(driver.write_count, 1u);
    EXPECT_EQ(driver.last_len, 8u);
    EXPECT_EQ(driver.last_payload[0], static_cast<uint8_t>(ph::CommandResponse::IN_PROGRESS));
    EXPECT_EQ(driver.last_payload[1], 0xABu);
    EXPECT_EQ(driver.last_payload[2], static_cast<uint8_t>(kDiagnosticsTopic & 0xFFu));
    EXPECT_EQ(driver.last_payload[3], static_cast<uint8_t>((kDiagnosticsTopic >> 8) & 0xFFu));
    EXPECT_EQ(driver.last_payload[4], 0xD4u);
    EXPECT_EQ(driver.last_payload[5], 0xC3u);
    EXPECT_EQ(driver.last_payload[6], 0xB2u);
    EXPECT_EQ(driver.last_payload[7], 0xA1u);
}

} // namespace
