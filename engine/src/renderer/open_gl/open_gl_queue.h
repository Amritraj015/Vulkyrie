#pragma once

#include "vlkypch.h"
#include "renderer/open_gl/open_gl_command_list.h"
#include "renderer/rhi/rhi_types.h"

namespace Vulkyrie {

    struct OpenGLSemaphoreSubmit final {};

    class OpenGLQueue {
    public:
        void
        Submit(std::span<const OpenGLCommandList *const> lists, std::span<const OpenGLSemaphoreSubmit> waits, std::span<const OpenGLSemaphoreSubmit> signals);
        QueueType Type() const noexcept;

        u64 NextSignalValue();
    };

} // namespace Vulkyrie
