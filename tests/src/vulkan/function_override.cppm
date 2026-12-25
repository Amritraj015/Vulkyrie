module;

#include "vulkyrie_macros.hpp"

export module tests.vulkan.function_override;

import std;

export namespace Vulkyrie::Tests {

    /** @brief Replaces a Vulkan function until the end of the scope. Create it after the device, which loads the function.
     * @tparam Function The type of the function pointer. */
    template <typename Function> class FunctionOverride final {
    public:
        /** @brief Replaces the function.
         * @param function The pointer that every caller goes through.
         * @param replacement What it points to until the end of the scope. */
        FunctionOverride(Function &function, Function replacement)
            : mFunction(function)
            , mOriginal(std::exchange(function, replacement)) {
        }

        VE_DELETE_MOVE_AND_COPY(FunctionOverride);

        ~FunctionOverride() {
            mFunction = mOriginal;
        }

    private:
        Function &mFunction;
        Function mOriginal;
    };

} // namespace Vulkyrie::Tests
