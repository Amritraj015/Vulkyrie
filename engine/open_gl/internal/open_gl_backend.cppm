export module vulkyrie.open_gl.internal.open_gl_backend;

import vulkyrie.core.graphics_api;
import vulkyrie.core.types.static_string;
import vulkyrie.open_gl.internal.open_gl_command_list;
import vulkyrie.open_gl.internal.open_gl_context;
import vulkyrie.open_gl.internal.open_gl_pool;
import vulkyrie.open_gl.internal.open_gl_queue;
import vulkyrie.open_gl.internal.open_gl_swapchain;
import vulkyrie.open_gl.internal.open_gl_types;
import vulkyrie.core.types;

export namespace Vulkyrie {

    struct OpenGLBackend {
        // Types.
        using Context = OpenGLContext;
        using Queue = OpenGLQueue;
        using CommandList = OpenGLCommandList;
        using CommandPool = OpenGLPool;
        using Swapchain = OpenGLSwapchain;

        // Handles.
        using Image = OpenGLImage;
        using Buffer = OpenGLBuffer;
        using Sampler = OpenGLSampler;
        using Pipeline = OpenGLPipeline;
        using ShaderModule = OpenGLShaderModule;

        using SemaphoreSubmit = OpenGLSemaphoreSubmit;

        static constexpr StaticString kName = "OpenGL";
        static constexpr GraphicsAPI kType = GraphicsAPI::OpenGL;
        static constexpr u32 kFramesInFlight = 2;
        static constexpr bool kUsesBindlessHeap = false;
        static constexpr bool kHasTimelineSync = false;
        static constexpr bool kHasExplicitBarriers = false;
        static constexpr bool kHasMemoryAliasing = false;
        static constexpr bool kRecordsInParallel = false;
    };

} // namespace Vulkyrie
