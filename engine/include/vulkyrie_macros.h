#pragma once

// Every engine macro. Modules cannot export macros, so each module file includes this header in its global module
// fragment, as does any plain file that uses one. Macros only: no declarations and no engine includes.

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
        Vulkyrie::StatusCode _s = (expr);                                                                                                                      \
        if (Vulkyrie::StatusCode::Successful != _s) return _s;                                                                                                 \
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

// Captures the file and line of the macro's expansion point. Kept as its own macro so every level agrees.
#define VE_LOG_SITE LogSite{ FileNameFromPath(__FILE__), __LINE__ }

// Logs a fatal message.
#define VFATAL(fmt, ...) Logger::Log(LogLevel::Fatal, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)

// Logs an error message.
#define VERROR(fmt, ...) Logger::Log(LogLevel::Error, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)

// Logs a warning message if warning level logs are enabled else noop.
#if VE_LOG_LEVEL >= VULKYRIE_WARN_LEVEL_LOG
#define VWARN(fmt, ...) Logger::Log(LogLevel::Warn, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)
#else
#define VWARN(fmt, ...)
#endif

// Logs an info message if info level logs are enabled else noop.
#if VE_LOG_LEVEL >= VULKYRIE_INFO_LEVEL_LOG
#define VINFO(fmt, ...) Logger::Log(LogLevel::Info, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)
#else
#define VINFO(fmt, ...)
#endif

// Logs a debug message if debug level logs are enabled else noop.
#if VE_LOG_LEVEL >= VULKYRIE_DEBUG_LEVEL_LOG
#define VDEBUG(fmt, ...) Logger::Log(LogLevel::Debug, VE_LOG_SITE, fmt __VA_OPT__(,) __VA_ARGS__)
#else
#define VDEBUG(fmt, ...)
#endif

// Logs a trace message if trace level logs are enabled else noop.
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

#define VLKY_PROFILE 0
#if VLKY_PROFILE
// Resolve which function signature macro will be used. Note that this only
// is resolved when the (pre)compiler starts, so the syntax highlighting
// could mark the wrong one in your editor!
#if defined(__GNUC__) || (defined(__MWERKS__) && (__MWERKS__ >= 0x3000)) || (defined(__ICC) && (__ICC >= 600)) || defined(__ghs__)
#define VLKY_FUNC_SIG __PRETTY_FUNCTION__
#elif defined(__DMC__) && (__DMC__ >= 0x810)
#define VLKY_FUNC_SIG __PRETTY_FUNCTION__
#elif (defined(__FUNCSIG__) || (_MSC_VER))
#define VLKY_FUNC_SIG __FUNCSIG__
#elif (defined(__INTEL_COMPILER) && (__INTEL_COMPILER >= 600)) || (defined(__IBMCPP__) && (__IBMCPP__ >= 500))
#define VLKY_FUNC_SIG __FUNCTION__
#elif defined(__BORLANDC__) && (__BORLANDC__ >= 0x550)
#define VLKY_FUNC_SIG __FUNC__
#elif defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 199901)
#define VLKY_FUNC_SIG __func__
#elif defined(__cplusplus) && (__cplusplus >= 201103)
#define VLKY_FUNC_SIG __func__
#else
#define VLKY_FUNC_SIG "VLKY_FUNC_SIG unknown!"
#endif

#define VLKY_PROFILE_BEGIN_SESSION(name, filepath) ::Vulkyrie::Profiler::GetSingleton().BeginSession(name, filepath)
#define VLKY_PROFILE_END_SESSION() ::Vulkyrie::Profiler::GetSingleton().EndSession()
#define VLKY_PROFILE_SCOPE_LINE(name, line) ::Vulkyrie::Timer timer##line(name)
#define VLKY_PROFILE_SCOPE(name) VLKY_PROFILE_SCOPE_LINE(name, __LINE__)
#define VLKY_PROFILE_FUNCTION() VLKY_PROFILE_SCOPE(VLKY_FUNC_SIG)
#else
#define VLKY_PROFILE_BEGIN_SESSION(name, filepath)
#define VLKY_PROFILE_END_SESSION()
#define VLKY_PROFILE_SCOPE(name)
#define VLKY_PROFILE_FUNCTION()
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

// Master switch for scope-based attribution. On by default (including release — the cheap tier is
// release-safe). Define to 0 before including the engine to compile `VE_MEMORY_SCOPE` out entirely.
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

/** @brief Master switch for the deep tier: a per-allocation table recording address, size, tag, thread,
 * timestamp and (optionally) call site.
 *
 * On by default in Debug, off in Release. It costs a hashed insert and erase per allocation, which is fine for
 * a debug session and not for a shipping frame - the cheap counters stay exact either way, so turning this off
 * loses leak detection and hot spots but never loses attribution. */
#if !defined(VE_MEMORY_DEEP_TRACKING)
#if defined(VE_DEBUG)
#define VE_MEMORY_DEEP_TRACKING 1
#else
#define VE_MEMORY_DEEP_TRACKING 0
#endif
#endif

/** @brief Master switch for per-allocation callstack capture. Off by default even in Debug: capturing a stack
 * costs hundreds of nanoseconds to microseconds per allocation, which is a different order of overhead from the
 * deep table itself. Turn it on when hunting a specific leak, not as a standing configuration. */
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
    X(Transfer)                                                                                                                                                \
    X(SparseBinding)                                                                                                                                           \
    X(VideoEncode)                                                                                                                                             \
    X(VideoDecode)
