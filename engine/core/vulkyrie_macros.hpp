#pragma once

// Contains every macro of the engine. Modules cannot export macros, so each module file includes this header in its
// global module fragment, and so does any plain file that uses a macro. This file must only contain macros, and must
// not include any other engine header.

// -------------------------------------------------------------------------------------------------------------------
// Platform and language helpers
// -------------------------------------------------------------------------------------------------------------------

// Platform detection
#if defined(WIN32) || defined(_WIN32) || defined(__WIN32__) || defined(_WIN64)

// Windows OS.
#define VE_PLATFORM_WINDOWS 1

#if defined(VE_EXPORTS)
#define VE_API __declspec(dllexport)
#else
#define VE_API __declspec(dllimport)
#endif

#elif defined(__linux__) || defined(__gnu_linux__)

// Linux OS.
#define VE_PLATFORM_LINUX 1
#define VE_API __attribute__((visibility("default")))

#else

// Unsupported platform.
#error "Unknown platform!"
#define VE_API

#endif

#if defined(__GNUC__) || defined(__clang__)
#define VE_INLINE __attribute__((always_inline)) inline
#elif defined(_MSC_VER)
#define VE_INLINE __forceinline
#else
#define VE_INLINE inline
#endif

#define VE_DELETE_COPY(type)                                                                                                                                   \
    type(const type &) = delete;                                                                                                                               \
    type &operator=(const type &) = delete

#define VE_DELETE_MOVE(type)                                                                                                                                   \
    type(type &&) = delete;                                                                                                                                    \
    type &operator=(type &&) = delete

#define VE_DELETE_MOVE_AND_COPY(type)                                                                                                                          \
    VE_DELETE_COPY(type);                                                                                                                                      \
    VE_DELETE_MOVE(type)

#define BIT(x) 1u << x

#define VE_DEFAULT_MOVE(type)                                                                                                                                  \
    type(type &&) = default;                                                                                                                                   \
    type &operator=(type &&) = default

#define VE_DEFAULT_COPY(type)                                                                                                                                  \
    type(const type &) = default;                                                                                                                              \
    type &operator=(const type &) = default

// -------------------------------------------------------------------------------------------------------------------
// Status codes
// -------------------------------------------------------------------------------------------------------------------

#define VE_RETURN_ON_FAILURE(expr)                                                                                                                             \
    do {                                                                                                                                                       \
        if (const Vulkyrie::StatusCode _s = (expr); Vulkyrie::StatusCode::Successful != _s) return _s;                                                         \
    } while (false)

// -------------------------------------------------------------------------------------------------------------------
// Logging
// -------------------------------------------------------------------------------------------------------------------

// The following macro expansion values must align with the LogLevel enum values.
#define VULKYRIE_FATAL_LEVEL_LOG 0 // This is not required but added for completeness.
#define VULKYRIE_ERROR_LEVEL_LOG 1
#define VULKYRIE_WARN_LEVEL_LOG 2
#define VULKYRIE_INFO_LEVEL_LOG 3
#define VULKYRIE_DEBUG_LEVEL_LOG 4
#define VULKYRIE_TRACE_LEVEL_LOG 5

#if not defined(VE_LOG_LEVEL)
#define VE_LOG_LEVEL VULKYRIE_ERROR_LEVEL_LOG
#endif

// clang-format off

// Captures the file and line in which the macro is used. All log levels share this macro, so that they all do it in the
// same way.
#define VE_LOG_SITE LogSite{ FileNameFromPath(__FILE__), __LINE__ }

// Logs a fatal message.
#define VFATAL(fmt, ...) Logger::Log(LogLevel::Fatal, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)

// Logs an error message.
#define VERROR(fmt, ...) Logger::Log(LogLevel::Error, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)

// Logs a warning message if this level is compiled in. Otherwise, it does nothing.
#if VE_LOG_LEVEL >= VULKYRIE_WARN_LEVEL_LOG
#define VWARN(fmt, ...) Logger::Log(LogLevel::Warn, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)
#else
#define VWARN(fmt, ...)
#endif

// Logs an info message if this level is compiled in. Otherwise, it does nothing.
#if VE_LOG_LEVEL >= VULKYRIE_INFO_LEVEL_LOG
#define VINFO(fmt, ...) Logger::Log(LogLevel::Info, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)
#else
#define VINFO(fmt, ...)
#endif

// Logs a debug message if this level is compiled in. Otherwise, it does nothing.
#if VE_LOG_LEVEL >= VULKYRIE_DEBUG_LEVEL_LOG
#define VDEBUG(fmt, ...) Logger::Log(LogLevel::Debug, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)
#else
#define VDEBUG(fmt, ...)
#endif

// Logs a trace message if this level is compiled in. Otherwise, it does nothing.
#if VE_LOG_LEVEL >= VULKYRIE_TRACE_LEVEL_LOG
#define VTRACE(fmt, ...) Logger::Log(LogLevel::Trace, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)
#else
#define VTRACE(fmt, ...)
#endif

// clang-format on

// -------------------------------------------------------------------------------------------------------------------
// Assertions
// -------------------------------------------------------------------------------------------------------------------

#if defined(_MSC_VER)
#define VDEBUGBREAK() __debugbreak()
#elif defined(__clang__) || defined(__GNUC__)
#define VDEBUGBREAK() __builtin_trap()
#else
#include <cstdlib>
#define VDEBUGBREAK() std::abort()
#endif

#ifdef VE_DEBUG

// clang-format off
#define VASSERT(condition, message, ...)                                                                                                                       \
    do {                                                                                                                                                       \
        if (!(condition)) {                                                                                                                                    \
            VERROR("[ASSERT] " message __VA_OPT__(,) __VA_ARGS__);                                                                                                        \
            VERROR("  File: {}", __FILE__);                                                                                                                    \
            VERROR("  Line: {}", __LINE__);                                                                                                                    \
            VERROR("  Function: {}", __func__);                                                                                                                \
            VDEBUGBREAK();                                                                                                                                     \
        }                                                                                                                                                      \
    } while (false)

#define VASSERT_EXPR(condition, message, ...)                                                                                                                  \
    do {                                                                                                                                                       \
        if (!(condition)) {                                                                                                                                    \
            VERROR("[ASSERT] (" #condition ") " message __VA_OPT__(,) __VA_ARGS__);                                                                           \
            VERROR("  File: {}", __FILE__);                                                                                                                    \
            VERROR("  Line: {}", __LINE__);                                                                                                                    \
            VERROR("  Function: {}", __func__);                                                                                                                \
            VDEBUGBREAK();                                                                                                                                     \
        }                                                                                                                                                      \
    } while (false)

#else
// clang-format on

// Release: optional logging or no-op
#define VASSERT(condition, message, ...)                                                                                                                       \
    do {                                                                                                                                                       \
    } while (false)
#define VASSERT_EXPR(condition, message, ...)                                                                                                                  \
    do {                                                                                                                                                       \
    } while (false)

#endif

// -------------------------------------------------------------------------------------------------------------------
// Profiling
// -------------------------------------------------------------------------------------------------------------------

// VE_PROFILING says whether the profiler is part of the build. CMake sets it for every file: to 1 in the Debug and
// release-profiling presets, and to 0 in the Release presets.
//
// If it is 1, `Profiler::SetEnabled` turns the profiler on and off. If it is 0, the build contains none of its code.
// These macros are then empty and `Profiler` doesn't exist, so a line that uses `Profiler` directly needs an #if around
// it.
//
// VE_PROFILE_SCOPE("Physics - Broadphase") measures the time from here to the end of the block, if the profiler is on.
// VE_PROFILE_WAIT("Renderer - Wait for the GPU") does the same for a block that only waits. Time that the main thread
// spends in such a block isn't counted as work.
//
// The name must be a string literal. Every scope with that name, on any thread, adds to the same row.
//
// VE_PROFILE_END_FRAME() ends a frame, and VE_PROFILE_SKIP_FRAME() ends one that wasn't drawn. `Engine` calls them, so
// an app doesn't have to.
#if VE_PROFILING
#define VE_PROFILE_CONCAT(a, b) a##b
#define VE_PROFILE_LINE(line, ...) const ::Vulkyrie::ProfileScope VE_PROFILE_CONCAT(veProfileScope, line)(__VA_ARGS__)
#define VE_PROFILE_SCOPE(name) VE_PROFILE_LINE(__LINE__, name)
#define VE_PROFILE_WAIT(name) VE_PROFILE_LINE(__LINE__, name, true)
#define VE_PROFILE_END_FRAME() ::Vulkyrie::Profiler::EndFrame()
#define VE_PROFILE_SKIP_FRAME() ::Vulkyrie::Profiler::SkipFrame()
#else
#define VE_PROFILE_SCOPE(name)
#define VE_PROFILE_WAIT(name)
#define VE_PROFILE_END_FRAME()
#define VE_PROFILE_SKIP_FRAME()
#endif

// -------------------------------------------------------------------------------------------------------------------
// Memory
// -------------------------------------------------------------------------------------------------------------------

#define VE_MEMORY_TAGS(X)                                                                                                                                      \
    X(Physics)                                                                                                                                                 \
    X(Rendering)                                                                                                                                               \
    X(Audio)                                                                                                                                                   \
    X(Core)                                                                                                                                                    \
    X(Input)                                                                                                                                                   \
    X(Events)                                                                                                                                                  \
    X(Networking)                                                                                                                                              \
    X(Materials)                                                                                                                                               \
    X(Platform)                                                                                                                                                \
    X(Assets)                                                                                                                                                  \
    X(Editor)                                                                                                                                                  \
    X(GpuVram)                                                                                                                                                 \
    X(ThirdParty)                                                                                                                                              \
    X(Untagged)

// Turns `VE_MEMORY_SCOPE` on or off, which assigns allocations to a subsystem. It is on by default, in Release too,
// because it only updates a few counters. To compile `VE_MEMORY_SCOPE` out completely, define this as 0 before
// including the engine.
#if !defined(VE_MEMORY_TRACKING)
#define VE_MEMORY_TRACKING 1
#endif

#if VE_MEMORY_TRACKING
#define VE_MEMORY_SCOPE_CONCAT(a, b) a##b
#define VE_MEMORY_SCOPE_LINE(tag, line) ::Vulkyrie::MemoryScope VE_MEMORY_SCOPE_CONCAT(veMemoryScope, line)(tag)
#define VE_MEMORY_SCOPE(tag) VE_MEMORY_SCOPE_LINE(tag, __LINE__)
#else
#define VE_MEMORY_SCOPE_CONCAT(a, b)
#define VE_MEMORY_SCOPE_LINE(tag, line)
#define VE_MEMORY_SCOPE(tag)
#endif

/** @brief Turns on a table that records every allocation: its address, size, tag, thread and timestamp, and optionally
 * the callstack that made it.
 *
 * It is on by default in Debug and off in Release. Every allocation inserts an entry into a hash table, and every free
 * removes one. That is fine in a debug session, but too slow for a shipped game. Without the table there is no leak
 * detection and no list of hot spots, but the counters for each subsystem stay exact. */
#if !defined(VE_MEMORY_DEEP_TRACKING)
#if defined(VE_DEBUG)
#define VE_MEMORY_DEEP_TRACKING 1
#else
#define VE_MEMORY_DEEP_TRACKING 0
#endif
#endif

/** @brief Turns on capturing the callstack of every allocation. It is off by default, even in Debug, because capturing
 * one takes between hundreds of nanoseconds and a few microseconds, which is far more than the rest of the table costs.
 * Turn it on while you are looking for a leak, and off again afterwards. */
#define VE_MEMORY_CALLSTACKS 0

#if !defined(VE_MEMORY_CALLSTACKS)
#define VE_MEMORY_CALLSTACKS 0
#endif

// -------------------------------------------------------------------------------------------------------------------
// Renderer
// -------------------------------------------------------------------------------------------------------------------

#define VE_RENDERER_QUEUE_TYPES(X)                                                                                                                             \
    X(Graphics)                                                                                                                                                \
    X(Compute)                                                                                                                                                 \
    X(Transfer)

// NOTE: Will enable the following when needed.
// X(SparseBinding)
// X(VideoEncode)
// X(VideoDecode)
