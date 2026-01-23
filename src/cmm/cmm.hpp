// cmm.hpp
#pragma once

#include <cstdint>
#include <cstddef>
#include <optional>
#include <type_traits>

namespace ph {

// ---------- Result / Response Codes ----------
enum class CommandResponse : uint8_t {
    ACK = 0,
    IN_PROGRESS,
    COMPLETED,

    ERROR_INVALID_COMMAND,
    ERROR_INVALID_PARAMETER,
    ERROR_BUSY,
    ERROR_COMMAND_FAILURE,
};

// ---------- Global System State ----------
enum class SystemState : uint8_t {
    BOOT = 0,
    IDLE,
    BUSY,
    ERROR,
};

// ---------- Operating Mode ----------
enum class OperatingMode : uint8_t {
    MANUAL = 0,
    OUTFEED,
    SELF_TEST,
};

// ---------- Command Class ----------
enum class CommandClass : uint8_t {
    MODE_CONTROL = 0,
    MOTION,
    WORKFLOW,
    STATUS_QUERY,
    DIAGNOSTICS,
    RECOVERY,
};

// ---------- Internal Command IDs ----------
enum class CommandId : uint16_t {
    // Queries (handled by comm channel, not CMM)
    GET_STATUS = 1,
    GET_VERSION,
    DISCOVERY,
    ECHO,

    // Mode control
    SET_MODE_IDLE,
    SET_MODE_MANUAL,
    SET_MODE_OUTFEED,
    SET_MODE_SELF_TEST,

    // Workflow
    EJECT_LEFT,
    EJECT_RIGHT,

    // Motion
    DOOR_OPEN_1,
    DOOR_CLOSE_1,
    DOOR_OPEN_2,
    DOOR_CLOSE_2,
    DOOR_OPEN_3,
    DOOR_CLOSE_3,
    DOOR_OPEN_4,
    DOOR_CLOSE_4,
    CONVEYOR_LEFT,
    CONVEYOR_RIGHT,

    // Diagnostics
    SELF_TEST,

    // Recovery
    CLEAR_ERROR,
};

// ---------- Subsystem Id ----------
enum class SubsystemId : uint8_t {
    DOOR = 0,
    CONVEYOR,
    DIAGNOSTICS,
    LOGGING,
    UNKNOWN = 0xFF,
};

// ---------- Correlation ----------
struct CorrelationId {
    uint32_t source_tag = 0; // encodes comm channel + session/node if desired
    uint32_t seq = 0;        // per-channel sequence if available
};

// ---------- 1-byte-arg Command Envelope ----------
struct Command {
    CommandId id{};
    uint8_t arg = 0;      // single-byte argument (meaning defined by subsystem/command)
    CorrelationId corr{}; // response routing
};

// ---------- Fault ----------
enum class FaultSeverity : uint8_t {
    INFO = 0,
    WARNING,
    ERROR,
    CRITICAL,
};

struct FaultEvent {
    uint16_t fault_code = 0;
    FaultSeverity severity = FaultSeverity::ERROR;
    SubsystemId subsystem = SubsystemId::UNKNOWN;
};

// ---------- classify ----------
constexpr CommandClass classify(CommandId id) {
    switch (id) {
        case CommandId::GET_STATUS:
        case CommandId::GET_VERSION:
        case CommandId::DISCOVERY:
        case CommandId::ECHO:
            return CommandClass::STATUS_QUERY;

        case CommandId::SET_MODE_IDLE:
        case CommandId::SET_MODE_MANUAL:
        case CommandId::SET_MODE_OUTFEED:
        case CommandId::SET_MODE_SELF_TEST:
            return CommandClass::MODE_CONTROL;

        case CommandId::EJECT_LEFT:
        case CommandId::EJECT_RIGHT:
            return CommandClass::WORKFLOW;

        case CommandId::SELF_TEST:
            return CommandClass::DIAGNOSTICS;

        case CommandId::CLEAR_ERROR:
            return CommandClass::RECOVERY;

        default:
            return CommandClass::MOTION;
    }
}

// ---------- Validation outcome ----------
struct ValidationResult {
    bool ok = false;
    CommandResponse reject_reason = CommandResponse::ERROR_INVALID_COMMAND;
};

// ---------- Config ----------
struct CmmConfig {
    bool allow_query_while_busy = true; // NOTE: queries bypass CMM anyway; kept for policy docs
    bool allow_mode_change_while_busy = false;
};

// =============================================================
// CRTP ports
// =============================================================

template <typename Derived>
struct ResponsePublisherPort {
    void publish(const Command& cmd, CommandResponse resp) {
        static_cast<Derived*>(this)->publish_impl(cmd, resp);
    }
};

struct RoutedCommand {
    SubsystemId target = SubsystemId::UNKNOWN;
    Command cmd{};
};

// Bus: CMM -> subsystem(s)
template <typename Derived>
struct CommandRouterPort {
    bool route(const RoutedCommand& rc) {
        return static_cast<Derived*>(this)->route_impl(rc);
    }
    void on_system_state_changed(SystemState s) {
        static_cast<Derived*>(this)->on_system_state_changed_impl(s);
    }
    void on_operating_mode_changed(OperatingMode m) {
        static_cast<Derived*>(this)->on_operating_mode_changed_impl(m);
    }
};

// Subsystem -> CMM completion event (published on some event queue)
struct CommandResultEvent {
    CorrelationId corr{};
    CommandId cmd_id{};
    SubsystemId subsystem = SubsystemId::UNKNOWN;
    bool success = false;

    // Optional: subsystem-specific failure detail (still fixed size)
    uint16_t detail_code = 0;
};

// =============================================================
// Compile-time checks (C++17 detection idiom)
// =============================================================
namespace detail {
template <typename...> using void_t = void;

template <typename T, typename = void>
struct has_publish_impl : std::false_type {};
template <typename T>
struct has_publish_impl<T, void_t<decltype(std::declval<T&>().publish_impl(std::declval<const Command&>(),
                                                                         std::declval<CommandResponse>()))>>
    : std::true_type {};

template <typename T, typename = void>
struct has_route_impl : std::false_type {};
template <typename T>
struct has_route_impl<T, void_t<decltype(std::declval<T&>().route_impl(std::declval<const RoutedCommand&>()))>>
    : std::true_type {};

template <typename T, typename = void>
struct has_on_state_impl : std::false_type {};
template <typename T>
struct has_on_state_impl<T, void_t<decltype(std::declval<T&>().on_system_state_changed_impl(std::declval<SystemState>()))>>
    : std::true_type {};

template <typename T, typename = void>
struct has_on_mode_impl : std::false_type {};
template <typename T>
struct has_on_mode_impl<T, void_t<decltype(std::declval<T&>().on_operating_mode_changed_impl(std::declval<OperatingMode>()))>>
    : std::true_type {};

} // namespace detail

// =============================================================
// CommandModeManager
// =============================================================
template <typename RouterT, typename PublisherT>
class CommandModeManager final {
    static_assert(detail::has_route_impl<RouterT>::value,
                  "RouterT must implement: bool route_impl(const RoutedCommand&)");
    static_assert(detail::has_on_state_impl<RouterT>::value,
                  "RouterT must implement: void on_system_state_changed_impl(SystemState)");
    static_assert(detail::has_on_mode_impl<RouterT>::value,
                  "RouterT must implement: void on_operating_mode_changed_impl(OperatingMode)");
    static_assert(detail::has_publish_impl<PublisherT>::value,
                  "PublisherT must implement: void publish_impl(const Command&, CommandResponse)");

public:
    // Routing table entry (constexpr-friendly)
    struct RouteEntry { CommandId id; SubsystemId target; };

    // Provide routing table as pointer + size (fixed storage, no allocation)
    CommandModeManager(RouterT& router,
                       PublisherT& pub,
                       const RouteEntry* routes,
                       size_t route_count,
                       const CmmConfig& cfg = {})
        : router_(router), pub_(pub), routes_(routes), route_count_(route_count), cfg_(cfg) {}

    void set_boot_complete(OperatingMode initial_mode = OperatingMode::MANUAL) {
        state_ = SystemState::IDLE;
        mode_  = initial_mode;
        router_.on_system_state_changed(state_);
        router_.on_operating_mode_changed(mode_);
    }

    SystemState state() const { return state_; }
    OperatingMode mode() const { return mode_; }

    // Called by comm channels for NON-STATUS commands only.
    // Status queries are variable and should be handled entirely in the comm layer.
    void on_command_received(const Command& cmd) {
        const CommandClass cls = classify(cmd.id);

        // Hard rule: status queries bypass CMM (comm handles them).
        if (cls == CommandClass::STATUS_QUERY) {
            // If a channel mistakenly sends it here, treat as invalid usage.
            pub_.publish(cmd, CommandResponse::ERROR_INVALID_COMMAND);
            return;
        }

        const ValidationResult vr = validate_global(cmd, cls);
        if (!vr.ok) {
            pub_.publish(cmd, vr.reject_reason);
            return;
        }

        // Accept
        pub_.publish(cmd, CommandResponse::ACK);
        pub_.publish(cmd, CommandResponse::IN_PROGRESS);

        // Single in-flight behavior (deterministic & simple)
        in_flight_ = cmd;
        state_ = SystemState::BUSY;
        router_.on_system_state_changed(state_);

        // Route to subsystem
        RoutedCommand rc{};
        rc.cmd = cmd;
        rc.target = lookup_target(cmd.id);

        if (rc.target == SubsystemId::UNKNOWN) {
            pub_.publish(cmd, CommandResponse::ERROR_INVALID_COMMAND);
            fail_in_flight_to_error();
            return;
        }

        if (!router_.route(rc)) {
            pub_.publish(cmd, CommandResponse::ERROR_COMMAND_FAILURE);
            fail_in_flight_to_error();
            return;
        }
    }

    // Called by whatever consumes the subsystem result event bus.
    void on_command_result(const CommandResultEvent& ev) {
        if (!in_flight_.has_value()) {
            return;
        }

        // Correlation match
        const Command& infl = *in_flight_;
        if (infl.corr.source_tag != ev.corr.source_tag || infl.corr.seq != ev.corr.seq || infl.id != ev.cmd_id) {
            return; // not ours
        }

        if (!ev.success) {
            // subsystem semantics rejected/failed; CMM treats as command failure
            pub_.publish(infl, CommandResponse::ERROR_COMMAND_FAILURE);
            fail_in_flight_to_error(); // policy choice; could also return to IDLE for non-fatal failures
            return;
        }

        // Success
        pub_.publish(infl, CommandResponse::COMPLETED);
        in_flight_.reset();

        state_ = SystemState::IDLE;
        router_.on_system_state_changed(state_);
    }

    void on_fault(const FaultEvent& fe) {
        if (fe.severity == FaultSeverity::INFO || fe.severity == FaultSeverity::WARNING) {
            return;
        }

        state_ = SystemState::ERROR;
        router_.on_system_state_changed(state_);

        if (in_flight_.has_value()) {
            pub_.publish(*in_flight_, CommandResponse::ERROR_COMMAND_FAILURE);
            in_flight_.reset();
        }
    }

private:
    ValidationResult validate_global(const Command& cmd, CommandClass cls) const {
        // BOOT gate
        if (state_ == SystemState::BOOT) {
            return {false, CommandResponse::ERROR_BUSY};
        }

        // ERROR gate
        if (state_ == SystemState::ERROR) {
            if (cls == CommandClass::RECOVERY || cls == CommandClass::DIAGNOSTICS) {
                // allowed by policy
            } else {
                return {false, CommandResponse::ERROR_INVALID_COMMAND};
            }
        }

        // BUSY gate (single in-flight)
        if (state_ == SystemState::BUSY) {
            // optional policy: allow mode-control while busy
            if (cls == CommandClass::MODE_CONTROL && cfg_.allow_mode_change_while_busy) {
                // If you allow this, you should define whether it cancels in-flight or is queued.
                return {false, CommandResponse::ERROR_BUSY}; // default: keep simple
            }
            return {false, CommandResponse::ERROR_BUSY};
        }

        // Mode legality (coarse)
        if (!is_allowed_in_mode(cls)) {
            return {false, CommandResponse::ERROR_INVALID_COMMAND};
        }

        // Note: NO parameter validation here anymore. Subsystems own semantics.
        (void)cmd;
        return {true, CommandResponse::ACK};
    }

    bool is_allowed_in_mode(CommandClass cls) const {
        if (cls == CommandClass::RECOVERY) return true;
        if (cls == CommandClass::DIAGNOSTICS) {
            return (mode_ == OperatingMode::MANUAL) || (mode_ == OperatingMode::SELF_TEST);
        }
        if (cls == CommandClass::WORKFLOW) {
            return (mode_ == OperatingMode::OUTFEED);
        }
        if (cls == CommandClass::MOTION) {
            return (mode_ == OperatingMode::MANUAL);
        }
        if (cls == CommandClass::MODE_CONTROL) return true;
        return false;
    }

    SubsystemId lookup_target(CommandId id) const {
        for (size_t i = 0; i < route_count_; ++i) {
            if (routes_[i].id == id) {
                return routes_[i].target;
            }
        }
        return SubsystemId::UNKNOWN;
    }

    void fail_in_flight_to_error() {
        in_flight_.reset();
        state_ = SystemState::ERROR; // policy: failures escalate; you can soften this to IDLE if desired
        router_.on_system_state_changed(state_);
    }

private:
    RouterT& router_;
    PublisherT& pub_;
    const RouteEntry* routes_ = nullptr;
    size_t route_count_ = 0;
    CmmConfig cfg_{};

    SystemState state_ = SystemState::BOOT;
    OperatingMode mode_ = OperatingMode::MANUAL;

    std::optional<Command> in_flight_{};
};

} // namespace ph
