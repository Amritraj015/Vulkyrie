module;

#include <span>

export module vulkyrie.renderer.open_gl.open_gl_queue;

import vulkyrie.renderer.open_gl.open_gl_command_list;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.types;
import vulkyrie.core.types.static_string;

export namespace Vulkyrie {

    struct OpenGLSemaphoreSubmit final {};

    class OpenGLQueue {
    public:
        void
        Submit(std::span<const OpenGLCommandList *const> lists, std::span<const OpenGLSemaphoreSubmit> waits, std::span<const OpenGLSemaphoreSubmit> signals);
        QueueType Type() const noexcept;

        u64 NextSignalValue();
    };

} // namespace Vulkyrie
