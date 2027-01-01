#include <catch2/catch_test_macros.hpp>

import std;
import vulkyrie;

using namespace Vulkyrie;

namespace {

    /** @brief Records when it is attached, suspended, detached and destroyed. */
    class RecordingLayer : public Layer {
    public:
        RecordingLayer(std::string name, std::vector<std::string> &calls)
            : mName(std::move(name))
            , mCalls(calls) {
        }

        ~RecordingLayer() override {
            mCalls.push_back(mName + " destroyed");
        }

        void OnAttached() override {
            mCalls.push_back(mName + " attached");
        }

        void OnDetached() override {
            mCalls.push_back(mName + " detached");
        }

    private:
        std::string mName;
        std::vector<std::string> &mCalls;
    };

    class Active final : public RecordingLayer {
        using RecordingLayer::RecordingLayer;
    };

    class Suspended final : public RecordingLayer {
        using RecordingLayer::RecordingLayer;
    };

    class Overlay final : public RecordingLayer {
        using RecordingLayer::RecordingLayer;
    };

    class Waiting final : public RecordingLayer {
        using RecordingLayer::RecordingLayer;
    };

    /** @brief Pushes another layer of the same type while it is attached. */
    class ChainedLayer final : public Layer {
    public:
        ChainedLayer(LayerStack &stack, u32 &attached)
            : mStack(stack)
            , mAttached(attached) {
        }

        void OnAttached() override {
            ++mAttached;
            mStack.QueuePushLayerOperation<ChainedLayer>(mStack, mAttached);
        }

    private:
        LayerStack &mStack;
        u32 &mAttached;
    };

    /** @brief Fills a stack with one active layer, one suspended layer, one overlay, and one layer that is still
     * waiting to be pushed.
     * @param stack The stack to fill.
     * @param calls The list that the layers write to. It is empty afterwards. */
    void fill(LayerStack &stack, std::vector<std::string> &calls) {
        stack.QueuePushLayerOperation<Active>("active", calls);
        stack.QueuePushLayerOperation<Suspended>("suspended", calls);
        stack.QueuePushOverlayOperation<Overlay>("overlay", calls);
        stack.QueueSuspendLayerOperation<Suspended>();
        stack.ProcessQueuedOperations();
        stack.QueuePushLayerOperation<Waiting>("waiting", calls);

        REQUIRE(calls == std::vector<std::string>{ "active attached", "suspended attached", "overlay attached" });
        calls.clear();
    }

    /** @brief Checks that every layer of `fill` is gone. All layers must be detached before the first one is destroyed.
     * The layer that was still waiting was never attached, so it must not be detached.
     * @param calls What the layers wrote. */
    void requireAllGone(const std::vector<std::string> &calls) {
        REQUIRE(calls.size() == 7);

        const std::set<std::string> detached(calls.begin(), calls.begin() + 3);
        const std::set<std::string> destroyed(calls.begin() + 3, calls.end());
        REQUIRE(detached == std::set<std::string>{ "active detached", "suspended detached", "overlay detached" });
        REQUIRE(destroyed == std::set<std::string>{ "active destroyed", "suspended destroyed", "overlay destroyed", "waiting destroyed" });
    }

} // namespace

TEST_CASE("LayerStack::Clear - detaches and destroys every layer once", "[application][layers]") {
    std::vector<std::string> calls;

    {
        LayerStack stack;
        fill(stack, calls);

        stack.Clear();
        requireAllGone(calls);
        REQUIRE(stack.begin() == stack.end());
        REQUIRE_FALSE(stack.HasLayer<Active>());
        REQUIRE_FALSE(stack.HasLayer<Suspended>());

        // The layer that was still waiting must not appear later.
        calls.clear();
        stack.ProcessQueuedOperations();
        REQUIRE(stack.begin() == stack.end());
    }

    // The destructor has nothing left to do.
    REQUIRE(calls.empty());
}

TEST_CASE("LayerStack::Clear - leaves a stack that works, with layers below overlays", "[application][layers]") {
    std::vector<std::string> calls;
    LayerStack stack;
    fill(stack, calls);
    stack.Clear();
    calls.clear();

    stack.QueuePushOverlayOperation<Overlay>("overlay", calls);
    stack.QueuePushLayerOperation<Active>("active", calls);
    stack.ProcessQueuedOperations();

    REQUIRE(calls == std::vector<std::string>{ "overlay attached", "active attached" });
    REQUIRE(std::ranges::distance(stack.begin(), stack.end()) == 2);
    REQUIRE(nullptr != dynamic_cast<const Active *>(stack.begin()->get()));
    REQUIRE(nullptr != dynamic_cast<const Overlay *>(std::next(stack.begin())->get()));
}

TEST_CASE("LayerStack - its destructor detaches and destroys every layer", "[application][layers]") {
    std::vector<std::string> calls;

    {
        LayerStack stack;
        fill(stack, calls);
    }

    requireAllGone(calls);
}

TEST_CASE("LayerStack::ProcessQueuedOperations - also does what the layers queue meanwhile, up to the limit", "[application][layers]") {
    LayerStack stack;
    u32 attached = 0;

    stack.QueuePushLayerOperation<ChainedLayer>(stack, attached);
    stack.ProcessQueuedOperations();

    REQUIRE(attached == LayerStack::kMaxLayerOperations);
    REQUIRE(std::ranges::distance(stack.begin(), stack.end()) == LayerStack::kMaxLayers);

    // There must be nothing left for the next frame.
    stack.ProcessQueuedOperations();
    REQUIRE(attached == LayerStack::kMaxLayerOperations);
}

TEST_CASE("LayerStack - refuses one operation and one layer more than the limits", "[application][layers]") {
    std::vector<std::string> calls;
    LayerStack stack;

    for (u32 i = 0; i <= LayerStack::kMaxLayerOperations; ++i) {
        stack.QueuePushLayerOperation<Active>("active", calls);
    }

    stack.ProcessQueuedOperations();
    REQUIRE(calls == std::vector<std::string>(LayerStack::kMaxLayers, "active attached"));
    calls.clear();

    stack.QueuePushLayerOperation<Active>("extra layer", calls);
    stack.QueuePushOverlayOperation<Overlay>("extra overlay", calls);
    stack.ProcessQueuedOperations();

    std::ranges::sort(calls);
    REQUIRE(calls == std::vector<std::string>{ "extra layer destroyed", "extra overlay destroyed" });
    REQUIRE(std::ranges::distance(stack.begin(), stack.end()) == LayerStack::kMaxLayers);
}

TEST_CASE("LayerStack::HasLayer - finds active and suspended layers, but no overlay and none that waits", "[application][layers]") {
    std::vector<std::string> calls;
    LayerStack stack;
    fill(stack, calls);

    REQUIRE(stack.HasLayer<Active>());
    REQUIRE(stack.HasLayer<Suspended>());
    REQUIRE_FALSE(stack.HasLayer<Overlay>());
    REQUIRE_FALSE(stack.HasLayer<Waiting>());

    stack.ProcessQueuedOperations();
    REQUIRE(stack.HasLayer<Waiting>());
}
