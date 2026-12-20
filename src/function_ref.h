#pragma once

#include <cstddef>
#include <type_traits>
#include <utility>

namespace afterhours {

// A callable borrowed for one synchronous call: an object address (or a
// function pointer) plus the thunk that knows how to call it. It owns
// nothing, so it may only travel down a call that finishes before the
// callable it borrows does, and nothing may store one. That is the whole
// difference from std::function, which is still the right type for a
// listener, a deferred job, or anything else called later.
//
// The point is the code on the other side. A body taking a FunctionRef is
// written and code-generated once, however many lambdas reach it, and the
// template that used to be the body shrinks to an adapter that builds one
// of these. The call itself is one indirect jump, which is small beside
// the font measurement, row build, or file read such a body is doing.
template <typename Signature> struct FunctionRef;

template <typename R, typename... Args> struct FunctionRef<R(Args...)> {
  FunctionRef() = default;
  FunctionRef(std::nullptr_t) {}

  // The callable is borrowed as it stands, never copied or moved: a
  // stateful functor counts its own calls, and a const one stays const.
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
  // A function pointer is not an object pointer, so the two are kept apart
  // rather than cast through void *.
  union Storage {
    void *object = nullptr;
    void (*function)();
  };

  Storage storage;
  R (*call)(Storage, Args...) = nullptr;
};

} // namespace afterhours
