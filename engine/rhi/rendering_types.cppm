module;

export module vulkyrie.rhi.rendering_types;

import std;
import glm;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;

export namespace Vulkyrie {

    // enum class IndexType : u8 { UInt8, UInt16, UInt32 };

    /** @brief What an attachment holds when a pass starts drawing into it. */
    enum class LoadOp : u8 {
        /** @brief What it held before. */
        Load,

        /** @brief The clear value. */
        Clear,

        /** @brief Anything. Only for a pass that draws over every pixel. */
        DontCare,
    };

    /** @brief What happens to an attachment when the pass is done. The frame graph decides it. */
    enum class StoreOp : u8 {
        /** @brief It's kept. */
        Store,

        /** @brief It's lost, which saves memory bandwidth. */
        DontCare,
    };

    /** @brief How a pass draws into a color attachment. */
    struct ColorAttachmentOptions final {
        /** @brief What the image holds when the pass starts. */
        LoadOp Load{ LoadOp::Clear };

        /** @brief The color of every pixel at the start, for `LoadOp::Clear`. */
        glm::vec4 ClearColor{ 0.0f };
    };

    /** @brief How a pass draws into a depth attachment. */
    struct DepthAttachmentOptions final {
        /** @brief What the image holds when the pass starts. */
        LoadOp Load{ LoadOp::Clear };

        /** @brief The depth of every pixel at the start, for `LoadOp::Clear`. 0 is the far end, because depth is reversed. */
        f32 ClearDepth{ 0.0f };
    };

    /** @brief One image that a pass draws colors into.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct ColorAttachment final {
        const TImage *Image{ nullptr };
        ColorAttachmentOptions Options{};
        StoreOp Store{ StoreOp::Store };
    };

    /** @brief The image that a pass draws depth into.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct DepthAttachment final {
        /** @brief Null for a pass without depth. */
        const TImage *Image{ nullptr };
        DepthAttachmentOptions Options{};
        StoreOp Store{ StoreOp::Store };
    };

    /** @brief The images that draws go to until `EndRendering`.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct RenderingInfo final {
        /** @brief The size of every attachment, in pixels. */
        Extent2D Extents{};

        /** @brief The color attachments. A shader's output number is the place in here. */
        std::span<const ColorAttachment<TImage>> Colors{};

        /** @brief The depth attachment, if the pass has one. */
        DepthAttachment<TImage> Depth{};
    };

} // namespace Vulkyrie
