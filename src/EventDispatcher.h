#pragma once

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <shared_mutex>
#include <type_traits>
#include <utility>
#include <vector>

namespace ur::event {

template <typename T> struct EventTraits;
template <typename T, typename Enable = void> struct EventFilter {
  static bool filter(const T &) { return true; }
};
template <typename T>
concept FinalEvent = std::is_final_v<std::remove_cvref_t<T>>;

namespace detail {
template <typename From, typename To>
concept IsConvertible = std::is_convertible_v<From, To>;

template <typename T>
concept HasCustomID = requires {
  { EventTraits<T>::id() } -> IsConvertible<std::uint64_t>;
};

template <typename T>
concept HasGlobalFilter = requires(const T &t) {
  { EventFilter<T>::filter(t) } -> IsConvertible<bool>;
};

template <typename T> inline std::uint64_t type_id() noexcept {
  using Raw = std::remove_cvref_t<T>;
  if constexpr (HasCustomID<Raw>)
    return EventTraits<Raw>::id();
  else {
    static const char tag = 0;
    return reinterpret_cast<std::uint64_t>(&tag);
  }
}

// 每个回调注册的生命周期令牌：用于让 EventHandle 判断“是否仍然连接”
struct RegistrationToken {
  std::atomic<bool> alive{true};
};
using reg_token_ptr = std::shared_ptr<RegistrationToken>;
using weak_reg_token_ptr = std::weak_ptr<RegistrationToken>;

} // namespace detail

enum class ThreadingPolicy { SingleThread, MultiReadHeavy };

namespace detail {
template <typename T> struct first_arg_decay;
template <typename R, typename C, typename Arg, typename... Rest>
struct first_arg_decay<R (C::*)(Arg, Rest...) const> {
  using type = std::remove_cvref_t<Arg>;
};
template <typename R, typename C, typename Arg, typename... Rest>
struct first_arg_decay<R (C::*)(Arg, Rest...)> {
  using type = std::remove_cvref_t<Arg>;
};

template <typename F>
using extract_event_type_t = typename first_arg_decay<
    decltype(&std::remove_reference_t<F>::operator())>::type;

template <typename Signature, size_t Capacity = 64> class FixedFunction;

template <typename R, typename... Args, size_t Capacity>
class FixedFunction<R(Args...), Capacity> {
  struct VTable {
    R (*invoke)(void *, Args...) = nullptr;
    void (*move)(void *, void *) = nullptr;
    void (*destroy)(void *) = nullptr;
  };
  alignas(std::max_align_t) std::byte storage_[Capacity] = {};
  VTable vtable_;

public:
  FixedFunction() = default;

  template <typename F>
    requires(!std::is_same_v<std::decay_t<F>, FixedFunction>)
  explicit FixedFunction(F &&f) {
    using DecayedF = std::decay_t<F>;
    static_assert(sizeof(DecayedF) <= Capacity, "SBO limit exceeded");
    new (storage_) DecayedF(std::forward<F>(f));

    vtable_.invoke = [](void *s, Args... a) -> R {
      return (*std::launder(reinterpret_cast<DecayedF *>(s)))(
          std::forward<Args>(a)...);
    };
    vtable_.move = [](void *s, void *d) {
      new (d)
          DecayedF(std::move(*std::launder(reinterpret_cast<DecayedF *>(s))));
    };
    vtable_.destroy = [](void *s) {
      std::launder(reinterpret_cast<DecayedF *>(s))->~DecayedF();
    };
  }

  FixedFunction(FixedFunction &&o) noexcept {
    if (o.vtable_.move) {
      o.vtable_.move(o.storage_, storage_);
      vtable_ = o.vtable_;
      o.vtable_ = {};
    }
  }

  FixedFunction &operator=(FixedFunction &&o) noexcept {
    if (this != &o) {
      if (vtable_.destroy)
        vtable_.destroy(storage_);
      if (o.vtable_.move) {
        o.vtable_.move(o.storage_, storage_);
        vtable_ = o.vtable_;
        o.vtable_ = {};
      } else {
        vtable_ = {};
      }
    }
    return *this;
  }

  ~FixedFunction() {
    if (vtable_.destroy)
      vtable_.destroy(storage_);
  }

  R operator()(Args... args) const {
    return vtable_.invoke(const_cast<std::byte *>(storage_),
                          std::forward<Args>(args)...);
  }
};
using callback_id_t = std::uint64_t;
} // namespace detail

struct SlotBase {
  virtual ~SlotBase() = default;
};
template <typename E, ThreadingPolicy Policy> class EventSlot;

// 单线程策略 Slot（加上令牌）
template <typename E>
class EventSlot<E, ThreadingPolicy::SingleThread> final : public SlotBase {
public:
  using Callback = detail::FixedFunction<void(E &)>;
  struct Entry {
    detail::callback_id_t id;
    int priority;
    bool one_shot;
    Callback cb;
    detail::reg_token_ptr token;
  };

  std::pair<detail::callback_id_t, detail::weak_reg_token_ptr>
  add(Callback &&cb, int priority, bool one_shot) {
    detail::callback_id_t id = next_id_++;
    Entry e{id, priority, one_shot, std::move(cb),
            std::make_shared<detail::RegistrationToken>()};

    if (dispatch_depth_ > 0) {
      pending_adds_.push_back(std::move(e));
    } else {
      insert_sorted(callbacks_, std::move(e));
    }
    return {id, callbacks_or_pending_last_token()};
  }

  bool remove(detail::callback_id_t id) {
    if (dispatch_depth_ > 0) {
      for (auto &e : callbacks_) {
        if (e.id == id) {
          e.token->alive.store(false, std::memory_order_relaxed);
          e.id = 0;
          dirty_ = true;
          return true;
        }
      }

      auto it = std::find_if(pending_adds_.begin(), pending_adds_.end(),
                             [id](auto &x) { return x.id == id; });
      if (it != pending_adds_.end()) {
        it->token->alive.store(false, std::memory_order_relaxed);
        pending_adds_.erase(it);
        return true;
      }
      return false;
    } else {
      for (auto &e : callbacks_)
        if (e.id == id) {
          e.token->alive.store(false, std::memory_order_relaxed);
          callbacks_.erase(std::find_if(callbacks_.begin(), callbacks_.end(),
                                        [id](auto &x) { return x.id == id; }));
          return true;
        }
      return false;
    }
  }

  void dispatch(E &e) {
    struct ScopedDispatch {
      int &d;
      explicit ScopedDispatch(int &depth) : d(depth) { ++d; }
      ~ScopedDispatch() { --d; }
    } scope(dispatch_depth_);

    size_t sz = callbacks_.size();
    for (size_t i = 0; i < sz; ++i) {
      auto &entry = callbacks_[i];
      if (entry.id != 0) {
        entry.cb(e);
        if (entry.one_shot) {
          entry.token->alive.store(false, std::memory_order_relaxed);
          entry.id = 0;
          dirty_ = true;
        }
      }
    }

    if (dispatch_depth_ == 1) {
      if (dirty_) {
        std::erase_if(callbacks_, [](auto &x) { return x.id == 0; });
        dirty_ = false;
      }
      if (!pending_adds_.empty()) {
        for (auto &x : pending_adds_)
          insert_sorted(callbacks_, std::move(x));
        pending_adds_.clear();
      }
    }
  }

private:
  void insert_sorted(std::vector<Entry> &v, Entry &&e) {
    v.insert(
        std::upper_bound(v.begin(), v.end(), e.priority,
                         [](int p, const Entry &x) { return p > x.priority; }),
        std::move(e));
  }

  // 返回刚插入元素的 token 的弱引用（用于 EventHandle）
  detail::weak_reg_token_ptr callbacks_or_pending_last_token() const {
    if (!pending_adds_.empty())
      return pending_adds_.back().token;
    assert(!callbacks_.empty());
    return callbacks_.back().token;
  }

  std::vector<Entry> callbacks_;
  std::vector<Entry> pending_adds_;
  detail::callback_id_t next_id_ = 1;
  int dispatch_depth_ = 0;
  bool dirty_ = false;
};

// ----------------------------------------------------------------------
// 多读重策略 Slot（加上令牌）
// ----------------------------------------------------------------------
template <typename E>
class EventSlot<E, ThreadingPolicy::MultiReadHeavy> final : public SlotBase {
public:
  using Callback = detail::FixedFunction<void(E &)>;
  struct State {
    Callback cb;
    std::atomic<bool> active{true};
    detail::reg_token_ptr token;

    explicit State(Callback &&c) : cb(std::move(c)), token(std::make_shared<detail::RegistrationToken>()) {}
  };
  struct Entry {
    detail::callback_id_t id;
    int priority;
    bool one_shot;
    std::shared_ptr<State> state;
  };
  using Vec = std::vector<Entry>;

  EventSlot() { head_ = std::make_shared<Vec>(); }

  std::pair<detail::callback_id_t, detail::weak_reg_token_ptr>
  add(Callback &&cb, int priority, bool one_shot) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto old_vec = head_;
    auto new_vec = std::make_shared<Vec>();
    new_vec->reserve(old_vec->size() + 1);

    for (const auto &item : *old_vec) {
      if (!item.one_shot ||
          item.state->active.load(std::memory_order_relaxed)) {
        new_vec->push_back(item);
      }
    }

    detail::callback_id_t id = next_id_++;
    auto st = std::make_shared<State>(std::move(cb));
    Entry e{id, priority, one_shot, std::move(st)};
    new_vec->insert(
        std::upper_bound(new_vec->begin(), new_vec->end(), priority,
                         [](int p, const Entry &x) { return p > x.priority; }),
        std::move(e));
    head_ = new_vec;

    // 返回刚插入的令牌
    auto &last = *std::prev(new_vec->end());
    return {id, last.state->token};
  }

  bool remove(detail::callback_id_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto cur = head_;
    bool found = false;
    for (auto &x : *cur)
      if (x.id == id) {
        found = true;
        x.state->token->alive.store(false, std::memory_order_relaxed);
        break;
      }
    if (!found)
      return false;

    auto new_vec = std::make_shared<Vec>();
    new_vec->reserve(cur->size() - 1);
    for (const auto &item : *cur) {
      if (item.id != id) {
        if (!item.one_shot ||
            item.state->active.load(std::memory_order_relaxed)) {
          new_vec->push_back(item);
        }
      }
    }
    head_ = new_vec;
    return true;
  }

  void dispatch(E &e) const {
    std::shared_ptr<const Vec> ptr;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ptr = head_;
    }

    for (const auto &entry : *ptr) {
      if (entry.one_shot) {
        bool expected = true;
        if (entry.state->active.load(std::memory_order_relaxed)) {
          if (entry.state->active.compare_exchange_strong(expected, false,
                                                          std::memory_order_relaxed)) {
            entry.state->token->alive.store(false, std::memory_order_relaxed);
            entry.state->cb(e);
          }
        }
      } else {
        entry.state->cb(e);
      }
    }
  }

private:
  std::shared_ptr<const Vec> head_;
  mutable std::mutex mutex_;
  detail::callback_id_t next_id_ = 1;
};

// ----------------------------------------------------------------------

template <typename Pred, typename Func> auto filter(Pred &&pred, Func &&func) {
  using E = detail::extract_event_type_t<Func>;
  return [p = std::forward<Pred>(pred),
          f = std::forward<Func>(func)](E &e) mutable {
    if (p(std::as_const(e)))
      f(e);
  };
}

template <ThreadingPolicy P> class EventDispatcher;

template <typename E, ThreadingPolicy P = ThreadingPolicy::MultiReadHeavy>
class EventHandle {
  friend class EventDispatcher<P>;
  EventDispatcher<P> *d_ = nullptr;
  std::weak_ptr<void> t_; // dispatcher lifetime
  detail::weak_reg_token_ptr r_; // registration token
  detail::callback_id_t id_ = 0;

  EventHandle(EventDispatcher<P> *d, std::weak_ptr<void> t,
              detail::weak_reg_token_ptr r, detail::callback_id_t i)
      : d_(d), t_(std::move(t)), r_(std::move(r)), id_(i) {}

public:
  EventHandle() = default;
  ~EventHandle() { reset(); }

  EventHandle(EventHandle &&o) noexcept
      : d_(o.d_), t_(std::move(o.t_)), r_(std::move(o.r_)), id_(o.id_) {
    o.d_ = nullptr;
    o.id_ = 0;
  }

  EventHandle &operator=(EventHandle &&o) noexcept {
    if (this != &o) {
      reset();
      d_ = o.d_;
      t_ = std::move(o.t_);
      r_ = std::move(o.r_);
      id_ = o.id_;
      o.d_ = nullptr;
      o.id_ = 0;
    }
    return *this;
  }

  void reset() {
    if (id_ && d_ && !t_.expired())
      d_->template removeCallback<E>(id_);
    id_ = 0;
    d_ = nullptr;
    t_.reset();
    r_.reset();
  }

  [[nodiscard]] bool valid() const {
    if (id_ == 0 || t_.expired())
      return false;
    auto tok = r_.lock();
    if (!tok)
      return false;
    return tok->alive.load(std::memory_order_relaxed);
  }
  [[nodiscard]] detail::callback_id_t id() const { return id_; }
};

template <ThreadingPolicy Policy = ThreadingPolicy::MultiReadHeavy>
class EventGroup {
  std::vector<detail::FixedFunction<void(), 48>> handles_;

public:
  ~EventGroup() { clear(); }
  EventGroup() = default;
  EventGroup(const EventGroup &) = delete;

  template <typename E> void add(EventHandle<E, Policy> &&h) {
    if (h.valid())
      handles_.emplace_back([h = std::move(h)]() mutable { h.reset(); });
  }

  void clear() {
    for (auto &c : handles_) c();
    handles_.clear();
  }
};

template <typename E, ThreadingPolicy P> class Publisher {
  EventSlot<E, P> *slot_;

public:
  explicit Publisher(EventSlot<E, P> *s) : slot_(s) {}
  void publish(E &e) const {
    if constexpr (detail::HasGlobalFilter<E>) {
      if (!EventFilter<E>::filter(std::as_const(e)))
        return;
    }
    if (slot_)
      slot_->dispatch(e);
  }
  void publish(E &&e) const {
    if constexpr (detail::HasGlobalFilter<E>) {
      if (!EventFilter<E>::filter(std::as_const(e)))
        return;
    }
    if (slot_)
      slot_->dispatch(e);
  }
};

template <ThreadingPolicy Policy = ThreadingPolicy::MultiReadHeavy>
class EventQueue {
  EventDispatcher<Policy> &d_;
  std::mutex m_;
  std::vector<detail::FixedFunction<void(), 64>> q_;

public:
  explicit EventQueue(EventDispatcher<Policy> &d) : d_(d) {}

  template <typename T> void enqueue(T &&e) {
    using Raw = std::remove_cvref_t<T>;
    static_assert(FinalEvent<Raw>, "Final only");
    {
      std::lock_guard<std::mutex> lock(m_);
      q_.emplace_back([this, ev = std::forward<T>(e)]() mutable {
        d_.dispatch(std::move(ev));
      });
    }
  }

  void process() {
    std::vector<detail::FixedFunction<void(), 64>> snap;
    {
      std::lock_guard<std::mutex> lock(m_);
      if (q_.empty())
        return;
      snap.swap(q_);
    }
    for (auto &c : snap)
      c();
  }

  void clear() {
    std::lock_guard<std::mutex> lock(m_);
    q_.clear();
  }
};

template <ThreadingPolicy Policy> class EventDispatcher {
  struct SlotEntry {

    std::uint64_t id = 0;
    std::unique_ptr<SlotBase> slot;
    bool operator<(const SlotEntry &o) const { return id < o.id; }
    bool operator<(std::uint64_t oid) const { return id < oid; }
    friend bool operator<(std::uint64_t oid, const SlotEntry &o) {
      return oid < o.id;
    }
  };

  struct EmptyMtx {};
  using MapMtx = std::conditional_t<Policy == ThreadingPolicy::MultiReadHeavy,
                                    std::shared_mutex, EmptyMtx>;

  mutable std::vector<SlotEntry> slots_;
  [[no_unique_address]] mutable MapMtx map_mtx_;
  std::shared_ptr<void> lifetime_;

  template <typename E> EventSlot<E, Policy> *find_slot_fast() const {
    const auto k = detail::type_id<E>();
    auto find = [&]() -> EventSlot<E, Policy> * {
      auto it = std::lower_bound(slots_.begin(), slots_.end(), k);
      if (it != slots_.end() && it->id == k)
        return static_cast<EventSlot<E, Policy> *>(it->slot.get());
      return nullptr;
    };
    if constexpr (Policy == ThreadingPolicy::SingleThread)
      return find();
    else {
      std::shared_lock l(map_mtx_);
      return find();
    }
  }

  template <typename E> EventSlot<E, Policy> *get_or_create_slot() {
    const auto k = detail::type_id<E>();
    auto make = [&]() {
      auto it = std::lower_bound(slots_.begin(), slots_.end(), k);
      if (it != slots_.end() && it->id == k)
        return static_cast<EventSlot<E, Policy> *>(it->slot.get());
      auto s = std::make_unique<EventSlot<E, Policy>>();
      auto *p = s.get();
      slots_.insert(it, {k, std::move(s)});
      return p;
    };
    if constexpr (Policy == ThreadingPolicy::SingleThread)
      return make();
    else {
      {
        std::shared_lock l(map_mtx_);
        auto it = std::lower_bound(slots_.begin(), slots_.end(), k);
        if (it != slots_.end() && it->id == k)
          return static_cast<EventSlot<E, Policy> *>(it->slot.get());
      }
      std::unique_lock l(map_mtx_);
      return make();
    }
  }

public:
  EventDispatcher() : lifetime_(std::make_shared<int>(0)) {
    slots_.reserve(32);
  }

  template <typename T> void dispatch(T &&e) const {
    using Raw = std::remove_cvref_t<T>;
    static_assert(FinalEvent<Raw>, "Final only");
    static_assert(!std::is_const_v<std::remove_reference_t<T>>,
                  "No const dispatch");
    if constexpr (detail::HasGlobalFilter<Raw>) {
      if (!EventFilter<Raw>::filter(std::as_const(e)))
        return;
    }
    if (auto *s = find_slot_fast<Raw>())
      s->dispatch(e);
  }

  template <typename T> [[nodiscard]] auto getPublisher() {
    return Publisher<std::remove_cvref_t<T>, Policy>(
        get_or_create_slot<std::remove_cvref_t<T>>());
  }

  template <typename F>
  [[nodiscard]] auto registerCallback(F &&f, int p = 0, bool os = false) {
    using E = typename detail::extract_event_type_t<F>;
    return registerCallbackFor<E>(std::forward<F>(f), p, os);
  }

  template <typename E, typename F>
  [[nodiscard]] auto registerCallbackFor(F &&f, int p = 0, bool os = false) {
    static_assert(FinalEvent<E>, "Final only");
    auto *s = get_or_create_slot<E>();
    auto [id, token] =
        s->add(typename EventSlot<E, Policy>::Callback(std::forward<F>(f)), p,
               os);
    return EventHandle<E, Policy>(this, lifetime_, token, id);
  }

  template <typename E> bool removeCallback(detail::callback_id_t id) {
    if (auto *s = find_slot_fast<E>())
      return s->remove(id);
    return false;
  }
};

} // namespace ur::event
