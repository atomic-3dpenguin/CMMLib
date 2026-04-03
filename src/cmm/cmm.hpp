// cmm.hpp
#pragma once

/** @file cmm.hpp
 *  @brief Core command, router, and manager types for CMMLib.
 */

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace ph {

/** @brief Response codes emitted for a command lifecycle. */
enum class CommandResponse : uint8_t {
    ACK = 0,
    IN_PROGRESS,
    COMPLETED,

    ERROR_INVALID_COMMAND,
    ERROR_INVALID_PARAMETER,
    ERROR_BUSY,
    ERROR_COMMAND_FAILURE,
};

/** @brief Global execution state for the command manager. */
enum class SystemState : uint8_t {
    BOOT = 0,
    IDLE,
    BUSY,
    ERROR,
};

/** @brief High-level operating modes enforced by policy. */
enum class OperatingMode : uint8_t {
    MANUAL = 0,
    AUTOMATIC,
    SERVICE,
    SELF_TEST,
};

/** @brief Coarse command categories used by policy checks. */
enum class CommandClass : uint8_t {
    CONTROL = 0,
    APPLICATION,
    STATUS_QUERY,
    DIAGNOSTICS,
    RECOVERY,
};

using TopicId = uint16_t;
using EndpointId = uint8_t;

/** @brief Sentinel value for commands that do not have a direct destination. */
constexpr EndpointId ENDPOINT_NONE = 0x00u;
/** @brief Sentinel destination for broadcast delivery. */
constexpr EndpointId ENDPOINT_BROADCAST = 0xFFu;

/** @brief Selects direct endpoint routing or topic fanout. */
enum class DeliveryMode : uint8_t {
    POINT_TO_POINT = 0,
    BROADCAST,
};

/** @brief Transport correlation metadata used to route responses back to the originator. */
struct CorrelationId {
    uint32_t source_tag = 0;
    uint32_t seq = 0;
};

/**
 * @brief Fixed-size command envelope used across the library.
 *
 * @tparam PayloadBytes Number of statically allocated payload bytes stored in each command.
 */
template <size_t PayloadBytes = 4>
struct BasicCommand {
    static_assert(PayloadBytes > 0, "BasicCommand requires at least 1 payload byte");
    static_assert(PayloadBytes <= 255, "payload_size is stored in one byte");

    TopicId topic = 0;
    EndpointId source = ENDPOINT_NONE;
    EndpointId destination = ENDPOINT_NONE;
    DeliveryMode delivery = DeliveryMode::POINT_TO_POINT;
    uint8_t payload_size = 0;
    uint8_t payload[PayloadBytes] = {0};
    CorrelationId corr{};
};

/** @brief Severity of a fault reported to the command manager. */
enum class FaultSeverity : uint8_t {
    INFO = 0,
    WARNING,
    ERROR,
    CRITICAL,
};

/** @brief Fault notification consumed by the command manager. */
struct FaultEvent {
    uint16_t fault_code = 0;
    FaultSeverity severity = FaultSeverity::ERROR;
    EndpointId endpoint = ENDPOINT_NONE;
};

/** @brief Result of a global command validation pass. */
struct ValidationResult {
    bool ok = false;
    CommandResponse reject_reason = CommandResponse::ERROR_INVALID_COMMAND;
};

/** @brief Configuration flags that control manager behavior while busy. */
struct CmmConfig {
    bool allow_broadcast_while_busy = true;
};

/**
 * @brief CRTP publisher interface used by the command manager to emit command responses.
 *
 * @tparam Derived Concrete publisher type implementing publish_impl().
 * @tparam CommandT Command envelope type.
 */
template <typename Derived, typename CommandT>
struct ResponsePublisherPort {
    /** @brief Publish a response for a command. */
    void publish(const CommandT& cmd, CommandResponse resp) {
        static_cast<Derived*>(this)->publish_impl(cmd, resp);
    }
};

/**
 * @brief CRTP router interface used by the command manager to dispatch commands and mode/state notifications.
 *
 * @tparam Derived Concrete router type implementing the *_impl() hooks.
 * @tparam CommandT Command envelope type.
 */
template <typename Derived, typename CommandT>
struct CommandRouterPort {
    /** @brief Route a command to a destination endpoint or topic subscribers. */
    bool route(const CommandT& cmd) {
        return static_cast<Derived*>(this)->route_impl(cmd);
    }

    /** @brief Notify the router that the command manager state changed. */
    void on_system_state_changed(SystemState s) {
        static_cast<Derived*>(this)->on_system_state_changed_impl(s);
    }

    /** @brief Notify the router that the operating mode changed. */
    void on_operating_mode_changed(OperatingMode m) {
        static_cast<Derived*>(this)->on_operating_mode_changed_impl(m);
    }
};

/** @brief Completion event published by an endpoint back into the command manager. */
struct CommandResultEvent {
    CorrelationId corr{};
    TopicId topic = 0;
    EndpointId source = ENDPOINT_NONE;
    EndpointId destination = ENDPOINT_NONE;
    bool success = false;
    uint16_t detail_code = 0;
};

/** @brief Default policy that treats all topics as application commands and allows them in any mode. */
struct DefaultTopicPolicy {
    static constexpr CommandClass classify(TopicId) {
        return CommandClass::APPLICATION;
    }

    static constexpr bool is_allowed_in_mode(CommandClass, OperatingMode) {
        return true;
    }
};

namespace detail {
template <typename...>
using void_t = void;

template <typename T, typename CommandT, typename = void>
struct has_publish_impl : std::false_type {};
template <typename T, typename CommandT>
struct has_publish_impl<T, CommandT, void_t<decltype(std::declval<T&>().publish_impl(
                                                 std::declval<const CommandT&>(),
                                                 std::declval<CommandResponse>()))>> : std::true_type {};

template <typename T, typename CommandT, typename = void>
struct has_route_impl : std::false_type {};
template <typename T, typename CommandT>
struct has_route_impl<T, CommandT, void_t<decltype(std::declval<T&>().route_impl(
                                               std::declval<const CommandT&>()))>> : std::true_type {};

template <typename T, typename = void>
struct has_on_state_impl : std::false_type {};
template <typename T>
struct has_on_state_impl<T, void_t<decltype(std::declval<T&>().on_system_state_changed_impl(
                                           std::declval<SystemState>()))>> : std::true_type {};

template <typename T, typename = void>
struct has_on_mode_impl : std::false_type {};
template <typename T>
struct has_on_mode_impl<T, void_t<decltype(std::declval<T&>().on_operating_mode_changed_impl(
                                          std::declval<OperatingMode>()))>> : std::true_type {};

template <typename T, typename = void>
struct has_policy_classify : std::false_type {};
template <typename T>
struct has_policy_classify<T, void_t<decltype(T::classify(std::declval<TopicId>()))>> : std::true_type {};

template <typename T, typename = void>
struct has_policy_mode_check : std::false_type {};
template <typename T>
struct has_policy_mode_check<T, void_t<decltype(T::is_allowed_in_mode(std::declval<CommandClass>(),
                                                                      std::declval<OperatingMode>()))>>
    : std::true_type {};
} // namespace detail

template <typename CommandT>
class StaticCommandRouter final : public CommandRouterPort<StaticCommandRouter<CommandT>, CommandT> {
public:
    using RouteFn = bool (*)(void*, const CommandT&);
    using StateFn = void (*)(void*, SystemState);
    using ModeFn = void (*)(void*, OperatingMode);

    /** @brief Static route entry for direct endpoint delivery. */
    struct EndpointRoute {
        EndpointId endpoint = ENDPOINT_NONE;
        RouteFn fn = nullptr;
        void* ctx = nullptr;
    };

    /** @brief Static subscription entry for broadcast topic delivery. */
    struct TopicSubscription {
        TopicId topic = 0;
        RouteFn fn = nullptr;
        void* ctx = nullptr;
    };

    /** @brief Listener notified when the manager state changes. */
    struct StateListener {
        StateFn fn = nullptr;
        void* ctx = nullptr;
    };

    /** @brief Listener notified when the operating mode changes. */
    struct ModeListener {
        ModeFn fn = nullptr;
        void* ctx = nullptr;
    };

    /**
     * @brief Construct a router over caller-owned static route tables.
     *
     * All pointers may reference `constexpr` or static storage. The router never allocates.
     */
    StaticCommandRouter(const EndpointRoute* endpoint_routes,
                        size_t endpoint_route_count,
                        const TopicSubscription* topic_subscriptions = nullptr,
                        size_t topic_subscription_count = 0,
                        const StateListener* state_listeners = nullptr,
                        size_t state_listener_count = 0,
                        const ModeListener* mode_listeners = nullptr,
                        size_t mode_listener_count = 0)
        : endpoint_routes_(endpoint_routes),
          endpoint_route_count_(endpoint_route_count),
          topic_subscriptions_(topic_subscriptions),
          topic_subscription_count_(topic_subscription_count),
          state_listeners_(state_listeners),
          state_listener_count_(state_listener_count),
          mode_listeners_(mode_listeners),
          mode_listener_count_(mode_listener_count) {}

    /** @brief Dispatch a command using endpoint or broadcast routing. */
    bool route_impl(const CommandT& cmd) {
        if (cmd.delivery == DeliveryMode::BROADCAST) {
            return route_broadcast(cmd);
        }
        return route_direct(cmd);
    }

    /** @brief Fan out a manager state change to all registered listeners. */
    void on_system_state_changed_impl(SystemState s) {
        for (size_t i = 0; i < state_listener_count_; ++i) {
            const StateListener& listener = state_listeners_[i];
            if (listener.fn != nullptr) {
                listener.fn(listener.ctx, s);
            }
        }
    }

    /** @brief Fan out an operating mode change to all registered listeners. */
    void on_operating_mode_changed_impl(OperatingMode m) {
        for (size_t i = 0; i < mode_listener_count_; ++i) {
            const ModeListener& listener = mode_listeners_[i];
            if (listener.fn != nullptr) {
                listener.fn(listener.ctx, m);
            }
        }
    }

private:
    bool route_direct(const CommandT& cmd) const {
        for (size_t i = 0; i < endpoint_route_count_; ++i) {
            const EndpointRoute& route = endpoint_routes_[i];
            if (route.endpoint == cmd.destination && route.fn != nullptr) {
                return route.fn(route.ctx, cmd);
            }
        }
        return false;
    }

    bool route_broadcast(const CommandT& cmd) const {
        bool delivered = false;
        bool all_ok = true;

        for (size_t i = 0; i < topic_subscription_count_; ++i) {
            const TopicSubscription& subscription = topic_subscriptions_[i];
            if (subscription.topic != cmd.topic || subscription.fn == nullptr) {
                continue;
            }

            delivered = true;
            if (!subscription.fn(subscription.ctx, cmd)) {
                all_ok = false;
            }
        }

        return delivered && all_ok;
    }

private:
    const EndpointRoute* endpoint_routes_ = nullptr;
    size_t endpoint_route_count_ = 0;
    const TopicSubscription* topic_subscriptions_ = nullptr;
    size_t topic_subscription_count_ = 0;
    const StateListener* state_listeners_ = nullptr;
    size_t state_listener_count_ = 0;
    const ModeListener* mode_listeners_ = nullptr;
    size_t mode_listener_count_ = 0;
};

template <typename CommandT, typename T, bool (T::*Method)(const CommandT&)>
/** @brief Trampoline used to bind a member handler into a static route table. */
bool command_handler_trampoline(void* ctx, const CommandT& cmd) {
    return (static_cast<T*>(ctx)->*Method)(cmd);
}

template <typename T, void (T::*Method)(SystemState)>
/** @brief Trampoline used to bind a state listener into a static route table. */
void state_listener_trampoline(void* ctx, SystemState state) {
    (static_cast<T*>(ctx)->*Method)(state);
}

template <typename T, void (T::*Method)(OperatingMode)>
/** @brief Trampoline used to bind a mode listener into a static route table. */
void mode_listener_trampoline(void* ctx, OperatingMode mode) {
    (static_cast<T*>(ctx)->*Method)(mode);
}

template <typename CommandT, typename T, bool (T::*Method)(const CommandT&)>
/** @brief Build a direct endpoint route entry for a member function. */
constexpr typename StaticCommandRouter<CommandT>::EndpointRoute make_endpoint_route(EndpointId endpoint, T& obj) {
    return typename StaticCommandRouter<CommandT>::EndpointRoute{
        endpoint,
        &command_handler_trampoline<CommandT, T, Method>,
        &obj,
    };
}

template <typename CommandT, typename T, bool (T::*Method)(const CommandT&)>
/** @brief Build a topic subscription entry for a member function. */
constexpr typename StaticCommandRouter<CommandT>::TopicSubscription make_topic_subscription(TopicId topic, T& obj) {
    return typename StaticCommandRouter<CommandT>::TopicSubscription{
        topic,
        &command_handler_trampoline<CommandT, T, Method>,
        &obj,
    };
}

template <typename CommandT, typename T, void (T::*Method)(SystemState)>
/** @brief Build a state listener entry for a member function. */
constexpr typename StaticCommandRouter<CommandT>::StateListener make_state_listener(T& obj) {
    return typename StaticCommandRouter<CommandT>::StateListener{
        &state_listener_trampoline<T, Method>,
        &obj,
    };
}

template <typename CommandT, typename T, void (T::*Method)(OperatingMode)>
/** @brief Build a mode listener entry for a member function. */
constexpr typename StaticCommandRouter<CommandT>::ModeListener make_mode_listener(T& obj) {
    return typename StaticCommandRouter<CommandT>::ModeListener{
        &mode_listener_trampoline<T, Method>,
        &obj,
    };
}

template <typename CommandT,
          typename RouterT,
          typename PublisherT,
          typename PolicyT = DefaultTopicPolicy>
/**
 * @brief Single-slot command manager with mode/state policy enforcement.
 *
 * Direct commands are tracked until a matching CommandResultEvent arrives.
 * Broadcast commands are acknowledged and completed after synchronous fanout.
 */
class CommandModeManager final {
    static_assert(detail::has_route_impl<RouterT, CommandT>::value,
                  "RouterT must implement: bool route_impl(const CommandT&)");
    static_assert(detail::has_on_state_impl<RouterT>::value,
                  "RouterT must implement: void on_system_state_changed_impl(SystemState)");
    static_assert(detail::has_on_mode_impl<RouterT>::value,
                  "RouterT must implement: void on_operating_mode_changed_impl(OperatingMode)");
    static_assert(detail::has_publish_impl<PublisherT, CommandT>::value,
                  "PublisherT must implement: void publish_impl(const CommandT&, CommandResponse)");
    static_assert(detail::has_policy_classify<PolicyT>::value,
                  "PolicyT must implement: static CommandClass classify(TopicId)");
    static_assert(detail::has_policy_mode_check<PolicyT>::value,
                  "PolicyT must implement: static bool is_allowed_in_mode(CommandClass, OperatingMode)");

public:
    /** @brief Construct a manager using caller-owned router and publisher objects. */
    CommandModeManager(RouterT& router,
                       PublisherT& pub,
                       const CmmConfig& cfg = {})
        : router_(router), pub_(pub), cfg_(cfg) {}

    /** @brief Transition from BOOT into the first operating mode. */
    void set_boot_complete(OperatingMode initial_mode = OperatingMode::MANUAL) {
        state_ = SystemState::IDLE;
        mode_ = initial_mode;
        router_.on_system_state_changed(state_);
        router_.on_operating_mode_changed(mode_);
    }

    SystemState state() const { return state_; }
    OperatingMode mode() const { return mode_; }

    /** @brief Change the operating mode and notify listeners. */
    void set_operating_mode(OperatingMode mode) {
        mode_ = mode;
        router_.on_operating_mode_changed(mode_);
    }

    /**
     * @brief Submit a command to the manager.
     *
     * Direct commands produce `ACK` and `IN_PROGRESS`, then stay in flight until completion.
     * Broadcast commands produce `ACK` and `COMPLETED` if all subscribers accept them.
     */
    void on_command_received(const CommandT& cmd) {
        const CommandClass cls = PolicyT::classify(cmd.topic);
        const ValidationResult vr = validate_global(cmd, cls);
        if (!vr.ok) {
            pub_.publish(cmd, vr.reject_reason);
            return;
        }

        pub_.publish(cmd, CommandResponse::ACK);

        if (cmd.delivery == DeliveryMode::BROADCAST) {
            if (!router_.route(cmd)) {
                pub_.publish(cmd, CommandResponse::ERROR_COMMAND_FAILURE);
                return;
            }

            pub_.publish(cmd, CommandResponse::COMPLETED);
            return;
        }

        pub_.publish(cmd, CommandResponse::IN_PROGRESS);
        in_flight_ = cmd;
        has_in_flight_ = true;
        state_ = SystemState::BUSY;
        router_.on_system_state_changed(state_);

        if (!router_.route(cmd)) {
            pub_.publish(cmd, CommandResponse::ERROR_COMMAND_FAILURE);
            fail_in_flight_to_error();
        }
    }

    /** @brief Complete the current direct command if the correlation and endpoint match. */
    void on_command_result(const CommandResultEvent& ev) {
        if (!has_in_flight_) {
            return;
        }

        const CommandT& inflight = in_flight_;
        if (inflight.corr.source_tag != ev.corr.source_tag ||
            inflight.corr.seq != ev.corr.seq ||
            inflight.topic != ev.topic) {
            return;
        }

        if (ev.source != ENDPOINT_NONE && inflight.destination != ev.source) {
            return;
        }

        if (!ev.success) {
            pub_.publish(inflight, CommandResponse::ERROR_COMMAND_FAILURE);
            fail_in_flight_to_error();
            return;
        }

        pub_.publish(inflight, CommandResponse::COMPLETED);
        has_in_flight_ = false;
        state_ = SystemState::IDLE;
        router_.on_system_state_changed(state_);
    }

    /** @brief Force the manager into ERROR for severe fault notifications. */
    void on_fault(const FaultEvent& fe) {
        if (fe.severity == FaultSeverity::INFO || fe.severity == FaultSeverity::WARNING) {
            return;
        }

        state_ = SystemState::ERROR;
        router_.on_system_state_changed(state_);

        if (has_in_flight_) {
            pub_.publish(in_flight_, CommandResponse::ERROR_COMMAND_FAILURE);
            has_in_flight_ = false;
        }
    }

private:
    ValidationResult validate_global(const CommandT& cmd, CommandClass cls) const {
        if (state_ == SystemState::BOOT) {
            return {false, CommandResponse::ERROR_BUSY};
        }

        if (cmd.delivery == DeliveryMode::POINT_TO_POINT) {
            if (cmd.destination == ENDPOINT_NONE || cmd.destination == ENDPOINT_BROADCAST) {
                return {false, CommandResponse::ERROR_INVALID_PARAMETER};
            }
        }

        if (state_ == SystemState::ERROR) {
            if (cls != CommandClass::RECOVERY && cls != CommandClass::DIAGNOSTICS) {
                return {false, CommandResponse::ERROR_INVALID_COMMAND};
            }
        }

        if (state_ == SystemState::BUSY) {
            if (cmd.delivery == DeliveryMode::BROADCAST && cfg_.allow_broadcast_while_busy) {
                return {true, CommandResponse::ACK};
            }

            return {false, CommandResponse::ERROR_BUSY};
        }

        if (!PolicyT::is_allowed_in_mode(cls, mode_)) {
            return {false, CommandResponse::ERROR_INVALID_COMMAND};
        }

        return {true, CommandResponse::ACK};
    }

    void fail_in_flight_to_error() {
        has_in_flight_ = false;
        state_ = SystemState::ERROR;
        router_.on_system_state_changed(state_);
    }

private:
    RouterT& router_;
    PublisherT& pub_;
    CmmConfig cfg_{};

    SystemState state_ = SystemState::BOOT;
    OperatingMode mode_ = OperatingMode::MANUAL;

    bool has_in_flight_ = false;
    CommandT in_flight_{};
};

} // namespace ph
