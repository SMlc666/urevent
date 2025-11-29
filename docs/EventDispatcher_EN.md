# EventDispatcher Documentation (English)

## Table of Contents
1. [Overview](#overview)
2. [Core Concepts](#core-concepts)
3. [Threading Policies](#threading-policies)
4. [API Reference](#api-reference)
5. [Usage Examples](#usage-examples)
6. [Best Practices](#best-practices)

## Overview

EventDispatcher is a high-performance, type-safe event dispatching system for C++17+. It provides a flexible framework for implementing the observer pattern with support for multiple threading strategies, event filtering, priority-based callbacks, and automatic lifetime management.

### Key Features
- **Type Safety**: Compile-time event type checking using C++17 features
- **Performance**: Optimized for both single-threaded and multi-threaded scenarios
- **Flexibility**: Support for event filtering, priorities, and one-shot callbacks
- **Lifetime Management**: Automatic callback cleanup using shared_ptr-based tokens
- **Memory Efficiency**: Small buffer optimization for function objects

## Core Concepts

### Event Types
Events must be **final classes** (no inheritance) due to type erasure requirements:

```cpp
struct MyEvent {
    int data;
    std::string message;
};
```

### Callback Signatures
Callbacks must accept a single parameter of the event type:

```cpp
// Valid callback signatures
void callback(MyEvent& event);
void callback(const MyEvent& event);
auto lambda = [](MyEvent& e) { /* handle event */ };
```

### Event Traits
Custom event identification can be provided using `EventTraits`:

```cpp
template <>
struct ur::event::EventTraits<MyEvent> {
    static std::uint64_t id() { return 0x12345678; }
};
```

### Event Filtering
Events can be filtered globally using `EventFilter`:

```cpp
template <>
struct ur::event::EventFilter<MyEvent> {
    static bool filter(const MyEvent& e) {
        return e.data > 0; // Only positive events
    }
};
```

## Threading Policies

### SingleThread Policy
- Optimized for single-threaded scenarios
- Minimal overhead, direct callback invocation
- Safe when all events are dispatched from the same thread

### MultiReadHeavy Policy
- Optimized for read-heavy multi-threaded scenarios
- Uses shared_mutex for read access
- Safe for concurrent event registration and dispatch

## API Reference

### EventDispatcher Class

#### Template Parameters
- `Policy`: Threading policy (`ThreadingPolicy::SingleThread` or `ThreadingPolicy::MultiReadHeavy`)

#### Constructors
```cpp
EventDispatcher();
```
Creates a new event dispatcher with default lifetime management.

#### Methods

##### dispatch
```cpp
template <typename T>
void dispatch(T&& e);
```
Dispatches an event to all registered callbacks.

**Parameters:**
- `e`: Event object (rvalue reference)

**Constraints:**
- `T` must be a final type
- `T` cannot be const-qualified
- Global filter (if any) must accept the event

**Example:**
```cpp
EventDispatcher<ThreadingPolicy::MultiReadHeavy> dispatcher;
MyEvent event{42, "Hello"};
dispatcher.dispatch(std::move(event));
```

##### getPublisher
```cpp
template <typename T>
[[nodiscard]] auto getPublisher();
```
Returns a `Publisher` object for type-safe event publishing.

**Returns:**
- `Publisher<std::remove_cvref_t<T>, Policy>`: Publisher for the event type

**Example:**
```cpp
auto publisher = dispatcher.getPublisher<MyEvent>();
publisher.publish(MyEvent{42, "Hello"});
```

##### registerCallback
```cpp
template <typename F>
[[nodiscard]] auto registerCallback(F&& f, int p = 0, bool os = false);
```
Registers a callback for automatic event type detection.

**Parameters:**
- `f`: Callback function/lambda
- `p`: Priority (higher values executed first, default: 0)
- `os`: One-shot flag (callback removed after first invocation, default: false)

**Returns:**
- `EventHandle<E, Policy>`: Handle to manage callback lifetime

**Example:**
```cpp
auto handle = dispatcher.registerCallback(
    [](MyEvent& e) { 
        std::cout << "Received: " << e.message << std::endl; 
    },
    10,  // priority
    false // not one-shot
);
```

##### registerCallbackFor
```cpp
template <typename E, typename F>
[[nodiscard]] auto registerCallbackFor(F&& f, int p = 0, bool os = false);
```
Explicitly specifies the event type for callback registration.

**Template Parameters:**
- `E`: Event type

**Parameters:**
- `f`: Callback function/lambda
- `p`: Priority (default: 0)
- `os`: One-shot flag (default: false)

**Returns:**
- `EventHandle<E, Policy>`: Handle to manage callback lifetime

**Example:**
```cpp
auto handle = dispatcher.registerCallbackFor<MyEvent>(
    [](const MyEvent& e) { 
        std::cout << "Received: " << e.message << std::endl; 
    }
);
```

##### removeCallback
```cpp
template <typename E>
bool removeCallback(detail::callback_id_t id);
```
Removes a callback by ID.

**Parameters:**
- `E`: Event type
- `id`: Callback ID

**Returns:**
- `bool`: true if callback was found and removed

### EventHandle Class

#### Template Parameters
- `E`: Event type
- `P`: Threading policy

#### Constructors and Assignment
```cpp
EventHandle() = default;
EventHandle(EventHandle&& other) noexcept;
EventHandle& operator=(EventHandle&& other) noexcept;
~EventHandle();
```

#### Methods

##### reset
```cpp
void reset();
```
Manually removes the associated callback and invalidates the handle.

##### valid
```cpp
[[nodiscard]] bool valid() const;
```
Checks if the handle is still valid and the callback is alive.

**Returns:**
- `bool`: true if handle is valid and callback is active

##### id
```cpp
[[nodiscard]] detail::callback_id_t id() const;
```
Returns the callback ID.

**Returns:**
- `detail::callback_id_t`: Unique callback identifier

### EventGroup Class

#### Template Parameters
- `Policy`: Threading policy

#### Constructors and Destructors
```cpp
EventGroup() = default;
~EventGroup();
EventGroup(const EventGroup&) = delete;
```

#### Methods

##### add
```cpp
template <typename E>
void add(EventHandle<E, Policy>&& h);
```
Adds an event handle to the group for automatic cleanup.

**Parameters:**
- `h`: Event handle to add

**Example:**
```cpp
EventGroup<ThreadingPolicy::MultiReadHeavy> group;
auto handle1 = dispatcher.registerCallback<MyEvent>(...);
auto handle2 = dispatcher.registerCallback<OtherEvent>(...);
group.add(std::move(handle1));
group.add(std::move(handle2));
// All handles automatically cleaned up when group is destroyed
```

##### clear
```cpp
void clear();
```
Removes all handles from the group and resets associated callbacks.

### Publisher Class

#### Template Parameters
- `E`: Event type
- `P`: Threading policy

#### Constructors
```cpp
explicit Publisher(EventSlot<E, P>* s);
```

#### Methods

##### publish (reference)
```cpp
void publish(E& e) const;
```
Publishes an event by reference.

**Parameters:**
- `e`: Event object reference

##### publish (move)
```cpp
void publish(E&& e) const;
```
Publishes an event by moving.

**Parameters:**
- `e`: Event object (rvalue reference)

**Example:**
```cpp
auto publisher = dispatcher.getPublisher<MyEvent>();
MyEvent event{42, "Hello"};
publisher.publish(event);  // by reference
publisher.publish(MyEvent{24, "World"});  // by move
```

### EventQueue Class

#### Template Parameters
- `Policy`: Threading policy

#### Constructors
```cpp
explicit EventQueue(EventDispatcher<Policy>& d);
```

#### Methods

##### enqueue
```cpp
template <typename T>
void enqueue(T&& e);
```
Queues an event for later processing.

**Parameters:**
- `e`: Event object (must be final type)

**Example:**
```cpp
EventDispatcher<ThreadingPolicy::MultiReadHeavy> dispatcher;
EventQueue<ThreadingPolicy::MultiReadHeavy> queue(dispatcher);
queue.enqueue(MyEvent{42, "Delayed"});
```

##### process
```cpp
void process();
```
Processes all queued events by dispatching them.

##### clear
```cpp
void clear();
```
Removes all events from the queue.

## Usage Examples

### Basic Event System

```cpp
#include "EventDispatcher.h"
#include <iostream>
#include <string>

struct LoginEvent {
    std::string username;
    bool success;
};

struct NotificationEvent {
    std::string message;
    int priority;
};

int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    // Register callback for LoginEvent
    auto login_handle = dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            if (e.success) {
                std::cout << "User " << e.username << " logged in successfully" << std::endl;
            } else {
                std::cout << "Login failed for user " << e.username << std::endl;
            }
        },
        5  // priority
    );
    
    // Register callback for NotificationEvent
    auto notif_handle = dispatcher.registerCallbackFor<NotificationEvent>(
        [](NotificationEvent& e) {
            std::cout << "Notification: " << e.message << " (priority: " 
                     << e.priority << ")" << std::endl;
        },
        10  // higher priority
    );
    
    // Dispatch events
    dispatcher.dispatch(LoginEvent{"john_doe", true});
    dispatcher.dispatch(NotificationEvent{"Welcome to the system!", 1});
    
    // Clean up
    login_handle.reset();
    notif_handle.reset();
    
    return 0;
}
```

### Using EventGroup for Automatic Cleanup

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    ur::event::EventGroup<ur::event::ThreadingPolicy::MultiReadHeavy> group;
    
    // Register callbacks with automatic cleanup
    group.add(dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) { 
            std::cout << "Auto-cleanup callback: " << e.username << std::endl; 
        }
    ));
    
    group.add(dispatcher.registerCallbackFor<NotificationEvent>(
        [](NotificationEvent& e) { 
            std::cout << "Another auto-cleanup callback: " << e.message << std::endl; 
        }
    ));
    
    // Dispatch events
    dispatcher.dispatch(LoginEvent{"auto_user", false});
    dispatcher.dispatch(NotificationEvent{"Auto-cleanup test", 5});
    
    // All callbacks automatically cleaned up when group goes out of scope
    return 0;
}
```

### Priority-Based Callbacks

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    // High priority callback (executed first)
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "HIGH PRIORITY: " << e.username << std::endl;
        },
        100  // high priority
    );
    
    // Medium priority callback
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "MEDIUM PRIORITY: Processing " << e.username << std::endl;
        },
        50   // medium priority
    );
    
    // Low priority callback (executed last)
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "LOW PRIORITY: Logging " << e.username << std::endl;
        },
        10   // low priority
    );
    
    dispatcher.dispatch(LoginEvent{"priority_test", true});
    
    // Output order: HIGH PRIORITY, MEDIUM PRIORITY, LOW PRIORITY
    return 0;
}
```

### One-Shot Callbacks

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    // One-shot callback (automatically removed after first call)
    auto handle = dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "One-shot callback triggered for: " << e.username << std::endl;
        },
        0,    // priority
        true  // one-shot flag
    );
    
    dispatcher.dispatch(LoginEvent{"first_user", true});
    dispatcher.dispatch(LoginEvent{"second_user", true});  // Callback won't be called
    
    // Handle is still valid but callback is no longer active
    std::cout << "Handle valid: " << (handle.valid() ? "yes" : "no") << std::endl;
    
    return 0;
}
```

### Asynchronous Event Queue

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    ur::event::EventQueue<ur::event::ThreadingPolicy::MultiReadHeavy> queue(dispatcher);
    
    // Register callbacks
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "Login processed: " << e.username << std::endl;
        }
    );
    
    // Queue events for later processing
    queue.enqueue(LoginEvent{"user1", true});
    queue.enqueue(LoginEvent{"user2", false});
    queue.enqueue(LoginEvent{"user3", true});
    
    // Process all queued events
    queue.process();
    
    // Or process events from different thread
    std::thread worker([&queue]() {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        queue.enqueue(LoginEvent{"delayed_user", true});
    });
    
    worker.join();
    queue.process();
    
    return 0;
}
```

### Custom Event Filtering

```cpp
struct FilterableEvent {
    int level;
    std::string message;
};

// Only process events with level >= 5
template <>
struct ur::event::EventFilter<FilterableEvent> {
    static bool filter(const FilterableEvent& e) {
        return e.level >= 5;
    }
};

int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    dispatcher.registerCallbackFor<FilterableEvent>(
        [](const FilterableEvent& e) {
            std::cout << "Filtered event: level=" << e.level 
                     << ", message=" << e.message << std::endl;
        }
    );
    
    // This will be filtered out (level < 5)
    dispatcher.dispatch(FilterableEvent{3, "Low priority message"});
    
    // This will be processed (level >= 5)
    dispatcher.dispatch(FilterableEvent{7, "High priority message"});
    
    return 0;
}
```

## Best Practices

### 1. Choose Appropriate Threading Policy
- Use `ThreadingPolicy::SingleThread` for single-threaded applications
- Use `ThreadingPolicy::MultiReadHeavy` for multi-threaded scenarios with many readers

### 2. Manage Callback Lifetime
- Always use `EventHandle` to manage callback lifetime
- Use `EventGroup` for automatic cleanup of multiple handles
- Call `reset()` on handles when you want to manually remove callbacks

### 3. Event Type Design
- Keep events as simple POD (Plain Old Data) types when possible
- Use final classes for maximum type safety
- Avoid inheritance in event types

### 4. Performance Considerations
- Use priorities sparingly - only when execution order matters
- Prefer `one_shot` callbacks for single-use events to avoid manual cleanup
- Use `EventQueue` for batch processing or thread-safe event handling

### 5. Memory Management
- Avoid capturing large objects by reference in callbacks
- Use `std::move` when dispatching large events
- Consider using `EventFilter` to avoid creating unnecessary event objects

### 6. Error Handling
- Callbacks should be exception-safe
- Consider using try-catch blocks in critical callbacks
- Log exceptions appropriately to avoid silently failing event processing

### 7. Testing
- Test with both threading policies to ensure compatibility
- Verify callback cleanup in unit tests
- Test event filtering behavior

### 8. Thread Safety
- Never access dispatcher from multiple threads without appropriate policy
- Ensure event objects are thread-safe if shared between threads
- Use `EventQueue` for cross-thread event communication

## Thread Safety Summary

| Operation | SingleThread | MultiReadHeavy |
|-----------|--------------|----------------|
| Register Callback | Safe | Safe |
| Remove Callback | Safe | Safe |
| Dispatch Event | Safe | Safe |
| Concurrent Registration | Not Safe | Safe |
| Concurrent Dispatch | Not Safe | Safe |

## Performance Characteristics

### SingleThread Policy
- **Registration**: O(log n)
- **Removal**: O(n) average, O(n²) worst case during dispatch
- **Dispatch**: O(n) where n is number of callbacks
- **Memory**: Minimal overhead, optimal for single-threaded use

### MultiReadHeavy Policy
- **Registration**: O(log n) with shared_mutex
- **Removal**: O(log n) with shared_mutex
- **Dispatch**: O(n) with shared_lock
- **Memory**: Additional shared_ptr overhead, but better for concurrent access

## Conclusion

The EventDispatcher provides a powerful, type-safe, and high-performance event system suitable for a wide range of C++ applications. By understanding its concepts and following best practices, you can build robust event-driven architectures with proper lifecycle management and thread safety.
