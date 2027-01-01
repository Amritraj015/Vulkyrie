module;

#include "vulkyrie_macros.hpp"

export module vulkyrie.rhi.rendering_types;

import std;
import glm;
import vulkyrie.core.types;
import vulkyrie.core.types.application_types;

export namespace Vulkyrie {

    // enum class IndexType : u8 { UInt8, UInt16, UInt32 };

    /** @brief What an attachment contains when a pass starts to draw into it. */
    enum class LoadOp : u8 {
        /** @brief The attachment keeps its previous contents. */
        Load,

        /** @brief The attachment is filled with the clear value. */
        Clear,

        /** @brief The contents are undefined. Only use this for a pass that draws over every pixel. */
        DontCare,
    };

    /** @brief What happens to an attachment when the pass is done. The frame graph decides it. */
    enum class StoreOp : u8 {
        /** @brief The contents are kept. */
        Store,

        /** @brief The contents are discarded, which saves memory bandwidth. */
        DontCare,
    };

    /** @brief How a pass draws into a color attachment. */
    struct ColorAttachmentOptions final {
        /** @brief What the attachment contains when the pass starts. */
        LoadOp Load{ LoadOp::Clear };

        /** @brief The color that `LoadOp::Clear` fills the attachment with. */
        glm::vec4 ClearColor{ 0.0f };
    };

    /** @brief How a pass draws into a depth attachment. */
    struct DepthAttachmentOptions final {
        /** @brief What the attachment contains when the pass starts. */
        LoadOp Load{ LoadOp::Clear };

        /** @brief The depth that `LoadOp::Clear` fills the attachment with. 0 is the far end, because the engine uses
         * reversed depth. */
        f32 ClearDepth{ 0.0f };
    };

    /** @brief A color attachment of a pass.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct ColorAttachment final {
        const TImage *Image{ nullptr };
        ColorAttachmentOptions Options{};
        StoreOp Store{ StoreOp::Store };
    };

    /** @brief The image that a pass draws depth into.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct DepthAttachment final {
        /** @brief The depth image. It is null for a pass without depth. */
        const TImage *Image{ nullptr };
        DepthAttachmentOptions Options{};
        StoreOp Store{ StoreOp::Store };
    };

    /** @brief The attachments that are drawn into until `EndRendering`.
     * @tparam TImage The backend's image type. */
    template <typename TImage> struct RenderingInfo final {
        /** @brief The size of every attachment, in pixels. */
        Extent2D Extents{};

        /** @brief The color attachments. The location of a shader output is the index into this list. */
        std::span<const ColorAttachment<TImage>> Colors{};

        /** @brief The depth attachment, if the pass has one. */
        DepthAttachment<TImage> Depth{};
    };

    /** @brief How much was recorded into a command list, or into all lists of a frame. */
    struct CommandStatistics final {
        /** @brief How many draw commands were recorded. */
        u32 DrawCalls{ 0 };

        /** @brief How many batches of barriers were recorded. One batch can contain many barriers. */
        u32 BarrierBatches{ 0 };

        /** @brief How many times a pipeline was bound. */
        u32 PipelineBinds{ 0 };

        /** @brief Adds the statistics of another list.
         * @param other The statistics to add.
         * @returns The sum. */
        constexpr VE_INLINE CommandStatistics &operator+=(const CommandStatistics &other) noexcept {
            DrawCalls += other.DrawCalls;
            BarrierBatches += other.BarrierBatches;
            PipelineBinds += other.PipelineBinds;

            return *this;
        }

        /** @brief Returns whether all values are equal. */
        friend constexpr bool operator==(const CommandStatistics &, const CommandStatistics &) = default;
    };

    // The defaulted `operator==` is used here so that this module defines it, because GCC 16 crashes otherwise.
    static_assert(CommandStatistics{} == CommandStatistics{});

} // namespace Vulkyrie
