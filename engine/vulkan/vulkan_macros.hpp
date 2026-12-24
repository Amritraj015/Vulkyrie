#pragma once

// Vulkan result checks that return from their caller on failure.

#define VE_VK_RETURN_STATUS_ON_FAILURE(expr, statusCode)                                                                                                       \
    do {                                                                                                                                                       \
        const auto result = (expr);                                                                                                                            \
        if (VK_SUCCESS != result) {                                                                                                                            \
            VERROR("Vulkan Error Code: {}", std::to_underlying(result));                                                                                       \
            return statusCode;                                                                                                                                 \
        }                                                                                                                                                      \
    } while (false)

#define VE_VK_RETURN_UNEXPECTED_ON_FAILURE(expr, statusCode)                                                                                                   \
    do {                                                                                                                                                       \
        const auto result = (expr);                                                                                                                            \
        if (VK_SUCCESS != result) {                                                                                                                            \
            VERROR("Vulkan Error Code: {}", std::to_underlying(result));                                                                                       \
            return std::unexpected(statusCode);                                                                                                                \
        }                                                                                                                                                      \
    } while (false)
