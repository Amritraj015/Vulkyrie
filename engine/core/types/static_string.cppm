module;

#include "vulkyrie_macros.hpp"

#include <cstddef>

export module vulkyrie.core.types.static_string;

import std;

export namespace Vulkyrie {

    /** @brief A reference to text that is known at compile time to live in static storage, so it can be stored without
     * copying it. It accepts string literals. It rejects `std::string`, `const char *` and anything that is built at
     * runtime, and there is deliberately no way around that. If a name has to vary, take it from a table of literals.
     */
    class StaticString final {
    public:
        constexpr StaticString() noexcept = default;

        /** @brief Refers to a string literal.
         *
         * The constructor must stay `consteval`. That forces every call to be a constant expression, so an array whose
         * address is only known at runtime is rejected. With `constexpr`, local arrays would be accepted, and a stored
         * reference to one would dangle.
         *
         * @tparam N The size of the array, which is deduced. The NUL at its end isn't counted in the size of the
         * string.
         * @param literal The character array to refer to. */
        template <size_t N>
        consteval StaticString(const char (&literal)[N]) // NOLINT(misc-explicit-constructor)
            : _data{ literal }
            , _size{ N - 1 } {
            if ('\0' != literal[N - 1]) {
                throw "A static string must be created from a string literal.";
            }
        }

        /** @brief Returns a pointer to the characters, which end with a NUL. */
        [[nodiscard]] VE_INLINE constexpr const char *Data() const noexcept {
            return _data;
        }

        /** @brief Returns the number of characters, without the NUL at the end. */
        [[nodiscard]] VE_INLINE constexpr size_t Size() const noexcept {
            return _size;
        }

        /** @brief Returns whether the string has no characters. */
        [[nodiscard]] VE_INLINE constexpr bool IsEmpty() const noexcept {
            return _size == 0;
        }

        /** @brief Returns a view of the characters, for formatting and comparison. */
        [[nodiscard]] VE_INLINE constexpr std::string_view View() const noexcept {
            return std::string_view{ _data, _size };
        }

        /** @brief Converts to `std::string_view` implicitly. */
        [[nodiscard]] VE_INLINE constexpr operator std::string_view() const noexcept { // NOLINT(misc-explicit-constructor)
            return View();
        }

        /** @brief Compares the contents. This is the only overload, because a second one that takes `StaticString`
         * would make `name == "literal"` ambiguous. */
        friend constexpr bool operator==(const StaticString &lhs, std::string_view rhs) noexcept {
            return lhs.View() == rhs;
        }

    private:
        const char *_data = "";
        size_t _size = 0;
    };

    static_assert(std::is_trivially_copyable_v<StaticString>, "StaticString must be trivially copyable so nodes stay cheap to move.");

} // namespace Vulkyrie

/** @brief Formats a StaticString the same way as std::string_view. */
template <> struct std::formatter<Vulkyrie::StaticString> : std::formatter<std::string_view> {
    template <typename FormatContext> auto format(const Vulkyrie::StaticString &value, FormatContext &ctx) const {
        return std::formatter<std::string_view>::format(value.View(), ctx);
    }
};
