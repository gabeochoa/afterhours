#pragma once

#include <optional>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <sys/resource.h>
#endif
#if defined(__APPLE__) || defined(__linux__)
#include <ctime>
#endif

namespace afterhours::profiling {
struct ProcessMetrics {
    std::optional<double> cpu_seconds;
    std::optional<double> resident_mb;
};
inline ProcessMetrics process_metrics() {
    ProcessMetrics result;
#if defined(__APPLE__)
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) {
        result.cpu_seconds = usage.ru_utime.tv_sec + usage.ru_utime.tv_usec / 1e6 +
                             usage.ru_stime.tv_sec + usage.ru_stime.tv_usec / 1e6;
    }
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                  reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        result.resident_mb = static_cast<double>(info.resident_size) / (1024. * 1024.);
#endif
    return result;
}

// CPU this thread was actually given, so being descheduled costs nothing
// and a neighbour's build can't move the reading. Wall clock keeps the
// other meaning: what a person waits through.
inline std::optional<double> thread_cpu_seconds() {
#if defined(__APPLE__) || defined(__linux__)
    timespec ts{};
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0) return std::nullopt;
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) / 1e9;
#else
    return std::nullopt;
#endif
}
}
