export module vulkyrie.renderer.renderer_impl:internal.passes.triangle_pass;

import std;
import glm;
import vulkyrie.renderer.common.transient_registry;
import vulkyrie.renderer.frame_graph.frame_graph;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.renderer.frame_graph.resources.frame_graph_texture;
import vulkyrie.rhi.backend_concepts;
import vulkyrie.rhi.rendering_types;

namespace Vulkyrie {

    // TODO: Remove this once the renderer draws the application's objects.
    /** @brief Adds a pass that clears an image and draws the triangle into it.
     * @tparam B The renderer backend.
     * @param graph The graph to add the pass to.
     * @param target The image to draw into.
     * @param depth The id of the registered depth texture descriptor. The texture must have the same size as the image.
     * @param pipeline The triangle's pipeline, which must be built for the format of the image.
     * @returns The handle to the image with the triangle, for the next pass that uses it. */
    template <RendererBackend B>
    [[nodiscard]] FrameGraphHandle<FrameGraphTexture<B>>
    AddTrianglePass(FrameGraph<B> &graph, FrameGraphHandle<FrameGraphTexture<B>> target, TransientTextureID depth, const typename B::Pipeline &pipeline) {
        struct PassData final {
            typename B::Pipeline Pipeline;
        };

        graph.template AddPass<PassData>(
            "Triangle",
            [&](typename FrameGraph<B>::Builder &builder, PassData &data) {
                target = builder.AddColorAttachment(target, { .ClearColor = glm::vec4(0.01f, 0.01f, 0.01f, 1.0f) });
                (void)builder.SetDepthAttachment(builder.template Create<FrameGraphTexture<B>>("Depth", depth));

                data.Pipeline = pipeline;
            },
            [](const PassData &data, FrameGraphPassContext<B> &context) {
                context.Commands.BindPipeline(data.Pipeline);
                context.Commands.Draw(3, 1, 0, 0);
            });

        return target;
    }

} // namespace Vulkyrie
