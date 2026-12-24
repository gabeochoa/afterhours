#pragma once

#include <memory>
#include <mutex>

// Namespace scope only. Inside a struct or class body use
// SINGLETON_CLASS_FWD -- a plain `inline` member is ill-formed there, and the
// compiler error does not mention this macro.
#define SINGLETON_FWD(type) \
    struct type;            \
    inline std::shared_ptr<type> type##_single;

#define SINGLETON_CLASS_FWD(type) \
    struct type;                  \
    static inline std::shared_ptr<type> type##_single;

// A function-local static does the synchronising. The plain
// if-then-reset this replaced raced when two threads reached first use
// together, and EntityHelper is exactly the singleton concurrent
// worlds reach together. type##_single still owns the object.
#define SINGLETON(type)                                                    \
    inline static type &create() {                                         \
        static type *instance = [] {                                       \
            type##_single.reset(new type());                               \
            return type##_single.get();                                    \
        }();                                                               \
        return *instance;                                                  \
    }                                                                      \
    [[nodiscard]] inline static type &get() { return create(); }

#define SINGLETON_PARAM(type, param_type)                              \
    inline static type *create(const param_type &pt) {                 \
        static std::once_flag once;                                    \
        std::call_once(once,                                           \
                       [&] { type##_single.reset(new type(pt)); });    \
        return type##_single.get();                                    \
    }                                                                  \
    [[nodiscard]] inline static type &get() { return *type##_single; }
