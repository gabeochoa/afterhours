#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

namespace afterhours {

// Borrowed synchronous; never store.
template <typename Signature> struct FunctionRef;

template <typename R, typename... Args> struct FunctionRef<R(Args...)> {
  FunctionRef() = default;
  FunctionRef(std::nullptr_t) {}

  // Stateful counts itself; const stays.
  template <typename Fn>
    requires(!std::is_same_v<std::remove_cvref_t<Fn>, FunctionRef> &&
             !std::is_same_v<std::remove_cvref_t<Fn>, std::nullptr_t> &&
             std::is_invocable_r_v<R, std::remove_reference_t<Fn> &, Args...>)
  FunctionRef(Fn &&fn) {
    using T = std::remove_reference_t<Fn>;
    if constexpr (std::is_function_v<T>) {
      storage.function = reinterpret_cast<void (*)()>(&fn);
      call = [](Storage storage, Args... args) -> R {
        T *target = reinterpret_cast<T *>(storage.function);
        if constexpr (std::is_void_v<R>)
          (*target)(static_cast<Args>(args)...);
        else
          return (*target)(static_cast<Args>(args)...);
      };
    } else {
      storage.object = const_cast<void *>(static_cast<const void *>(&fn));
      call = [](Storage storage, Args... args) -> R {
        T *target = static_cast<T *>(storage.object);
        if constexpr (std::is_void_v<R>)
          (*target)(static_cast<Args>(args)...);
        else
          return (*target)(static_cast<Args>(args)...);
      };
    }
  }

  explicit operator bool() const { return call != nullptr; }

  R operator()(Args... args) const {
    return call(storage, static_cast<Args>(args)...);
  }

private:
  // Function pointer isn't object pointer.
  union Storage {
    void *object = nullptr;
    void (*function)();
  };

  Storage storage;
  R (*call)(Storage, Args...) = nullptr;
};

}
