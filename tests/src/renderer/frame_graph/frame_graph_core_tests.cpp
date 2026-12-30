module;

#include <catch2/catch_test_macros.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.renderer.frame_graph.frame_graph;

import std;
import vulkyrie.core.types;
import vulkyrie.renderer.frame_graph.frame_graph_types;
import vulkyrie.rhi.memory_types;

using namespace Vulkyrie;

namespace {

    /** @brief The handles of one small graph. */
    struct Handles {
        FrameGraphUntypedHandle Imported;
        FrameGraphUntypedHandle Created;
        FrameGraphUntypedHandle Read;
        FrameGraphUntypedHandle Written;

        [[nodiscard]] std::array<FrameGraphUntypedHandle, 4> All() const {
            return { Imported, Created, Read, Written };
        }
    };

    /** @brief Declares an import and three passes: one creates a resource, one reads it and one writes it. */
    [[nodiscard]] Handles DeclareSmallGraph(detail::FrameGraphCore &core) {
        Handles handles;
        handles.Imported = core.DeclareResource(false, "Imported", FrameGraphPassID{}, {}).Handle;

        PassNode &creator = core.CreatePassNode("Creator");
        handles.Created = core.DeclareResource(true, "Created", creator.GetPassID(), {}).Handle;
        core.RegisterCreate(creator, handles.Created.ID);
        (void)core.RegisterWrite(creator, handles.Created.ID, {});

        handles.Read = core.ReadImpl(core.CreatePassNode("Reader"), handles.Created, {});
        handles.Written = core.WriteImpl(core.CreatePassNode("Writer"), handles.Read, {});

        return handles;
    }

} // namespace

TEST_CASE("FrameGraphCore - A handle carries the number of the pass that declared it", "[framegraph]") {
    detail::FrameGraphCore core{ FrameGraphConfig{} };
    const Handles handles = DeclareSmallGraph(core);

    REQUIRE(core.GetPassNumber(0) == handles.Created.DeclaredBy);
    REQUIRE(core.GetPassNumber(1) == handles.Read.DeclaredBy);
    REQUIRE(core.GetPassNumber(2) == handles.Written.DeclaredBy);

    // No pass declared the import, so no pass may use this handle.
    REQUIRE(handles.Imported.DeclaredBy < core.GetPassNumber(0));
    REQUIRE(0 != handles.Imported.DeclaredBy);

    REQUIRE(handles.Created.ID == handles.Read.ID);
    REQUIRE(handles.Created.ID != handles.Written.ID);
    REQUIRE(core.GetEntryID(handles.Created.ID) == core.GetEntryID(handles.Written.ID));

    REQUIRE("Imported" == core.GetEntryName(core.GetEntryID(handles.Imported.ID)).View());
    REQUIRE("Created" == core.GetEntryName(core.GetEntryID(handles.Written.ID)).View());
    REQUIRE_FALSE(core.IsInvalid());
}

TEST_CASE("FrameGraphCore - A handle belongs to the frame that declared it", "[framegraph]") {
    detail::FrameGraphCore core{ FrameGraphConfig{} };
    std::vector<FrameGraphUntypedHandle> oldHandles;

    REQUIRE_FALSE(core.IsFromThisFrame({}));

    // The same graph every frame, so the ids repeat and only the numbers differ.
    for (u32 frame = 0; frame < 4; ++frame) {
        CAPTURE(frame);
        const Handles handles = DeclareSmallGraph(core);

        for (const FrameGraphUntypedHandle handle : handles.All()) {
            REQUIRE(core.IsFromThisFrame(handle));
        }

        for (const FrameGraphUntypedHandle handle : oldHandles) {
            REQUIRE_FALSE(core.IsFromThisFrame(handle));
        }

        REQUIRE_FALSE(core.IsFromThisFrame({}));

        oldHandles.append_range(handles.All());
        core.Reset();

        for (const FrameGraphUntypedHandle handle : oldHandles) {
            REQUIRE_FALSE(core.IsFromThisFrame(handle));
        }
    }
}

TEST_CASE("FrameGraphCore - A handle from a larger graph can't reach past the resources", "[framegraph]") {
    detail::FrameGraphCore larger{ FrameGraphConfig{} };
    (void)DeclareSmallGraph(larger);
    const FrameGraphUntypedHandle handle = larger.DeclareResource(false, "Another", FrameGraphPassID{}, {}).Handle;

    detail::FrameGraphCore core{ FrameGraphConfig{} };
    const Handles handles = DeclareSmallGraph(core);

    // Both graphs count from the same number, so only the id tells them apart.
    REQUIRE(handles.Imported.DeclaredBy == handle.DeclaredBy);
    REQUIRE(larger.IsFromThisFrame(handle));
    REQUIRE_FALSE(core.IsFromThisFrame(handle));
}
