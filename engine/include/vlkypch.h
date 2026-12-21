#pragma once

#include "vulkyrie_prelude.h"
#include "vulkyrie_macros.h"

#include "core/logger.h"
#include "debug/profiler.h"

// Unsigned int types.
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

// Signed int types.
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;

// Floating point types
using f32 = float;
using f64 = double;

using usize = std::size_t;

// Memory subsystem vocabulary: the thread-local scope stack and the linker anchor that keeps the global operator
// new/delete override from being dropped. Kept self-contained so it introduces no circular include with this header.
#include "memory/memory_scope.h"

// #if defined(VE_USE_DOUBLE_INSTEAD_OF_FLOAT)
// typedef f64 decimal;
// #else
// typedef f32 decimal;
// #endif
//
// typedef glm::qua<decimal, glm::defaultp> quat;
// typedef glm::vec<2, decimal, glm::defaultp> vec2;
// typedef glm::vec<3, decimal, glm::defaultp> vec3;
// typedef glm::vec<4, decimal, glm::defaultp> vec4;
// typedef glm::mat<2, 2, decimal, glm::defaultp> mat2;
// typedef glm::mat<3, 3, decimal, glm::defaultp> mat3;
// typedef glm::mat<4, 4, decimal, glm::defaultp> mat4;

/** @brief A scoped pointer type alias using std::unique_ptr.
 * @tparam T The type of the object being pointed to.
 */
template <typename T> using Scope = std::unique_ptr<T>;
template <typename T, typename... Args> constexpr Scope<T> CreateScope(Args &&...args) {
    return std::make_unique<T>(std::forward<Args>(args)...);
}

/** @brief A reference counted pointer type alias using std::shared_ptr.
 * @tparam T The type of the object being pointed to.
 */
template <typename T> using Ref = std::shared_ptr<T>;
template <typename T, typename... Args> constexpr Ref<T> CreateRef(Args &&...args) {
    return std::make_shared<T>(std::forward<Args>(args)...);
}
