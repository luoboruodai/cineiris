#pragma once
// KinoLens — Bounded, lazily initialized shared render executor (private header).
// Pure C++17, no AE callbacks. One persistent pool per loaded core, caller included
// in the participant budget (<= min(16, hardware_concurrency)). Helper slots are
// leased non-blockingly across frames; callers run inline when saturated, nested
// inside an executor job, or when worker resources are unavailable.

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace aliris {
namespace detail {

inline constexpr int kExecutorMaxParticipants = 16;
inline constexpr int kExecutorRowSpan = 8;

// Test-only configuration: maximum helper slots a caller may lease. < 0 (default)
// means the normal pool budget; 0 forces inline execution without leased helpers.
// Must be set by tests before running renders, never changed by a render.
inline std::atomic<int>& executorTestMaxHelpersStorage() {
    static std::atomic<int> value{-1};
    return value;
}

inline void setExecutorTestMaxHelpers(int maxHelpers) {
    executorTestMaxHelpersStorage().store(maxHelpers, std::memory_order_relaxed);
}

class RenderExecutor {
public:
    struct JobBase {
        std::atomic<int> next{0};
        std::atomic<int> remaining{0};
        int numChunks = 0;
        int count = 0;
        int span = kExecutorRowSpan;
        std::mutex errMu;
        std::exception_ptr firstError;
        std::mutex doneMu;
        std::condition_variable doneCv;
        void (*runSpan)(JobBase&, int, int) = nullptr;

        void runClaimedChunks() {
            for (;;) {
                const int c = next.fetch_add(1, std::memory_order_relaxed);
                if (c < 0 || c >= numChunks) break;
                const int begin = c * span;
                const int end = (begin + span < count) ? (begin + span) : count;
                if (begin >= end) continue;
                try {
                    runSpan(*this, begin, end);
                } catch (...) {
                    std::lock_guard<std::mutex> lk(errMu);
                    if (!firstError) firstError = std::current_exception();
                }
            }
        }
    };

    struct ExecutingJobScope {
        bool prev;
        static bool& flag() {
            static thread_local bool value = false;
            return value;
        }
        ExecutingJobScope() : prev(flag()) { flag() = true; }
        ~ExecutingJobScope() { flag() = prev; }
    };

    RenderExecutor() {
        const unsigned int hw = std::thread::hardware_concurrency();
        const unsigned int participants =
            (hw == 0u) ? 4u : std::min(8u, hw);
        const int wantedHelpers = (participants > 1u) ? static_cast<int>(participants - 1u) : 0;

        try {
            threads_.reserve(static_cast<size_t>(wantedHelpers));
            for (int i = 0; i < wantedHelpers; ++i) {
                threads_.emplace_back([this, i]() { workerLoop(i); });
                ++activeHelpers_;
            }
        } catch (...) {
            // Resource failure: retain successfully started helpers; if none
            // started, callers execute inline. Never throw out of lazy init.
        }
    }

    ~RenderExecutor() {
        for (int i = 0; i < activeHelpers_; ++i) {
            Slot& s = slots_[i];
            {
                std::lock_guard<std::mutex> lk(s.mu);
                s.stop = true;
            }
            s.cv.notify_one();
        }
        for (std::thread& t : threads_) {
            if (t.joinable()) t.join();
        }
    }

    RenderExecutor(const RenderExecutor&) = delete;
    RenderExecutor& operator=(const RenderExecutor&) = delete;

    int activeHelpers() const { return activeHelpers_; }

    // Non-blocking lease of up to maxWanted idle slots. Never throws: per-slot lock
    // failures are skipped and reported via the exact returned lease count.
    int leaseHelpers(JobBase& job, int maxWanted, int* outIndices) noexcept {
        int n = 0;
        if (maxWanted <= 0) return 0;
        for (int i = 0; i < activeHelpers_ && n < maxWanted; ++i) {
            Slot& s = slots_[i];
            try {
                std::unique_lock<std::mutex> lk(s.mu, std::try_to_lock);
                if (!lk.owns_lock()) continue;
                if (s.stop || s.job != nullptr) continue;
                s.job = &job;
                job.remaining.fetch_add(1, std::memory_order_relaxed);
                outIndices[n++] = i;
            } catch (...) {
                continue;
            }
        }
        for (int i = 0; i < n; ++i) {
            slots_[outIndices[i]].cv.notify_one();
        }
        return n;
    }

    void waitForJob(JobBase& job, int leasedCount) noexcept {
        if (leasedCount <= 0) return;
        try {
            std::unique_lock<std::mutex> lk(job.doneMu);
            job.doneCv.wait(lk, [&job]() {
                return job.remaining.load(std::memory_order_acquire) == 0;
            });
            return;
        } catch (...) {
        }
        // Last-resort fallback (mutex/CV failures are not expected): only observe
        // completion and release the caller while holding doneMu so the last helper
        // has finished touching doneCv/doneMu before the caller can destroy job.
        for (;;) {
            try {
                std::unique_lock<std::mutex> lk(job.doneMu, std::try_to_lock);
                if (lk.owns_lock() &&
                    job.remaining.load(std::memory_order_acquire) == 0) {
                    return;
                }
            } catch (...) {
                // Never throw out of the noexcept fallback.
            }
            std::this_thread::yield();
        }
    }

    static bool isExecutingJob() noexcept { return ExecutingJobScope::flag(); }

private:
    struct alignas(64) Slot {
        mutable std::mutex mu;
        std::condition_variable cv;
        bool stop = false;
        JobBase* job = nullptr;
    };

    void workerLoop(int idx) noexcept {
        Slot& s = slots_[idx];
        for (;;) {
            JobBase* job = nullptr;
            {
                std::unique_lock<std::mutex> lk(s.mu);
                s.cv.wait(lk, [&s]() { return s.stop || s.job != nullptr; });
                if (s.stop) return;
                job = s.job;
            }
            {
                ExecutingJobScope scope;
                job->runClaimedChunks();
            }
            {
                std::lock_guard<std::mutex> lk(s.mu);
                if (s.job == job) s.job = nullptr;
            }
            // Last access to job happens under doneMu; remaining is decremented as the
            // worker's final job-state update before notifying. Once remaining reaches
            // zero and the caller observes it under doneMu, the helper touches only
            // slot memory afterwards.
            {
                std::lock_guard<std::mutex> lk(job->doneMu);
                const int prev = job->remaining.fetch_sub(1, std::memory_order_acq_rel);
                if (prev == 1) job->doneCv.notify_all();
            }
        }
    }

    mutable Slot slots_[kExecutorMaxParticipants - 1];
    std::vector<std::thread> threads_;
    std::atomic<int> activeHelpers_{0};
};

inline RenderExecutor& sharedRenderExecutor() {
    static RenderExecutor executor;
    return executor;
}

// Bounded parallel dispatch over [0, count) in fixed aligned spans with dynamic
// work claiming. Callers participate; leased helpers execute disjoint spans.
// First exception from any span is rethrown on the caller after all leased jobs drain.
template <typename Fn>
void parallelForChunksBounded(int count, int numThreads, Fn&& fn) {
    if (count <= 0) return;
    using FnType = typename std::remove_reference<Fn>::type;
    // numThreads <= 0 means "auto" (bounded by hardware concurrency, capped at 8);
    // previously clamp(numThreads, 1, ...) silently turned auto (0) into single-threaded.
    const int resolvedThreads =
        (numThreads <= 0)
            ? static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 2u, 8u))
            : numThreads;
    const int threads = std::clamp(resolvedThreads, 1, std::min(count, kExecutorMaxParticipants));
    const int span = kExecutorRowSpan;
    const int numChunks = (count + span - 1) / span;

    if (threads <= 1 || count <= span || RenderExecutor::isExecutingJob()) {
        fn(0, count);
        return;
    }

    struct LocalJob : RenderExecutor::JobBase {
        FnType* fnPtr = nullptr;
        static void invoke(RenderExecutor::JobBase& base, int b, int e) {
            LocalJob& self = static_cast<LocalJob&>(base);
            (*self.fnPtr)(b, e);
        }
    };

    LocalJob job;
    job.count = count;
    job.span = span;
    job.numChunks = numChunks;
    job.runSpan = &LocalJob::invoke;
    job.fnPtr = &fn;

    int leasedIds[kExecutorMaxParticipants - 1];
    int wanted = threads - 1;
    const int testCap = executorTestMaxHelpersStorage().load(std::memory_order_relaxed);
    if (testCap >= 0) wanted = std::min(wanted, testCap);

    RenderExecutor& pool = sharedRenderExecutor();
    const int leased = pool.leaseHelpers(job, wanted, leasedIds);

    {
        RenderExecutor::ExecutingJobScope scope;
        job.runClaimedChunks();
    }
    pool.waitForJob(job, leased);

    if (job.firstError) {
        std::rethrow_exception(job.firstError);
    }
}

}  // namespace detail
}  // namespace aliris
