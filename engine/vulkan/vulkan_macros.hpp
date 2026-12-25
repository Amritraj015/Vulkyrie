#pragma once

// Helpful Vulkan renderer macros

#define VE_VK_RETURN_STATUS_ON_FAILURE(expr, statusCode)                                                                                                       \
    do {                                                                                                                                                       \
        if (const auto result = (expr); VK_SUCCESS != result) {                                                                                                \
            VERROR("Vulkan Error Code: {}", std::to_underlying(result));                                                                                       \
            return statusCode;                                                                                                                                 \
        }                                                                                                                                                      \
    } while (false)

#define VE_VK_RETURN_UNEXPECTED_ON_FAILURE(expr, statusCode)                                                                                                   \
    do {                                                                                                                                                       \
        if (const auto result = (expr); VK_SUCCESS != result) {                                                                                                \
            VERROR("Vulkan Error Code: {}", std::to_underlying(result));                                                                                       \
            return std::unexpected(statusCode);                                                                                                                \
        }                                                                                                                                                      \
    } while (false)

#define VE_VK_MARK_DEVICE_LOST_ON_FAILURE(context, expr)                                                                                                       \
    do {                                                                                                                                                       \
        if (const auto result = (expr); VK_SUCCESS != result) {                                                                                                \
            VERROR("Vulkan Error Code: {}", std::to_underlying(result));                                                                                       \
            context->MarkDeviceLost();                                                                                                                         \
        }                                                                                                                                                      \
    } while (false)
