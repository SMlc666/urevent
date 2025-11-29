# EventDispatcher 文档（中文版）

## 目录
1. [概述](#概述)
2. [核心概念](#核心概念)
3. [线程策略](#线程策略)
4. [API 参考](#api-参考)
5. [使用示例](#使用示例)
6. [最佳实践](#最佳实践)

## 概述

EventDispatcher 是一个高性能、类型安全的 C++17+ 事件分发系统。它提供了一个灵活的框架来实现观察者模式，支持多种线程策略、事件过滤、基于优先级的回调以及自动生命周期管理。

### 主要特性
- **类型安全**: 使用 C++17 特性进行编译时事件类型检查
- **性能优化**: 针对单线程和多线程场景进行了优化
- **灵活性**: 支持事件过滤、优先级和一次性回调
- **生命周期管理**: 使用 shared_ptr 基于令牌自动清理回调
- **内存效率**: 函数对象的小缓冲区优化

## 核心概念

### 事件类型
事件必须是**最终类**（无继承），因为类型擦除的要求：

```cpp
struct MyEvent {
    int data;
    std::string message;
};
```

### 回调签名
回调必须接受事件类型的单个参数：

```cpp
// 有效的回调签名
void callback(MyEvent& event);
void callback(const MyEvent& event);
auto lambda = [](MyEvent& e) { /* 处理事件 */ };
```

### 事件特征
可以使用 `EventTraits` 提供自定义事件标识：

```cpp
template <>
struct ur::event::EventTraits<MyEvent> {
    static std::uint64_t id() { return 0x12345678; }
};
```

### 事件过滤
可以使用 `EventFilter` 全局过滤事件：

```cpp
template <>
struct ur::event::EventFilter<MyEvent> {
    static bool filter(const MyEvent& e) {
        return e.data > 0; // 只处理正值事件
    }
};
```

## 线程策略

### SingleThread 策略
- 针对单线程场景优化
- 开销最小，直接回调调用
- 当所有事件都从同一线程分发时是安全的

### MultiReadHeavy 策略
- 针对读多写少的多线程场景优化
- 使用 shared_mutex 进行读访问
- 对并发事件注册和分发是安全的

## API 参考

### EventDispatcher 类

#### 模板参数
- `Policy`: 线程策略（`ThreadingPolicy::SingleThread` 或 `ThreadingPolicy::MultiReadHeavy`）

#### 构造函数
```cpp
EventDispatcher();
```
创建一个新的事件调度器，具有默认的生命周期管理。

#### 方法

##### dispatch
```cpp
template <typename T>
void dispatch(T&& e);
```
将事件分发给所有注册的回调。

**参数:**
- `e`: 事件对象（右值引用）

**约束条件:**
- `T` 必须是最终类型
- `T` 不能是 const 限定的
- 全局过滤器（如果有）必须接受该事件

**示例:**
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
返回一个用于类型安全事件发布的 `Publisher` 对象。

**返回:**
- `Publisher<std::remove_cvref_t<T>, Policy>`: 事件类型的发布者

**示例:**
```cpp
auto publisher = dispatcher.getPublisher<MyEvent>();
publisher.publish(MyEvent{42, "Hello"});
```

##### registerCallback
```cpp
template <typename F>
[[nodiscard]] auto registerCallback(F&& f, int p = 0, bool os = false);
```
注册一个回调，自动检测事件类型。

**参数:**
- `f`: 回调函数/lambda
- `p`: 优先级（值越大越先执行，默认: 0）
- `os`: 一次性标志（回调在首次调用后删除，默认: false）

**返回:**
- `EventHandle<E, Policy>`: 用于管理回调生命周期的句柄

**示例:**
```cpp
auto handle = dispatcher.registerCallback(
    [](MyEvent& e) { 
        std::cout << "接收到的消息: " << e.message << std::endl; 
    },
    10,  // 优先级
    false // 非一次性
);
```

##### registerCallbackFor
```cpp
template <typename E, typename F>
[[nodiscard]] auto registerCallbackFor(F&& f, int p = 0, bool os = false);
```
显式指定事件类型来注册回调。

**模板参数:**
- `E`: 事件类型

**参数:**
- `f`: 回调函数/lambda
- `p`: 优先级（默认: 0）
- `os`: 一次性标志（默认: false）

**返回:**
- `EventHandle<E, Policy>`: 用于管理回调生命周期的句柄

**示例:**
```cpp
auto handle = dispatcher.registerCallbackFor<MyEvent>(
    [](const MyEvent& e) { 
        std::cout << "接收到的消息: " << e.message << std::endl; 
    }
);
```

##### removeCallback
```cpp
template <typename E>
bool removeCallback(detail::callback_id_t id);
```
根据 ID 删除回调。

**参数:**
- `E`: 事件类型
- `id`: 回调 ID

**返回:**
- `bool`: 如果找到并删除了回调则返回 true

### EventHandle 类

#### 模板参数
- `E`: 事件类型
- `P`: 线程策略

#### 构造和赋值
```cpp
EventHandle() = default;
EventHandle(EventHandle&& other) noexcept;
EventHandle& operator=(EventHandle&& other) noexcept;
~EventHandle();
```

#### 方法

##### reset
```cpp
void reset();
```
手动删除关联的回调并使句柄失效。

##### valid
```cpp
[[nodiscard]] bool valid() const;
```
检查句柄是否仍然有效且回调是否存活。

**返回:**
- `bool`: 如果句柄有效且回调处于活动状态则返回 true

##### id
```cpp
[[nodiscard]] detail::callback_id_t id() const;
```
返回回调 ID。

**返回:**
- `detail::callback_id_t`: 唯一的回调标识符

### EventGroup 类

#### 模板参数
- `Policy`: 线程策略

#### 构造和析构
```cpp
EventGroup() = default;
~EventGroup();
EventGroup(const EventGroup&) = delete;
```

#### 方法

##### add
```cpp
template <typename E>
void add(EventHandle<E, Policy>&& h);
```
将事件句柄添加到组中进行自动清理。

**参数:**
- `h`: 要添加的事件句柄

**示例:**
```cpp
EventGroup<ThreadingPolicy::MultiReadHeavy> group;
auto handle1 = dispatcher.registerCallback<MyEvent>(...);
auto handle2 = dispatcher.registerCallback<OtherEvent>(...);
group.add(std::move(handle1));
group.add(std::move(handle2));
// 当组销毁时，所有句柄都会自动清理
```

##### clear
```cpp
void clear();
```
从组中删除所有句柄并重置关联的回调。

### Publisher 类

#### 模板参数
- `E`: 事件类型
- `P`: 线程策略

#### 构造函数
```cpp
explicit Publisher(EventSlot<E, P>* s);
```

#### 方法

##### publish (引用)
```cpp
void publish(E& e) const;
```
通过引用发布事件。

**参数:**
- `e`: 事件对象引用

##### publish (移动)
```cpp
void publish(E&& e) const;
```
通过移动发布事件。

**参数:**
- `e`: 事件对象（右值引用）

**示例:**
```cpp
auto publisher = dispatcher.getPublisher<MyEvent>();
MyEvent event{42, "Hello"};
publisher.publish(event);  // 按引用
publisher.publish(MyEvent{24, "World"});  // 按移动
```

### EventQueue 类

#### 模板参数
- `Policy`: 线程策略

#### 构造函数
```cpp
explicit EventQueue(EventDispatcher<Policy>& d);
```

#### 方法

##### enqueue
```cpp
template <typename T>
void enqueue(T&& e);
```
将事件排队等待稍后处理。

**参数:**
- `e`: 事件对象（必须是最终类型）

**示例:**
```cpp
EventDispatcher<ThreadingPolicy::MultiReadHeavy> dispatcher;
EventQueue<ThreadingPolicy::MultiReadHeavy> queue(dispatcher);
queue.enqueue(MyEvent{42, "Delayed"});
```

##### process
```cpp
void process();
```
处理所有排队的事件，分发它们。

##### clear
```cpp
void clear();
```
从队列中删除所有事件。

## 使用示例

### 基本事件系统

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
    
    // 为 LoginEvent 注册回调
    auto login_handle = dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            if (e.success) {
                std::cout << "用户 " << e.username << " 登录成功" << std::endl;
            } else {
                std::cout << "用户 " << e.username << " 登录失败" << std::endl;
            }
        },
        5  // 优先级
    );
    
    // 为 NotificationEvent 注册回调
    auto notif_handle = dispatcher.registerCallbackFor<NotificationEvent>(
        [](NotificationEvent& e) {
            std::cout << "通知: " << e.message << " (优先级: " 
                     << e.priority << ")" << std::endl;
        },
        10  // 更高优先级
    );
    
    // 分发事件
    dispatcher.dispatch(LoginEvent{"john_doe", true});
    dispatcher.dispatch(NotificationEvent{"欢迎使用系统!", 1});
    
    // 清理
    login_handle.reset();
    notif_handle.reset();
    
    return 0;
}
```

### 使用 EventGroup 进行自动清理

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    ur::event::EventGroup<ur::event::ThreadingPolicy::MultiReadHeavy> group;
    
    // 注册带自动清理的回调
    group.add(dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) { 
            std::cout << "自动清理回调: " << e.username << std::endl; 
        }
    ));
    
    group.add(dispatcher.registerCallbackFor<NotificationEvent>(
        [](NotificationEvent& e) { 
            std::cout << "另一个自动清理回调: " << e.message << std::endl; 
        }
    ));
    
    // 分发事件
    dispatcher.dispatch(LoginEvent{"auto_user", false});
    dispatcher.dispatch(NotificationEvent{"自动清理测试", 5});
    
    // 当组超出作用域时，所有回调都会自动清理
    return 0;
}
```

### 基于优先级的回调

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    // 高优先级回调（最先执行）
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "高优先级: " << e.username << std::endl;
        },
        100  // 高优先级
    );
    
    // 中等优先级回调
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "中等优先级: 处理 " << e.username << std::endl;
        },
        50   // 中等优先级
    );
    
    // 低优先级回调（最后执行）
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "低优先级: 记录 " << e.username << std::endl;
        },
        10   // 低优先级
    );
    
    dispatcher.dispatch(LoginEvent{"priority_test", true});
    
    // 输出顺序: 高优先级, 中等优先级, 低优先级
    return 0;
}
```

### 一次性回调

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    // 一次性回调（在首次调用后自动删除）
    auto handle = dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "一次性回调触发，对象: " << e.username << std::endl;
        },
        0,    // 优先级
        true  // 一次性标志
    );
    
    dispatcher.dispatch(LoginEvent{"first_user", true});
    dispatcher.dispatch(LoginEvent{"second_user", true});  // 回调不会被调用
    
    // 句柄仍然有效但回调不再活动
    std::cout << "句柄有效: " << (handle.valid() ? "是" : "否") << std::endl;
    
    return 0;
}
```

### 异步事件队列

```cpp
int main() {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    ur::event::EventQueue<ur::event::ThreadingPolicy::MultiReadHeavy> queue(dispatcher);
    
    // 注册回调
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            std::cout << "登录处理: " << e.username << std::endl;
        }
    );
    
    // 排队事件等待稍后处理
    queue.enqueue(LoginEvent{"user1", true});
    queue.enqueue(LoginEvent{"user2", false});
    queue.enqueue(LoginEvent{"user3", true});
    
    // 处理所有排队的事件
    queue.process();
    
    // 或者从不同线程处理事件
    std::thread worker([&queue]() {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        queue.enqueue(LoginEvent{"delayed_user", true});
    });
    
    worker.join();
    queue.process();
    
    return 0;
}
```

### 自定义事件过滤

```cpp
struct FilterableEvent {
    int level;
    std::string message;
};

// 只处理 level >= 5 的事件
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
            std::cout << "过滤后的事件: level=" << e.level 
                     << ", message=" << e.message << std::endl;
        }
    );
    
    // 这个会被过滤掉（level < 5）
    dispatcher.dispatch(FilterableEvent{3, "低优先级消息"});
    
    // 这个会被处理（level >= 5）
    dispatcher.dispatch(FilterableEvent{7, "高优先级消息"});
    
    return 0;
}
```

## 最佳实践

### 1. 选择合适的线程策略
- 为单线程应用程序使用 `ThreadingPolicy::SingleThread`
- 为读多写少的多线程场景使用 `ThreadingPolicy::MultiReadHeavy`

### 2. 管理回调生命周期
- 始终使用 `EventHandle` 来管理回调生命周期
- 使用 `EventGroup` 对多个句柄进行自动清理
- 在想要手动删除回调时调用句柄的 `reset()`

### 3. 事件类型设计
- 尽可能保持事件为简单的 POD（Plain Old Data）类型
- 使用最终类以获得最大类型安全性
- 在事件类型中避免继承

### 4. 性能考虑
- 谨慎使用优先级 - 仅在执行顺序重要时使用
- 对一次性事件使用 `one_shot` 回调以避免手动清理
- 使用 `EventQueue` 进行批处理或线程安全的事件处理

### 5. 内存管理
- 避免在回调中按引用捕获大对象
- 在分发大事件时使用 `std::move`
- 考虑使用 `EventFilter` 来避免创建不必要的事件对象

### 6. 错误处理
- 回调应该是异常安全的
- 在关键回调中考虑使用 try-catch 块
- 适当地记录异常以避免静默失败的事件处理

### 7. 测试
- 使用两种线程策略进行测试以确保兼容性
- 在单元测试中验证回调清理
- 测试事件过滤行为

### 8. 线程安全
- 在没有适当策略的情况下不要从多个线程访问调度器
- 如果事件对象在线程间共享，确保其线程安全
- 使用 `EventQueue` 进行跨线程事件通信

## 线程安全总结

| 操作 | SingleThread | MultiReadHeavy |
|------|--------------|----------------|
| 注册回调 | 安全 | 安全 |
| 删除回调 | 安全 | 安全 |
| 分发事件 | 安全 | 安全 |
| 并发注册 | 不安全 | 安全 |
| 并发分发 | 不安全 | 安全 |

## 性能特性

### SingleThread 策略
- **注册**: O(log n)
- **删除**: 平均 O(n)，分发期间最坏情况 O(n²)
- **分发**: O(n)，其中 n 是回调数量
- **内存**: 开销最小，针对单线程使用进行了优化

### MultiReadHeavy 策略
- **注册**: O(log n) 带 shared_mutex
- **删除**: O(log n) 带 shared_mutex
- **分发**: O(n) 带 shared_lock
- **内存**: 额外的 shared_ptr 开销，但对并发访问更好

## 高级用法示例

### 事件路由器

```cpp
template<typename EventType>
class EventRouter {
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher_;
    std::unordered_map<std::type_index, std::function<void(void*)>> routers_;
    
public:
    template<typename E, typename F>
    void registerRouter(F&& func) {
        routers_[std::type_index(typeid(E))] = 
            [func = std::forward<F>(func)](void* event) {
                func(*static_cast<E*>(event));
            };
    }
    
    template<typename E>
    void route(E&& event) {
        auto it = routers_.find(std::type_index(typeid(E)));
        if (it != routers_.end()) {
            it->second(&event);
        }
        dispatcher_.dispatch(std::forward<E>(event));
    }
};
```

### 事件统计器

```cpp
class EventStats {
    std::unordered_map<std::type_index, size_t> counts_;
    std::mutex mutex_;
    
public:
    template<typename E>
    void increment() {
        std::lock_guard<std::mutex> lock(mutex_);
        counts_[std::type_index(typeid(E))]++;
    }
    
    template<typename E>
    size_t getCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return counts_.at(std::type_index(typeid(E)));
    }
    
    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        counts_.clear();
    }
};

// 使用示例
int main() {
    EventStats stats;
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    dispatcher.registerCallbackFor<LoginEvent>(
        [&stats](const LoginEvent& e) {
            stats.increment<LoginEvent>();
            // 处理登录事件...
        }
    );
    
    dispatcher.registerCallbackFor<NotificationEvent>(
        [&stats](const NotificationEvent& e) {
            stats.increment<NotificationEvent>();
            // 处理通知事件...
        }
    );
    
    // 分发事件并收集统计信息
    dispatcher.dispatch(LoginEvent{"user1", true});
    dispatcher.dispatch(LoginEvent{"user2", false});
    dispatcher.dispatch(NotificationEvent{"message1", 1});
    
    std::cout << "LoginEvent count: " << stats.getCount<LoginEvent>() << std::endl;
    std::cout << "NotificationEvent count: " << stats.getCount<NotificationEvent>() << std::endl;
}
```

## 总结

EventDispatcher 提供了一个强大的、类型安全的、高性能的事件系统，适用于广泛的 C++ 应用程序。通过理解其概念并遵循最佳实践，您可以构建具有适当生命周期管理和线程安全性的强大事件驱动架构。
