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

    /** @brief The handles of a small graph. */
    struct Handles {
        FrameGraphUntypedHandle Imported;
        FrameGraphUntypedHandle Created;
        FrameGraphUntypedHandle Read;
        FrameGraphUntypedHandle Written;

        [[nodiscard]] std::array<FrameGraphUntypedHandle, 4> All() const {
            return { Imported, Created, Read, Written };
        }
    };

    /** @brief Declares an import and three passes. One pass creates a resource, one reads it, and one writes it. */
    [[nodiscard]] Handles DeclareSmallGraph(detail::FrameGraphCore &core) {
        Handles handles;
        handles.Imported = core.DeclareImport("Imported", {}).Handle;

        PassNode &creator = core.CreatePassNode("Creator");
        handles.Created = core.DeclareTransient("Created", creator.GetPassID(), {}).Handle;
        core.RegisterCreate(creator, handles.Created.ID);
        (void)core.RegisterWrite(creator, handles.Created.ID, {});

        handles.Read = core.ReadImpl(core.CreatePassNode("Reader"), handles.Created, {});
        handles.Written = core.WriteImpl(core.CreatePassNode("Writer"), handles.Read, {});

        return handles;
    }

    /** @brief One version of a resource in a random graph, and the passes that use it. */
    struct ModelVersion {
        /** @brief The pass that wrote this version. It is empty for an import that no pass has written yet. */
        std::optional<u32> Writer;
        std::vector<u32> Readers;

        /** @brief The pass that wrote the next version. It is empty for the newest version. */
        std::optional<u32> Overwriter;
    };

    /** @brief A resource in a random graph. It contains the handle of its newest version and the index of that version
     * in the model. */
    struct ModelResource {
        FrameGraphUntypedHandle Handle;
        usize Version{ 0 };
    };

    /** @brief Fills an empty graph with random passes that create, read and write random resources.
     * @param core The graph to fill.
     * @param random The source of the random numbers.
     * @returns Every version of every resource. This model is stored independently of the graph, so that the graph can
     * be compared with it. */
    [[nodiscard]] std::vector<ModelVersion> DeclareRandomGraph(detail::FrameGraphCore &core, std::mt19937 &random) {
        const auto below = [&random](usize count) { return static_cast<usize>(random() % count); };

        std::vector<ModelVersion> versions;
        std::vector<ModelResource> resources;

        const usize passCount = 1 + below(40);

        for (u32 pass = 0; pass < passCount; ++pass) {
            if (0 == below(6)) {
                resources.push_back({ .Handle = core.DeclareImport("Import", {}).Handle, .Version = versions.size() });
                versions.emplace_back();
            }

            PassNode &node = core.CreatePassNode("Pass");
            const usize usableCount = resources.size();

            // A pass can't read what it creates, so only use resources that existed before this pass.
            for (usize i = usableCount > 0 ? below(4) : 0; i > 0; --i) {
                ModelResource &resource = resources[below(usableCount)];

                (void)core.ReadImpl(node, resource.Handle, {});
                versions[resource.Version].Readers.push_back(pass);
            }

            for (usize i = usableCount > 0 ? below(3) : 0; i > 0; --i) {
                ModelResource &resource = resources[below(usableCount)];

                resource.Handle = core.WriteImpl(node, resource.Handle, {});
                versions[resource.Version].Overwriter = pass;
                resource.Version = versions.size();
                versions.push_back({ .Writer = pass, .Readers = {}, .Overwriter = {} });
            }

            for (usize i = below(3); i > 0; --i) {
                const FrameGraphUntypedHandle created = core.DeclareTransient("Transient", node.GetPassID(), {}).Handle;

                core.RegisterCreate(node, created.ID);
                (void)core.RegisterWrite(node, created.ID, {});

                resources.push_back({ .Handle = created, .Version = versions.size() });
                versions.push_back({ .Writer = pass, .Readers = {}, .Overwriter = {} });
            }

            if (0 == below(8)) {
                node.MarkSideEffect();
            }
        }

        return versions;
    }

} // namespace

TEST_CASE("FrameGraphCore - Passes run in the order they were added, and every dependency holds", "[framegraph][order]") {
    detail::FrameGraphCore core{ FrameGraphConfig{} };
    std::mt19937 random{ 20261231 };

    u32 survivorCount = 0;
    u32 culledCount = 0;
    u32 dependencyCount = 0;

    for (u32 graph = 0; graph < 5000; ++graph) {
        CAPTURE(graph);

        core.Reset();
        const std::vector<ModelVersion> versions = DeclareRandomGraph(core, random);
        core.Compile();

        const std::span<const u32> order = core.GetExecutionOrder();
        std::vector<std::optional<u32>> positions(core.GetPassCount());

        for (u32 position = 0; position < order.size(); ++position) {
            positions[order[position]] = position;
        }

        REQUIRE_FALSE(core.IsInvalid());
        REQUIRE(std::ranges::adjacent_find(order, std::greater_equal{}) == order.end());

        for (u32 pass = 0; pass < positions.size(); ++pass) {
            REQUIRE(positions[pass].has_value() == core.GetPassNode(FrameGraphPassID{ pass }).ShouldExecute());
            ++(positions[pass].has_value() ? survivorCount : culledCount);
        }

        REQUIRE(core.GetStatistics().PassesDeclared == positions.size());
        REQUIRE(core.GetStatistics().PassesCulled == std::ranges::count_if(positions, [](const auto &position) { return !position.has_value(); }));

        for (const ModelVersion &version : versions) {
            for (const u32 reader : version.Readers) {
                if (!positions[reader].has_value()) {
                    continue;
                }

                // The writer of everything that a pass reads must not be culled, and must run before that pass. A pass
                // may also read what it has written itself.
                if (version.Writer.has_value() && version.Writer != reader) {
                    REQUIRE(positions[*version.Writer].has_value());
                    REQUIRE(*positions[*version.Writer] < *positions[reader]);
                    ++dependencyCount;
                }

                // No other pass may overwrite the contents before this pass has read them.
                if (version.Overwriter.has_value() && version.Overwriter != reader && positions[*version.Overwriter].has_value()) {
                    REQUIRE(*positions[reader] < *positions[*version.Overwriter]);
                    ++dependencyCount;
                }
            }

            // Two passes that write the same resource must keep their order.
            if (version.Writer.has_value() && version.Overwriter.has_value() && version.Writer != version.Overwriter &&
                positions[*version.Overwriter].has_value()) {
                REQUIRE(positions[*version.Writer].has_value());
                REQUIRE(*positions[*version.Writer] < *positions[*version.Overwriter]);
                ++dependencyCount;
            }
        }
    }

    // Make sure that the random graphs contained enough of each case. Otherwise, this test wouldn't prove anything.
    REQUIRE(survivorCount > 10'000);
    REQUIRE(culledCount > 10'000);
    REQUIRE(dependencyCount > 10'000);
}

TEST_CASE("FrameGraphCore - A handle carries the number of the pass that declared it", "[framegraph]") {
    detail::FrameGraphCore core{ FrameGraphConfig{} };
    const Handles handles = DeclareSmallGraph(core);

    REQUIRE(core.GetPassNumber(0) == handles.Created.DeclaredBy);
    REQUIRE(core.GetPassNumber(1) == handles.Read.DeclaredBy);
    REQUIRE(core.GetPassNumber(2) == handles.Written.DeclaredBy);

    // No pass declared the import, so the number in its handle must not belong to a pass.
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

    // The graph is the same in every frame. The ids are therefore the same too, and only the numbers differ.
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
    const FrameGraphUntypedHandle handle = larger.DeclareImport("Another", {}).Handle;

    detail::FrameGraphCore core{ FrameGraphConfig{} };
    const Handles handles = DeclareSmallGraph(core);

    // Both graphs start counting at the same number, so only the id shows which of them a handle belongs to.
    REQUIRE(handles.Imported.DeclaredBy == handle.DeclaredBy);
    REQUIRE(larger.IsFromThisFrame(handle));
    REQUIRE_FALSE(core.IsFromThisFrame(handle));
}
