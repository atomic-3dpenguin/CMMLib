// door_subsystem.hpp
#pragma once

#include <cstdint>
#include <optional>
#include <type_traits>

namespace ph {

// Forward minimal shared types (include your CMM header instead if you prefer)
enum class CommandResponse : uint8_t;
enum class CommandId : uint16_t;
enum class SubsystemId : uint8_t;

struct CorrelationId { uint32_t source_tag = 0; uint32_t seq = 0; };
struct Command { CommandId id{}; uint8_t arg = 0; CorrelationId corr{}; };

enum class SubsystemId : uint8_t {
    DOOR = 0,
    CONVEYOR,
    DIAGNOSTICS,
    LOGGING,
    UNKNOWN = 0xFF,
};

struct CommandResultEvent {
    CorrelationId corr{};
    CommandId cmd_id{};
    SubsystemId subsystem = SubsystemId::UNKNOWN;
    bool success = false;
    uint16_t detail_code = 0;
};



// Door commands assumed from your CommandId enum
enum class CommandId : uint16_t {
    DOOR_OPEN_1,
    DOOR_CLOSE_1,
    DOOR_OPEN_2,
    DOOR_CLOSE_2,
    DOOR_OPEN_3,
    DOOR_CLOSE_3,
    DOOR_OPEN_4,
    DOOR_CLOSE_4,
};

// -----------------------------------------
// DoorHwT requirements (no virtuals):
//   bool begin_open(uint8_t door_index_1based);
//   bool begin_close(uint8_t door_index_1based);
//   bool is_busy() const;   // optional but useful
//
// If your door actions are synchronous, begin_* can return true and you can
// immediately emit completion.
// If async, you call on_hw_complete(success) from ISR/task when done.
// -----------------------------------------

namespace detail {
template <typename...> using void_t = void;

template <typename T, typename = void>
struct has_begin_open : std::false_type {};
template <typename T>
struct has_begin_open<T, void_t<decltype(std::declval<T&>().begin_open(uint8_t{}))>> : std::true_type {};

template <typename T, typename = void>
struct has_begin_close : std::false_type {};
template <typename T>
struct has_begin_close<T, void_t<decltype(std::declval<T&>().begin_close(uint8_t{}))>> : std::true_type {};

template <typename T, typename = void>
struct has_is_busy : std::false_type {};
template <typename T>
struct has_is_busy<T, void_t<decltype(std::declval<const T&>().is_busy())>> : std::true_type {};
} // namespace detail

// -----------------------------------------
// ResultSinkT requirements:
//   void publish_result(const CommandResultEvent& ev);
// -----------------------------------------
namespace detail {
template <typename T, typename = void>
struct has_publish_result : std::false_type {};
template <typename T>
struct has_publish_result<T, void_t<decltype(std::declval<T&>().publish_result(std::declval<const CommandResultEvent&>()))>>
    : std::true_type {};
} // namespace detail

template <typename DoorHwT, typename ResultSinkT>
class DoorSubsystem final {
    static_assert(detail::has_begin_open<DoorHwT>::value,
                  "DoorHwT must implement: bool begin_open(uint8_t door_index_1based)");
    static_assert(detail::has_begin_close<DoorHwT>::value,
                  "DoorHwT must implement: bool begin_close(uint8_t door_index_1based)");
    static_assert(detail::has_publish_result<ResultSinkT>::value,
                  "ResultSinkT must implement: void publish_result(const CommandResultEvent&)");

public:
    explicit DoorSubsystem(DoorHwT& hw, ResultSinkT& sink)
        : hw_(hw), sink_(sink) {}

    // Called by router/task when a routed door command arrives.
    // Returns false if it cannot accept (busy).
    bool accept(const Command& cmd) {
        if (in_flight_.has_value()) {
            return false;
        }

        uint8_t door = 0;
        bool is_open = false;
        if (!decode(cmd.id, door, is_open)) {
            publish_reject(cmd, /*detail_code*/0x0101); // unsupported door command
            return true; // accepted-but-rejected (router doesn't need to retry)
        }

        if (door < 1 || door > 4) {
            publish_reject(cmd, /*detail_code*/0x0102); // invalid door index
            return true;
        }

        // Optional: if hardware reports busy, reject.
        if constexpr (detail::has_is_busy<DoorHwT>::value) {
            if (hw_.is_busy()) {
                publish_fail(cmd, /*detail_code*/0x0103); // hardware busy
                return true;
            }
        }

        in_flight_ = cmd;

        bool started = false;
        if (is_open) started = hw_.begin_open(door);
        else         started = hw_.begin_close(door);

        if (!started) {
            publish_fail(cmd, /*detail_code*/0x0104); // failed to start
            in_flight_.reset();
            return true;
        }

        // If your hardware operation is synchronous, you can complete immediately:
        // complete(true);
        return true;
    }

    // Call this from ISR/task when the door action completes.
    void on_hw_complete(bool success, uint16_t detail_code = 0) {
        if (!in_flight_.has_value()) {
            return;
        }

        // Build event directly from the stored in-flight command
        CommandResultEvent ev{};
        ev.corr      = in_flight_->corr;
        ev.cmd_id    = in_flight_->id;
        ev.subsystem = SubsystemId::DOOR;
        ev.success   = success;
        ev.detail_code = detail_code;

        // Now clear in-flight (door is free to accept another command)
        in_flight_.reset();

        // Publish after reset (prevents reentrancy/bounce from blocking new work)
        sink_.publish_result(ev);
    }


private:
    static bool decode(CommandId id, uint8_t& door_index_1based, bool& is_open) {
        switch (id) {
            case CommandId::DOOR_OPEN_1:  door_index_1based = 1; is_open = true;  return true;
            case CommandId::DOOR_CLOSE_1: door_index_1based = 1; is_open = false; return true;
            case CommandId::DOOR_OPEN_2:  door_index_1based = 2; is_open = true;  return true;
            case CommandId::DOOR_CLOSE_2: door_index_1based = 2; is_open = false; return true;
            case CommandId::DOOR_OPEN_3:  door_index_1based = 3; is_open = true;  return true;
            case CommandId::DOOR_CLOSE_3: door_index_1based = 3; is_open = false; return true;
            case CommandId::DOOR_OPEN_4:  door_index_1based = 4; is_open = true;  return true;
            case CommandId::DOOR_CLOSE_4: door_index_1based = 4; is_open = false; return true;
            default: return false;
        }
    }

    void publish_reject(const Command& cmd, uint16_t detail_code) {
        CommandResultEvent ev{};
        ev.corr = cmd.corr;
        ev.cmd_id = cmd.id;
        ev.subsystem = SubsystemId::DOOR;
        ev.success = false;
        ev.detail_code = detail_code;
        sink_.publish_result(ev);
    }

    void publish_fail(const Command& cmd, uint16_t detail_code) {
        // Same shape as reject; you can differentiate via detail_code ranges.
        publish_reject(cmd, detail_code);
    }

private:
    DoorHwT& hw_;
    ResultSinkT& sink_;
    std::optional<Command> in_flight_{};
};

} // namespace ph
