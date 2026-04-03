# CMMLib

CMMLib is a header-only C++ messaging library for embedded systems that need:

- static allocation
- fixed-size command payloads
- point-to-point routing by endpoint
- broadcast pub/sub by topic
- deterministic command handling

Implementers should include a single header:

```cpp
#include "cmm/cmmlib.hpp"
```

That umbrella header pulls in the full public API:

- core command and router types
- source tag helpers
- generic publisher base classes
- built-in CAN and USB transport publishers

## Build

```sh
cmake -S . -B build
cmake --build build
```

Install:

```sh
cmake --install build --prefix /your/prefix
```

Consumer usage:

```cmake
find_package(CMMLib CONFIG REQUIRED)
target_link_libraries(your_target PRIVATE CMMLib::CMMLib)
```

Tests use GoogleTest via CMake `FetchContent`:

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build
```

## Workflow

The normal implementation flow is:

1. Define a command type with the payload size you need.
2. Assign endpoint IDs and topic IDs for your system.
3. Implement subsystem handlers that accept `const Command&`.
4. Build static endpoint-route and topic-subscription tables.
5. Construct `StaticCommandRouter` and `CommandModeManager`.
6. Feed commands into the manager and report direct-command completion with `on_command_result()`.
7. Attach a transport publisher if command acknowledgements or completion responses need to go back out over CAN, USB, or another channel.

## Core Model

`ph::BasicCommand` is the fixed-size command envelope. It contains:

- `topic`
- `source`
- `destination`
- `delivery`
- `payload_size`
- fixed payload bytes
- transport correlation data

The main runtime types are:

- `ph::StaticCommandRouter`
- `ph::CommandModeManager`
- `ph::ResponsePublisherPort`
- `ph::TaggedFramePublisher`
- `ph::TransportPublisher`

## Delivery Modes

Point-to-point commands target one endpoint. Broadcast commands target a topic and fan out to every subscriber registered for that topic.

```mermaid
flowchart LR
    A[Source Subsystem or Comm Channel] --> B[CommandModeManager]
    B --> C[StaticCommandRouter]
    C --> D[Endpoint Handler]
    D --> E[CommandResultEvent]
    E --> B
    B --> F[Response Publisher]
```

```mermaid
flowchart LR
    A[Source Subsystem or Comm Channel] --> B[CommandModeManager]
    B --> C[StaticCommandRouter]
    C --> D[Subscriber 1]
    C --> E[Subscriber 2]
    C --> F[Subscriber N]
    B --> G[Response Publisher]
```

Important behavior:

- direct commands occupy one in-flight slot inside `CommandModeManager`
- broadcast commands complete immediately after synchronous fanout
- broadcast does not track per-subscriber completion state

## Simple Pub/Sub Example

```cpp
#include <array>
#include <cstdint>

#include "cmm/cmmlib.hpp"

using Command = ph::BasicCommand<4>;

constexpr ph::TopicId kLedTopic = 0x0100u;
constexpr ph::TopicId kPumpTopic = 0x0101u;
constexpr ph::EndpointId kController = 0x01u;
constexpr ph::EndpointId kPumpEndpoint = 0x20u;

struct NullPublisher final : ph::ResponsePublisherPort<NullPublisher, Command> {
    void publish_impl(const Command&, ph::CommandResponse) {}
};

struct LedSubscriber {
    bool on_command(const Command& cmd) {
        last_value = cmd.payload[0];
        ++call_count;
        return true;
    }

    uint8_t last_value = 0;
    uint32_t call_count = 0;
};

struct PumpEndpoint {
    bool on_command(const Command& cmd) {
        last_speed = cmd.payload[0];
        ++call_count;
        return true;
    }

    uint8_t last_speed = 0;
    uint32_t call_count = 0;
};

int main() {
    LedSubscriber led{};
    PumpEndpoint pump{};
    NullPublisher publisher{};

    auto endpoint_routes = std::array{
        ph::make_endpoint_route<Command, PumpEndpoint, &PumpEndpoint::on_command>(kPumpEndpoint, pump),
    };

    auto topic_subscriptions = std::array{
        ph::make_topic_subscription<Command, LedSubscriber, &LedSubscriber::on_command>(kLedTopic, led),
    };

    ph::StaticCommandRouter<Command> router(endpoint_routes.data(),
                                            endpoint_routes.size(),
                                            topic_subscriptions.data(),
                                            topic_subscriptions.size());

    ph::CommandModeManager<Command,
                           ph::StaticCommandRouter<Command>,
                           NullPublisher> manager(router, publisher);

    manager.set_boot_complete();

    Command broadcast{};
    broadcast.topic = kLedTopic;
    broadcast.source = kController;
    broadcast.destination = ph::ENDPOINT_BROADCAST;
    broadcast.delivery = ph::DeliveryMode::BROADCAST;
    broadcast.payload_size = 1;
    broadcast.payload[0] = 1;
    manager.on_command_received(broadcast);

    Command direct{};
    direct.topic = kPumpTopic;
    direct.source = kController;
    direct.destination = kPumpEndpoint;
    direct.delivery = ph::DeliveryMode::POINT_TO_POINT;
    direct.payload_size = 1;
    direct.payload[0] = 80;
    manager.on_command_received(direct);

    manager.on_command_result(ph::CommandResultEvent{
        direct.corr,
        direct.topic,
        kPumpEndpoint,
        direct.source,
        true,
        0,
    });
}
```

In that example:

- LED is a topic subscriber
- pump is a direct endpoint
- the manager acknowledges both commands
- only the direct command remains in flight

## Transport Workflow

Transport publishers turn `CommandResponse` events back into transport frames based on the original command correlation tag.

```mermaid
sequenceDiagram
    participant Host
    participant Transport as CAN or USB Input
    participant CMM as CommandModeManager
    participant Router
    participant Endpoint
    participant Publisher as TransportPublisher

    Host->>Transport: inbound command
    Transport->>CMM: on_command_received(command)
    CMM->>Publisher: ACK
    CMM->>Publisher: IN_PROGRESS
    CMM->>Router: route(command)
    Router->>Endpoint: accept(command)
    Endpoint->>CMM: on_command_result(...)
    CMM->>Publisher: COMPLETED or ERROR
```

## Transport Publishers

`publishers.hpp` contains the generic CRTP base:

```cpp
template <typename Derived, typename CommandT, typename FrameT>
class ph::TaggedFramePublisher;
```

It also declares the transport specialization point:

```cpp
template <ph::tag::Channel ChannelV, typename CommandT, typename DriverT>
class ph::TransportPublisher;
```

Built-in specializations:

- [`cmm/can_publisher.hpp`](./src/cmm/can_publisher.hpp)
- [`cmm/usb_publisher.hpp`](./src/cmm/usb_publisher.hpp)

Convenience aliases:

- `ph::CanPublisher<CommandT, DriverT>`
- `ph::UsbPublisher<CommandT, DriverT>`

This makes it straightforward to add another transport by specializing `TransportPublisher` for a new `ph::tag::Channel` value.

When defining additional channel assignments, you can enforce uniqueness at compile time:

```cpp
using MyChannel = ph::tag::channel_id<0x3u>;
static_assert(ph::tag::channels_are_unique_v<MyChannel, ph::tag::CanChannel, ph::tag::UsbChannel>);
```

## Complexity And Memory

### Time Complexity

For the symbols below:

- `E` = number of endpoint routes
- `S` = number of topic subscriptions
- `LS` = number of state listeners
- `LM` = number of mode listeners

Operation costs:

- `StaticCommandRouter::route()` for point-to-point: `O(E)`
- `StaticCommandRouter::route()` for broadcast: `O(S)`
- `StaticCommandRouter::on_system_state_changed_impl()`: `O(LS)`
- `StaticCommandRouter::on_operating_mode_changed_impl()`: `O(LM)`
- `CommandModeManager::on_command_received()` for direct commands: `O(E)` plus constant policy checks
- `CommandModeManager::on_command_received()` for broadcast commands: `O(S)` plus constant policy checks
- `CommandModeManager::on_command_result()`: `O(1)`
- `TaggedFramePublisher::publish_impl()`: `O(1)`
- built-in CAN/USB frame encoding: `O(1)`

There is no hidden dynamic lookup structure, heap traversal, or queue allocation in the library.

### Space Complexity

Library-owned persistent storage is constant with respect to runtime traffic:

- `StaticCommandRouter<CommandT>`: `O(1)` object size plus caller-owned route/subscription/listener tables
- `CommandModeManager<...>`: `O(sizeof(CommandT))` because it stores at most one in-flight direct command
- `CanPublisher`: `O(1)`
- `UsbPublisher`: `O(1)` with an internal fixed 8-byte transmit buffer

Caller-owned tables dominate total memory use:

- endpoint routing table: `O(E)`
- topic subscription table: `O(S)`
- state listener table: `O(LS)`
- mode listener table: `O(LM)`

### RAM Usage

RAM use is deterministic and fixed after construction:

- one in-flight command slot inside `CommandModeManager`
- pointers and counters inside `StaticCommandRouter`
- transport-specific publisher state
- any caller-owned static route/subscription arrays

Practical sizing guidance:

- `BasicCommand<PayloadBytes>` consumes `sizeof(BasicCommand<PayloadBytes>)`
- manager-owned command storage is exactly one `CommandT`
- `CanPublisher` stores driver reference, bus index, and base response CAN ID
- `UsbPublisher` stores driver reference, port/group, and an 8-byte TX buffer

Because the library is header-only and templated, exact object size depends on your ABI, alignment rules, and chosen `CommandT`. Use `sizeof(...)` in your target build to get exact numbers for your platform.

### Stack Usage

All library entry points use constant stack space.

Typical stack behavior:

- router and manager functions use only a handful of scalars and references
- `TaggedFramePublisher::publish_impl()` creates one local `FrameT`
- built-in CAN publishing uses one local `CanTxFrame`
- built-in USB publishing uses one local `UsbTxPacket` descriptor and reuses a persistent 8-byte member buffer

There is no recursion and no unbounded temporary allocation in the implementation.

## Design Notes

- The library does not allocate memory dynamically.
- Route tables and subscription tables are caller-owned fixed arrays.
- There are no virtual interfaces in the library.
- `CommandModeManager` intentionally keeps a single in-flight direct command.
- Broadcast is optimized for low RAM, not tracked multi-subscriber completion.
