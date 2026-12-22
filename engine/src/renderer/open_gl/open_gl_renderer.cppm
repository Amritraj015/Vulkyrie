export module vulkyrie.renderer.open_gl.open_gl_renderer;

import vulkyrie.renderer.renderer;
import vulkyrie.renderer.rhi.rhi_types;
import vulkyrie.types;

export namespace Vulkyrie {

    /** @brief Creates the OpenGL renderer.
     * @param info The device creation info.
     * @returns The renderer, with its context not yet initialized.
     */
    [[nodiscard]] Scope<Renderer> CreateOpenGLRenderer(const DeviceCreationInfo &info);

} // namespace Vulkyrie
