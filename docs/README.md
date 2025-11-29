# EventDispatcher 文档总览

## 项目简介

EventDispatcher 是一个高性能、类型安全的 C++17+ 事件分发系统，为现代 C++ 应用程序提供强大的观察者模式实现。该系统具有自动生命周期管理、线程安全支持、事件过滤和优先级调度等特性。

## 🚀 主要特性

- **类型安全**: 基于 C++17 特性的编译时类型检查
- **高性能**: 针对单线程和多线程场景优化
- **线程安全**: 支持单线程和多读重线程策略
- **生命周期管理**: 基于引用计数的自动回调清理
- **事件过滤**: 支持全局和自定义事件过滤
- **优先级调度**: 支持基于优先级的回调执行顺序
- **一次性回调**: 自动清理的单次执行回调
- **异步事件队列**: 支持线程间安全的事件传递

## 📚 文档导航

### 快速入门
- [英文文档](EventDispatcher_EN.md) - 详细的 API 参考和使用指南
- [中文文档](EventDispatcher_ZH.md) - 完整的中文使用手册

### 文档内容概览

| 章节 | 英文版 | 中文版 | 描述 |
|------|--------|--------|------|
| 概述 | [Overview](EventDispatcher_EN.md#overview) | [概述](EventDispatcher_ZH.md#概述) | 系统介绍和主要特性 |
| 核心概念 | [Core Concepts](EventDispatcher_EN.md#core-concepts) | [核心概念](EventDispatcher_ZH.md#核心概念) | 事件类型、回调签名等基础概念 |
| 线程策略 | [Threading Policies](EventDispatcher_EN.md#threading-policies) | [线程策略](EventDispatcher_ZH.md#线程策略) | SingleThread vs MultiReadHeavy |
| API 参考 | [API Reference](EventDispatcher_EN.md#api-reference) | [API 参考](EventDispatcher_ZH.md#api-参考) | 完整的类和方法文档 |
| 使用示例 | [Usage Examples](EventDispatcher_EN.md#usage-examples) | [使用示例](EventDispatcher_ZH.md#使用示例) | 实际应用代码示例 |
| 最佳实践 | [Best Practices](EventDispatcher_EN.md#best-practices) | [最佳实践](EventDispatcher_ZH.md#最佳实践) | 性能优化和设计建议 |

## 🛠️ 快速开始

### 1. 基本使用示例

```cpp
#include "EventDispatcher.h"
#include <iostream>

// 定义事件类型
struct LoginEvent {
    std::string username;
    bool success;
};

int main() {
    // 创建事件调度器
    ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy> dispatcher;
    
    // 注册回调
    auto handle = dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) {
            if (e.success) {
                std::cout << "用户 " << e.username << " 登录成功!" << std::endl;
            } else {
                std::cout << "用户 " << e.username << " 登录失败!" << std::endl;
            }
        }
    );
    
    // 触发事件
    dispatcher.dispatch(LoginEvent{"john_doe", true});
    dispatcher.dispatch(LoginEvent{"jane_doe", false});
    
    return 0;
}
```

### 2. 线程策略选择

```cpp
// 单线程应用
using SingleThreadDispatcher = ur::event::EventDispatcher<ur::event::ThreadingPolicy::SingleThread>;

// 多线程应用
using MultiThreadDispatcher = ur::event::EventDispatcher<ur::event::ThreadingPolicy::MultiReadHeavy>;
```

### 3. 优先级和一次性回调

```cpp
int main() {
    MultiThreadDispatcher dispatcher;
    
    // 高优先级回调
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) { 
            std::cout << "高优先级处理" << std::endl; 
        },
        100,  // 高优先级
        false // 非一次性
    );
    
    // 一次性回调
    dispatcher.registerCallbackFor<LoginEvent>(
        [](const LoginEvent& e) { 
            std::cout << "只执行一次" << std::endl; 
        },
        0,    // 正常优先级
        true  // 一次性
    );
    
    return 0;
}
```

## 📊 性能特性对比

| 特性 | SingleThread | MultiReadHeavy |
|------|--------------|----------------|
| 内存开销 | 最小 | 稍高（shared_ptr） |
| 注册速度 | O(log n) | O(log n) |
| 分发速度 | O(n) | O(n) |
| 并发安全 | ❌ | ✅ |
| 适用场景 | 单线程应用 | 多线程应用 |

## 🎯 使用场景

### 适用场景
- GUI 应用程序的事件处理
- 游戏引擎的事件系统
- 网络服务的消息分发
- 插件系统的事件通知
- 异步任务调度

### 不适用场景
- 简单的同步函数调用
- 性能要求极高的内层循环
- 不需要事件解耦的紧密耦合组件

## 🔧 编译要求

- **C++ 标准**: C++17 或更高版本
- **编译器**: GCC 7+, Clang 6+, MSVC 2017+
- **依赖**: 仅需要标准库

### CMake 集成示例

```cmake
# CMakeLists.txt
add_library(urevent STATIC
    src/EventDispatcher.h
    # 其他源文件
)

target_compile_features(urevent PRIVATE cxx_std_17)
target_compile_options(urevent PRIVATE -Wall -Wextra)
```

## 🧪 测试

项目包含完整的单元测试，验证以下功能：
- 事件注册和分发
- 生命周期管理
- 线程安全性
- 优先级调度
- 事件过滤

```bash
# 构建并运行测试
xmake build test
xmake run test
```

## 🤝 贡献指南

1. Fork 项目
2. 创建特性分支 (`git checkout -b feature/AmazingFeature`)
3. 提交更改 (`git commit -m 'Add some AmazingFeature'`)
4. 推送到分支 (`git push origin feature/AmazingFeature`)
5. 打开 Pull Request

## 📄 许可证

本项目使用 MIT 许可证 - 查看 [LICENSE](../LICENSE) 文件了解详情。

## 🔗 相关链接

- [原始源码](../src/EventDispatcher.h)
- [英文 API 文档](EventDispatcher_EN.md)
- [中文使用手册](EventDispatcher_ZH.md)

## ❓ 常见问题

### Q: 事件类型为什么必须是 final 类？
A: 由于类型擦除的实现机制，需要在编译时确定事件类型的大小和布局，最终类确保了这一点。

### Q: 如何在多线程环境中使用？
A: 选择 `ThreadingPolicy::MultiReadHeavy` 策略，该策略使用共享锁允许多个线程同时读取。

### Q: 回调的内存管理是怎样的？
A: 使用 shared_ptr/weak_ptr 模式，自动管理回调生命周期，避免悬空指针问题。

### Q: 性能如何？
A: 系统针对现代 CPU 进行了高度优化，单线程场景下开销极小，多线程场景下使用细粒度锁。

## 📈 版本历史

- **v1.0.0**: 初始版本，包含基本事件分发功能
- **v1.1.0**: 添加优先级支持和事件队列
- **v1.2.0**: 优化多线程性能，添加生命周期令牌

---

**文档维护者**: EventDispatcher Team  
**最后更新**: 2025-11-29  
**文档版本**: v1.2.0
