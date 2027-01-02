module;

#include "vulkyrie_macros.hpp"

module vulkyrie.core.debug.profiler;

import std;
import vulkyrie.core.logger;
import vulkyrie.core.types;

#if VE_PROFILING

namespace Vulkyrie::detail {

    namespace {

        /** @brief Appends a text as a JSON string, with quotes and escaped characters.
         * @param json Receives the text.
         * @param text The text. */
        void appendText(std::string &json, std::string_view text) {
            json += '"';

            for (const char character : text) {
                if ('"' == character || '\\' == character) {
                    json += '\\';
                    json += character;
                } else if (static_cast<unsigned char>(character) < 0x20) {
                    std::format_to(std::back_inserter(json), "\\u{:04x}", static_cast<unsigned>(character));
                } else {
                    json += character;
                }
            }

            json += '"';
        }

    } // namespace

    void ProfileTrace::Begin(u64 now) {
        for (Thread &thread : mThreads) {
            const std::scoped_lock lock(thread.Mutex);
            thread.Events.clear();
        }

        mStart.store(now, std::memory_order_relaxed);
        mIsActive.store(1, std::memory_order_release);
    }

    void ProfileTrace::Add(u32 thread, u32 row, u64 start, u64 end) {
        Thread &target = mThreads[thread];
        const std::scoped_lock lock(target.Mutex);

        // Check again now that the lock is held and `End` can't run in between. After `End`, nobody would ever read the
        // scope.
        if (0 == mIsActive.load(std::memory_order_acquire) || start < mStart.load(std::memory_order_relaxed)) {
            return;
        }

        // Reserve all of the memory at once. Growing step by step would copy the scopes, which takes long enough to
        // show up in the timeline.
        if (0 == target.Events.capacity()) {
            target.Events.reserve(kMaxEventsPerThread);
        }

        if (target.Events.size() < kMaxEventsPerThread) {
            target.Events.push_back({ .Start = start, .End = end, .Row = row });
        }
    }

    void ProfileTrace::NameThread(u32 thread, std::string_view name) {
        Thread &target = mThreads[thread];
        const std::scoped_lock lock(target.Mutex);

        target.Name = {};
        std::ranges::copy(name.substr(0, target.Name.size() - 1), target.Name.begin());
    }

    void ProfileTrace::End(std::ostream &out, f64 microsecondsPerTick, const ProfilerCore &core) {
        mIsActive.store(0, std::memory_order_relaxed);

        const u64 traceStart = mStart.load(std::memory_order_relaxed);
        std::string json = R"({"traceEvents":[)";
        std::string_view separator = "\n";

        for (u32 i = 0; i < mThreads.size(); ++i) {
            Thread &thread = mThreads[i];
            const std::scoped_lock lock(thread.Mutex);

            if (thread.Events.empty()) {
                continue;
            }

            if (kMaxEventsPerThread == thread.Events.size()) {
                VWARN("The timeline of one thread ends early, because it holds only {} scopes.", kMaxEventsPerThread);
            }

            const std::string name = '\0' == thread.Name.front() ? std::format("Thread {}", i) : std::string{ thread.Name.data() };
            std::format_to(std::back_inserter(json), R"({}{{"ph":"M","pid":1,"tid":{},"name":"thread_name","args":{{"name":)", separator, i);
            appendText(json, name);
            json += "}}";
            separator = ",\n";

            // A scope must come before the scopes inside it, which ended earlier.
            std::ranges::sort(thread.Events, [](const Event &a, const Event &b) { return a.Start != b.Start ? a.Start < b.Start : a.End > b.End; });

            for (const Event &event : thread.Events) {
                // Perfetto reads whole nanoseconds. Round the start and the end, and compute the duration from the
                // results. If the duration were rounded on its own, a scope could end 1 ns after the start of the next
                // one or after the end of the scope around it, and Perfetto reports such overlaps as errors.
                const f64 start = std::round(static_cast<f64>(event.Start - traceStart) * microsecondsPerTick * 1'000.0);
                const f64 end = std::round(static_cast<f64>(event.End - traceStart) * microsecondsPerTick * 1'000.0);

                std::format_to(std::back_inserter(json),
                               R"({}{{"ph":"X","pid":1,"tid":{},"ts":{:.3f},"dur":{:.3f},"name":)",
                               separator,
                               i,
                               start / 1'000.0,
                               (end - start) / 1'000.0);
                appendText(json, core.NameOf(event.Row));
                json += '}';

                if (json.size() > 65'536) {
                    out << json;
                    json.clear();
                }
            }

            // This also frees the memory.
            thread.Events = {};
        }

        out << json << "\n]}\n";
    }

} // namespace Vulkyrie::detail

#endif
