export module vulkyrie.open_gl.internal.open_gl_queue;

import std;
import vulkyrie.open_gl.internal.open_gl_command_list;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;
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
