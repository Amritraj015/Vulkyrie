export module vulkyrie.open_gl.open_gl_renderer;

import vulkyrie.renderer.renderer;
import vulkyrie.rhi.rhi_types;
import vulkyrie.core.types;

export namespace Vulkyrie {

    /** @brief Creates the OpenGL renderer.
     * @param info The device creation info.
     * @returns The renderer, with its context not yet initialized.
     */
    [[nodiscard]] Scope<Renderer> CreateOpenGLRenderer(const DeviceCreationInfo &info);

} // namespace Vulkyrie
