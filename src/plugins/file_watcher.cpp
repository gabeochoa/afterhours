#include "file_watcher.h"

#include <cmath>
#include <mutex>
#include <utility>

#ifdef __APPLE__
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#endif

namespace afterhours::file_watcher {

struct Watcher::Impl {
    std::mutex mutex;
    std::vector<Event> events;
    std::size_t limit = 4096;
    bool overflowed = false;
    std::uint64_t generation = 0;

    void push_event(std::filesystem::path path, bool must_rescan,
                    std::uint64_t from) {
        std::lock_guard lock(mutex);
        if (from != generation || overflowed) return;
        if (events.size() >= limit) {
            events.clear();
            events.push_back({{}, true, generation});
            overflowed = true;
            return;
        }
        events.push_back({std::move(path), must_rescan, generation});
    }

#ifdef __APPLE__
    struct StreamContext {
        Impl *impl = nullptr;
        std::uint64_t generation = 0;
    };

    FSEventStreamRef stream = nullptr;
    dispatch_queue_t queue = nullptr;
    std::unique_ptr<StreamContext> context;

    static void callback(ConstFSEventStreamRef, void *info, size_t count,
                         void *event_paths,
                         const FSEventStreamEventFlags *flags,
                         const FSEventStreamEventId *) {
        auto *ctx = static_cast<StreamContext *>(info);
        auto paths = static_cast<CFArrayRef>(event_paths);
        for (size_t i = 0; i < count; ++i) {
            auto cf_path = static_cast<CFStringRef>(
                CFArrayGetValueAtIndex(paths, static_cast<CFIndex>(i)));
            const CFIndex size = CFStringGetMaximumSizeForEncoding(
                                     CFStringGetLength(cf_path),
                                     kCFStringEncodingUTF8) +
                                 1;
            std::string path(static_cast<size_t>(size), '\0');
            if (!CFStringGetCString(cf_path, path.data(), size,
                                    kCFStringEncodingUTF8))
                continue;
            path.resize(std::char_traits<char>::length(path.c_str()));
            const auto flag = flags ? flags[i] : FSEventStreamEventFlags{};
            const bool rescan =
                (flag & (kFSEventStreamEventFlagMustScanSubDirs |
                         kFSEventStreamEventFlagUserDropped |
                         kFSEventStreamEventFlagKernelDropped |
                         kFSEventStreamEventFlagRootChanged |
                         kFSEventStreamEventFlagMount |
                         kFSEventStreamEventFlagUnmount)) != 0;
            ctx->impl->push_event(path, rescan, ctx->generation);
        }
    }

    bool start_native(const std::vector<std::filesystem::path> &roots,
                      double latency) {
        std::vector<CFStringRef> strings;
        std::vector<const void *> values;
        for (const auto &root : roots) {
            CFStringRef value = CFStringCreateWithCString(
                kCFAllocatorDefault, root.c_str(), kCFStringEncodingUTF8);
            if (!value) continue;
            strings.push_back(value);
            values.push_back(value);
        }
        if (values.empty()) return false;
        CFArrayRef paths = CFArrayCreate(kCFAllocatorDefault, values.data(),
                                         static_cast<CFIndex>(values.size()),
                                         &kCFTypeArrayCallBacks);
        context = std::make_unique<StreamContext>(StreamContext{this, generation});
        FSEventStreamContext stream_context{};
        stream_context.info = context.get();
        stream = FSEventStreamCreate(
            kCFAllocatorDefault, &Impl::callback, &stream_context, paths,
            kFSEventStreamEventIdSinceNow, latency,
            kFSEventStreamCreateFlagUseCFTypes |
                kFSEventStreamCreateFlagFileEvents |
                kFSEventStreamCreateFlagWatchRoot);
        CFRelease(paths);
        for (auto *value : strings) CFRelease(value);
        if (!stream) {
            context.reset();
            return false;
        }
        queue = dispatch_queue_create("afterhours.file_watcher",
                                      DISPATCH_QUEUE_SERIAL);
        FSEventStreamSetDispatchQueue(stream, queue);
        if (!FSEventStreamStart(stream)) {
            stop_native();
            return false;
        }
        return true;
    }

    void stop_native() {
        if (!stream) return;
        FSEventStreamStop(stream);
        FSEventStreamFlushSync(stream);
        FSEventStreamInvalidate(stream);
        FSEventStreamRelease(stream);
        stream = nullptr;
        if (queue) {
            dispatch_sync_f(queue, nullptr, [](void *) {});
            dispatch_release(queue);
            queue = nullptr;
        }
        context.reset();
    }
#endif
};

Watcher::Watcher() : impl_(std::make_unique<Impl>()) {}
Watcher::~Watcher() { stop(); }

std::uint64_t Watcher::generation() const {
    std::lock_guard lock(impl_->mutex);
    return impl_->generation;
}

StartResult Watcher::start(const std::vector<std::filesystem::path> &roots,
                           Options options) {
    stop();
#ifndef __APPLE__
    (void)roots;
    (void)options;
    return Unsupported{};
#else
    if (roots.empty()) return Error{"At least one watch root is required"};
    if (!std::isfinite(options.latency_seconds) || options.latency_seconds < 0.0 ||
        options.max_pending_events == 0) return Error{"Invalid watcher options"};
    std::vector<std::filesystem::path> canonical;
    for (const auto &root : roots) {
        std::error_code error;
        auto path = std::filesystem::canonical(root, error);
        if (error) return Error{error.message()};
        canonical.push_back(std::move(path));
    }
    {
        std::lock_guard lock(impl_->mutex);
        impl_->limit = options.max_pending_events;
        ++impl_->generation;
    }
    if (!impl_->start_native(canonical, options.latency_seconds))
        return Error{"Unable to create FSEvents stream"};
    return Started{};
#endif
}

void Watcher::stop() {
#ifdef __APPLE__
    impl_->stop_native();
#endif
    std::lock_guard lock(impl_->mutex);
    impl_->events.clear();
    impl_->overflowed = false;
}

std::vector<Event> Watcher::drain() {
    std::lock_guard lock(impl_->mutex);
    impl_->overflowed = false;
    return std::exchange(impl_->events, {});
}

}
