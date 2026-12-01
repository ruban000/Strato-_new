// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <android/performance_hint.h>
#include <dlfcn.h>
#include <unistd.h>
#include <chrono>
#include <cstdint>
#include <cstddef>

namespace skyline::performance {
    // Resolve API 33 symbols at runtime so older devices still load libskyline.
    class RecordPerformanceHint {
        void *library{};
        APerformanceHintSession *session{};
        // Explicit NDK ABI types: referring to API-33 declarations even in
        // decltype triggers availability errors on older minSdk targets.
        using GetManager = APerformanceHintManager *(*)();
        using CreateSession = APerformanceHintSession *(*)(APerformanceHintManager *, const int32_t *, std::size_t, int64_t);
        using ReportDuration = int (*)(APerformanceHintSession *, int64_t);
        using CloseSession = void (*)(APerformanceHintSession *);
        ReportDuration report{};
        CloseSession close{};
      public:
        explicit RecordPerformanceHint(bool enabled) {
            if (!enabled) return;
            library = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
            if (!library) return;
            auto getManager = reinterpret_cast<GetManager>(dlsym(library, "APerformanceHint_getManager"));
            auto create = reinterpret_cast<CreateSession>(dlsym(library, "APerformanceHint_createSession"));
            report = reinterpret_cast<decltype(report)>(dlsym(library, "APerformanceHint_reportActualWorkDuration"));
            close = reinterpret_cast<decltype(close)>(dlsym(library, "APerformanceHint_closeSession"));
            if (!getManager || !create || !report || !close) return;
            auto *manager = getManager();
            if (!manager) return;
            const int32_t tid = gettid();
            // A recording slot is CPU work, not an entire 33 ms frame.
            session = create(manager, &tid, 1, 4'000'000);
        }
        RecordPerformanceHint(const RecordPerformanceHint &) = delete;
        ~RecordPerformanceHint() {
            if (session) close(session);
            if (library) dlclose(library);
        }
        bool Active() const { return session != nullptr; }
        void Report(std::chrono::steady_clock::duration elapsed) {
            if (session) {
                const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
                if (ns > 0) report(session, ns);
            }
        }
    };
}
