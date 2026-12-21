module;

#include "vulkyrie_macros.h"

#include <string_view>

#include <glad/glad.h>
#include <GLFW/glfw3.h>

module vulkyrie.renderer.open_gl.open_gl_context;

import vulkyrie.types;
import vulkyrie.core.logger;
import vulkyrie.core.status_codes;
import vulkyrie.core.types.application_types;
import vulkyrie.core.types.static_string;
import vulkyrie.renderer.rhi.barrier_types;
import vulkyrie.renderer.rhi.pipeline_types;
import vulkyrie.renderer.rhi.resource_types;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.renderer.open_gl.open_gl_types;

namespace Vulkyrie {

    namespace {

        /** @brief Alignment the GL sizing estimate rounds to. Covers the usual uniform/storage buffer offset
         * alignments; nothing here is bound at an offset, so it only shapes the report's arithmetic. */
        constexpr u64 GL_STORAGE_ALIGNMENT = 256;

    } // namespace

    OpenGLContext::OpenGLContext(const DeviceCreationInfo &info)
        : mDeviceCreationInfo(info)
        , mCapabilities()
        , mContextCreated(false) {
    }

    StatusCode OpenGLContext::Initialize() {
        auto *window = static_cast<GLFWwindow *>(mDeviceCreationInfo.WindowHandle.NativeWindow);

        // Make the OpenGL context current.
        glfwMakeContextCurrent(window);

        // Check if the OpenGL context is current.
        if (glfwGetCurrentContext() != window) {
            VFATAL("Could not make OpenGL context current.");

            mContextCreated = false;

            return StatusCode::FailedToInitializeRendererContext;
        }

        // GLAD: load all OpenGL function pointers
        if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) {
            VFATAL("Failed to initialize GLAD");

            glfwMakeContextCurrent(nullptr);

            mContextCreated = false;

            return StatusCode::FailedToInitializeGLAD;
        }

#if defined(VE_DEBUG)
        i32 contextFlags = 0;
        glGetIntegerv(GL_CONTEXT_FLAGS, &contextFlags);

        if (contextFlags & GL_CONTEXT_FLAG_DEBUG_BIT) {
            glEnable(GL_DEBUG_OUTPUT);
            glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);

            glDebugMessageCallback(
                [](GLenum source,
                   GLenum type,
                   GLuint id,
                   GLenum severity,
                   [[maybe_unused]] GLsizei length,
                   const GLchar *message,
                   [[maybe_unused]] const void *userParam) {
                    std::string_view sourceView;
                    switch (source) {
                        case GL_DEBUG_SOURCE_API:
                            sourceView = "API";
                            break;
                        case GL_DEBUG_SOURCE_WINDOW_SYSTEM:
                            sourceView = "Window System";
                            break;
                        case GL_DEBUG_SOURCE_SHADER_COMPILER:
                            sourceView = "Shader Compiler";
                            break;
                        case GL_DEBUG_SOURCE_THIRD_PARTY:
                            sourceView = "Third Party";
                            break;
                        case GL_DEBUG_SOURCE_APPLICATION:
                            sourceView = "Application";
                            break;
                        case GL_DEBUG_SOURCE_OTHER:
                        default:
                            sourceView = "Other";
                            break;
                    }

                    std::string_view typeView;
                    switch (type) {
                        case GL_DEBUG_TYPE_ERROR:
                            typeView = "Error";
                            break;
                        case GL_DEBUG_TYPE_DEPRECATED_BEHAVIOR:
                            typeView = "Deprecated Behavior";
                            break;
                        case GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR:
                            typeView = "Undefined Behavior";
                            break;
                        case GL_DEBUG_TYPE_PORTABILITY:
                            typeView = "Portability";
                            break;
                        case GL_DEBUG_TYPE_PERFORMANCE:
                            typeView = "Performance";
                            break;
                        case GL_DEBUG_TYPE_MARKER:
                            typeView = "Marker";
                            break;
                        case GL_DEBUG_TYPE_PUSH_GROUP:
                            typeView = "Push Group";
                            break;
                        case GL_DEBUG_TYPE_POP_GROUP:
                            typeView = "Pop Group";
                            break;
                        case GL_DEBUG_TYPE_OTHER:
                        default:
                            typeView = "Other";
                            break;
                    }

                    switch (severity) {
                        case GL_DEBUG_SEVERITY_HIGH:
                            VERROR("[OpenGLRenderer] Source: {}, Type: {}, ID: {}, Severity: High: {}", sourceView, typeView, id, message);
                            break;
                        case GL_DEBUG_SEVERITY_MEDIUM:
                            VWARN("[OpenGLRenderer] Source: {}, Type: {}, ID: {}, Severity: Medium: {}", sourceView, typeView, id, message);
                            break;
                        case GL_DEBUG_SEVERITY_LOW:
                            VDEBUG("[OpenGLRenderer] Source: {}, Type: {}, ID: {}, Severity: Low: {}", sourceView, typeView, id, message);
                            break;
                        case GL_DEBUG_SEVERITY_NOTIFICATION:
                        default:
                            VTRACE("[OpenGLRenderer] Source: {}, Type: {}, ID: {}, Severity: Notification: {}", sourceView, typeView, id, message);
                            break;
                    }
                },
                nullptr);

            glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, nullptr, GL_TRUE);
        }

        VINFO("Renderer Info");
        VINFO("*****************************************************************************************");
        VINFO("API              | OpenGL");
        VINFO("Version          | {}", reinterpret_cast<const char *>(glGetString(GL_VERSION)));
        VINFO("Vendor           | {}", reinterpret_cast<const char *>(glGetString(GL_VENDOR)));
        VINFO("Renderer         | {}", reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
        VINFO("*****************************************************************************************");
#endif

        const auto &surfaceExtent = mDeviceCreationInfo.GraphicsSettings.WindowDimensions;
        glViewport(0, 0, static_cast<GLsizei>(surfaceExtent.Width), static_cast<GLsizei>(surfaceExtent.Height));

        mContextCreated = true;

        return StatusCode::Successful;
    }

    OpenGLImage OpenGLContext::CreateImage(const TextureDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    OpenGLBuffer OpenGLContext::CreateBuffer(const BufferDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    OpenGLSampler OpenGLContext::CreateSampler(const SamplerDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    OpenGLShaderModule OpenGLContext::CreateShaderModule(const ShaderBlob &blob) {
        (void)blob;
        return {};
    }

    OpenGLPipeline OpenGLContext::CreateGraphicsPipeline(const GraphicsPipelineDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    OpenGLPipeline OpenGLContext::CreateComputePipeline(const ComputePipelineDescriptor &descriptor) {
        (void)descriptor;
        return {};
    }

    void OpenGLContext::DestroyImage(OpenGLImage image) {
        (void)image;
    }

    void OpenGLContext::DestroyBuffer(OpenGLBuffer buffer) {
        (void)buffer;
    }

    void OpenGLContext::DestroySampler(OpenGLSampler sampler) {
        (void)sampler;
    }

    void OpenGLContext::DestroyShaderModule(OpenGLShaderModule shaderModule) {
        (void)shaderModule;
    }

    void OpenGLContext::DestroyPipeline(OpenGLPipeline pipeline) {
        (void)pipeline;
    }

    void OpenGLContext::WaitIdle() const {
        glFinish();
    }

    ResourceMemoryRequirements OpenGLContext::GetImageMemoryRequirements(const TextureDescriptor &descriptor) const {
        // An estimate, and that is all it can be: GL owns texture storage and exposes no way to ask what an
        // allocation costs. It never reaches a packer either - OpenGLBackend::kHasMemoryAliasing is false, so the
        // frame graph keeps its offsets to itself and this only feeds the aliasing report.
        return ResourceMemoryRequirements{ .Size = EstimateTextureBytes(descriptor), .Alignment = GL_STORAGE_ALIGNMENT };
    }

    ResourceMemoryRequirements OpenGLContext::GetBufferMemoryRequirements(const BufferDescriptor &descriptor) const {
        return ResourceMemoryRequirements{ .Size = descriptor.Size, .Alignment = GL_STORAGE_ALIGNMENT };
    }

} // namespace Vulkyrie
