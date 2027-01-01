export module vulkyrie.core.logger:internal.log_formatting;

import std;

// NOTE: Logging must never allocate heap memory. The memory tracker overrides the global operator new and delete, and
// logs through VASSERT and VERROR itself. Also, the memory report at shutdown must not change the counters that it
// prints.
//
// The standard library has no `vformat_to_n` that stops at the end of a buffer. This module therefore provides an
// output iterator that cuts off the text, and a function that formats directly into the caller's stack buffer.
namespace Vulkyrie {

    /** @brief An output iterator that writes characters into a buffer of a fixed size. It drops everything that doesn't
     * fit, but still counts every character that the formatter wrote. */
    class TruncatingBufferIterator {
    public:
        using difference_type = std::ptrdiff_t;

        /** @brief The proxy that `operator*` returns. It ignores writes once the buffer is full. */
        struct Reference {
            char *Buffer;
            std::size_t Capacity;
            std::size_t Index;

            // This must be const and return void, because `std::output_iterator` requires that a const rvalue of the
            // proxy can be assigned to.
            void operator=(char character) const { // NOLINT(misc-unconventional-assign-operator)
                if (Index < Capacity) {
                    Buffer[Index] = character;
                }
            }
        };

        TruncatingBufferIterator() = default;

        /** @brief Creates an iterator that writes into `buffer` and ignores everything after `capacity` characters.
         * @param buffer The destination character buffer.
         * @param capacity The maximum number of characters to store.
         */
        TruncatingBufferIterator(char *buffer, std::size_t capacity)
            : _buffer(buffer)
            , _capacity(capacity) {
        }

        [[nodiscard]] Reference operator*() const {
            return Reference{ _buffer, _capacity, _index };
        }

        TruncatingBufferIterator &operator++() {
            ++_index;
            return *this;
        }

        TruncatingBufferIterator operator++(int) {
            TruncatingBufferIterator copy = *this;
            ++_index;
            return copy;
        }

        /** @brief Returns how many characters the formatter wrote, including the dropped ones. */
        [[nodiscard]] std::size_t Emitted() const {
            return _index;
        }

    private:
        char *_buffer = nullptr;
        std::size_t _capacity = 0;
        std::size_t _index = 0;
    };

    static_assert(std::output_iterator<TruncatingBufferIterator, const char &>);

    /** @brief Formats directly into `buffer` without allocating heap memory, and cuts off what doesn't fit.
     * @param buffer The destination character buffer.
     * @param capacity The maximum number of characters to write.
     * @param fmt The format string, in the style of `std::format`.
     * @param args The type-erased format arguments.
     * @returns The number of characters that were written, which is at most `capacity`.
     */
    [[nodiscard]] inline std::size_t FormatToBuffer(char *buffer, std::size_t capacity, std::string_view fmt, std::format_args args) {
        const TruncatingBufferIterator end = std::vformat_to(TruncatingBufferIterator(buffer, capacity), fmt, args);
        return end.Emitted() < capacity ? end.Emitted() : capacity;
    }

    /** @brief Writes `"<file> (<line>): "` into `buffer` without allocating heap memory, and cuts off what doesn't fit.
     *
     * It uses `TruncatingBufferIterator` and `std::to_chars` instead of `std::format`. The formatter already runs once
     * for the message, and a second run for this prefix would make every log call slower.
     *
     * @param buffer The destination character buffer.
     * @param capacity The maximum number of characters to write.
     * @param fileName The file name to write, without its directory.
     * @param line The line number to write.
     * @returns The number of characters that were written, which is at most `capacity`.
     */
    [[nodiscard]] inline std::size_t FormatSiteToBuffer(char *buffer, std::size_t capacity, std::string_view fileName, int line) {
        TruncatingBufferIterator out(buffer, capacity);

        const auto write = [&out](std::string_view text) {
            for (const char character : text) {
                *out = character;
                ++out;
            }
        };

        write(fileName);
        write(" (");

        // This is wide enough for any `int`, so a line number always fits.
        std::array<char, 16> digits{};
        const std::to_chars_result result = std::to_chars(digits.data(), digits.data() + digits.size(), line);
        write(std::string_view{ digits.data(), static_cast<std::size_t>(result.ptr - digits.data()) });

        write("): ");

        return out.Emitted() < capacity ? out.Emitted() : capacity;
    }

} // namespace Vulkyrie
