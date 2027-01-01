module;

#include <cstddef>

#include <volk.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

// Part of this module, so that it can use its private code.
module vulkyrie.vulkan.vulkan_renderer;

import std;
import tests.core.temporary_directory;
import tests.vulkan.function_override;
import tests.vulkan.gpu_test_support;
import vulkyrie.core.status_codes;
import vulkyrie.core.types;
import vulkyrie.core.utilities;
import vulkyrie.rhi.device_creation_info;
import vulkyrie.rhi.pipeline_types;
import vulkyrie.rhi.shader_types;

using namespace Vulkyrie;
using Vulkyrie::Tests::FunctionOverride;
using Vulkyrie::Tests::kShaderCode;
using Vulkyrie::Tests::MakeTestDeviceInfo;
using Vulkyrie::Tests::SkipWithoutGpu;
using Vulkyrie::Tests::TemporaryDirectory;

// The Vulkan specification requires this size for the header in the file.
static_assert(sizeof(VkPipelineCacheHeaderVersionOne) == 32);

namespace {

    constexpr std::string_view kFileName = "pipeline_cache.bin";

    using Bytes = std::vector<std::byte>;
    using Names = std::vector<std::string>;

    /** @brief Returns the identity of a GPU from a vendor that the engine has no name for. */
    [[nodiscard]] VulkanDeviceIdentity testIdentity() {
        VulkanDeviceIdentity identity{};
        identity.RawVendorID = 0x10005;
        identity.DeviceID = 0x73BF;
        std::ranges::iota(identity.PipelineCacheUUID, u8{ 1 });

        return identity;
    }

    /** @brief Returns the header of a file that was saved with `testIdentity`. */
    [[nodiscard]] VkPipelineCacheHeaderVersionOne testHeader() {
        const VulkanDeviceIdentity identity = testIdentity();

        VkPipelineCacheHeaderVersionOne header{};
        header.headerSize = sizeof(header);
        header.headerVersion = VK_PIPELINE_CACHE_HEADER_VERSION_ONE;
        header.vendorID = identity.RawVendorID;
        header.deviceID = identity.DeviceID;
        std::ranges::copy(identity.PipelineCacheUUID, header.pipelineCacheUUID);

        return header;
    }

    [[nodiscard]] Bytes bytesOf(const VkPipelineCacheHeaderVersionOne &header) {
        const auto bytes = std::as_bytes(std::span{ &header, 1 });

        return { bytes.begin(), bytes.end() };
    }

    /** @brief Initializes Vulkan without a window. Skips the test on a machine that can't do that.
     * @param cacheDirectory The cache folder. If it is empty, there is none. */
    [[nodiscard]] Scope<VulkanContext> start(const std::filesystem::path &cacheDirectory) {
        DeviceCreationInfo info = MakeTestDeviceInfo();
        info.Headless = true;
        info.ValidationSettings.Enabled = true;
        info.Directories.Cache = cacheDirectory;

        Scope<VulkanContext> context = CreateScope<VulkanContext>(info);
        const StatusCode status = context->Initialize();
        SkipWithoutGpu(status);
        REQUIRE(StatusCode::Successful == status);

        return context;
    }

    /** @brief Shuts Vulkan down, which saves the cache. */
    void stop(Scope<VulkanContext> &context) {
        CHECK(context->ValidationErrorCount() == 0);
        context.reset();
    }

    /** @brief Builds a pipeline, so that the cache contains something to save. */
    void buildPipeline(VulkanContext &context) {
        const std::expected<VulkanShaderModule, StatusCode> shaderModule = context.CreateShaderModule(
            "TestShaderModule", ShaderBlob{ .Bytes = std::as_bytes(std::span{ kShaderCode }), .Stage = ShaderStage::Compute, .EntryPoint = "computeMain" });
        REQUIRE(shaderModule.has_value());

        const ComputePipelineDescriptor descriptor{
            .ComputeShader = ShaderKey{ .SourceHash = 1, .ShaderStage = ShaderStage::Compute, .ShaderTarget = ShaderTarget::SpirV },
        };
        const std::expected<VulkanPipeline, StatusCode> pipeline = context.CreateComputePipeline("TestPipeline", descriptor, *shaderModule);
        context.DestroyShaderModule(*shaderModule);
        REQUIRE(pipeline.has_value());

        context.DestroyPipeline(*pipeline);
    }

    /** @brief Skips the test with the software driver of Mesa. That driver never saves a pipeline and only returns the
     * header of the file. This checks the id of the driver and not whether the cache has grown. Otherwise, the test
     * would also be skipped if the engine built its pipelines without the cache. */
    void skipIfDriverSavesNoPipelines(const VulkanContext &context) {
        if (VK_DRIVER_ID_MESA_LLVMPIPE == context.GetVulkanDeviceCapabilities().Identity.DriverID) SKIP("The software driver saves no pipelines.");
    }

    /** @brief Returns how many bytes the driver would save at the moment. */
    [[nodiscard]] usize cacheSize(const VulkanContext &context) {
        usize size = 0;
        REQUIRE(VK_SUCCESS == vkGetPipelineCacheData(context.Device(), context.PipelineCache(), &size, nullptr));

        return size;
    }

    /** @brief Returns the contents of the saved file. */
    [[nodiscard]] Bytes savedFile(const std::filesystem::path &directory) {
        std::optional<Bytes> bytes = ReadBytesFromFile(directory / kFileName);
        REQUIRE(bytes.has_value());

        return std::move(*bytes);
    }

    /** @brief Returns the sorted names of all files and folders that are directly in a folder. */
    [[nodiscard]] Names namesIn(const std::filesystem::path &directory) {
        Names names;

        for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(directory)) {
            names.push_back(entry.path().filename().string());
        }

        std::ranges::sort(names);

        return names;
    }

    /** @brief Acts like a driver that can't return the data of the cache. */
    struct FailingRead final {
        static inline VkResult sSizeResult{ VK_SUCCESS };
        static inline VkResult sDataResult{ VK_SUCCESS };
    };

    VKAPI_ATTR VkResult VKAPI_CALL failingGetPipelineCacheData(VkDevice, VkPipelineCache, usize *size, void *data) {
        if (nullptr != data) return FailingRead::sDataResult;

        *size = 64;

        return FailingRead::sSizeResult;
    }

    /** @brief The pipeline caches that were destroyed. */
    struct DestroyedCaches final {
        static inline std::vector<VkPipelineCache> sHandles{};
        static inline PFN_vkDestroyPipelineCache sDestroyPipelineCache{ nullptr };
    };

    VKAPI_ATTR void VKAPI_CALL recordingDestroyPipelineCache(VkDevice device, VkPipelineCache cache, const VkAllocationCallbacks *allocator) {
        DestroyedCaches::sHandles.push_back(cache);
        DestroyedCaches::sDestroyPipelineCache(device, cache, allocator);
    }

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// PipelineCacheValid
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("PipelineCacheValid - accepts a file that this GPU saved", "[vulkan][pipelinecachefile]") {
    Bytes file = bytesOf(testHeader());
    CHECK(PipelineCacheValid(file, testIdentity()));

    file.resize(file.size() + 1000, std::byte{ 0xAB });
    CHECK(PipelineCacheValid(file, testIdentity()));
}

TEST_CASE("PipelineCacheValid - rejects a header with one wrong field", "[vulkan][pipelinecachefile]") {
    using Header = VkPipelineCacheHeaderVersionOne;

    struct HeaderCase final {
        const char *Name;
        void (*Change)(Header &);
    };

    constexpr std::array kCases{
        HeaderCase{ "a smaller header", [](Header &header) { header.headerSize -= 1; } },
        HeaderCase{ "a bigger header", [](Header &header) { header.headerSize += 1; } },
        HeaderCase{ "no version", [](Header &header) { header.headerVersion = static_cast<VkPipelineCacheHeaderVersion>(0); } },
        HeaderCase{ "another version", [](Header &header) { header.headerVersion = static_cast<VkPipelineCacheHeaderVersion>(2); } },
        // The engine has no name for this vendor either.
        HeaderCase{ "another vendor", [](Header &header) { header.vendorID = 0x10006; } },
        HeaderCase{ "another GPU", [](Header &header) { header.deviceID ^= 1; } },
        HeaderCase{ "another driver, by its first byte", [](Header &header) { header.pipelineCacheUUID[0] ^= 1; } },
        HeaderCase{ "another driver, by its last byte", [](Header &header) { header.pipelineCacheUUID[VK_UUID_SIZE - 1] ^= 1; } },
    };

    for (const HeaderCase &headerCase : kCases) {
        CAPTURE(headerCase.Name);

        VkPipelineCacheHeaderVersionOne header = testHeader();
        headerCase.Change(header);

        Bytes file = bytesOf(header);
        file.resize(file.size() + 1000);

        CHECK_FALSE(PipelineCacheValid(file, testIdentity()));
    }
}

TEST_CASE("PipelineCacheValid - rejects a file shorter than its header", "[vulkan][pipelinecachefile]") {
    const usize size = GENERATE(0, 1, 16, 31);

    Bytes file = bytesOf(testHeader());
    file.resize(size);

    REQUIRE_FALSE(PipelineCacheValid(file, testIdentity()));
}

// ---------------------------------------------------------------------------------------------------------------------
// Saving and loading
// ---------------------------------------------------------------------------------------------------------------------

TEST_CASE("VulkanContext - builds pipelines without a cache if it has no cache folder", "[gpu][vulkan][pipelinecachefile]") {
    Scope<VulkanContext> context = start({});

    REQUIRE(VK_NULL_HANDLE == context->PipelineCache());
    buildPipeline(*context);

    stop(context);
}

TEST_CASE("VulkanContext - the first start creates the cache folder and saves a file for this GPU", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;
    const std::filesystem::path cacheDirectory = directory.Path() / "vulkyrie" / "Test App";

    Scope<VulkanContext> context = start(cacheDirectory);
    const VulkanDeviceIdentity identity = context->GetVulkanDeviceCapabilities().Identity;

    REQUIRE(VK_NULL_HANDLE != context->PipelineCache());
    buildPipeline(*context);
    stop(context);

    // The temporary file must be gone too.
    REQUIRE(namesIn(cacheDirectory) == Names{ std::string{ kFileName } });
    REQUIRE(PipelineCacheValid(savedFile(cacheDirectory), identity));
}

TEST_CASE("VulkanContext - the second start loads the first one's pipelines", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;

    Scope<VulkanContext> first = start(directory.Path());
    skipIfDriverSavesNoPipelines(*first);
    const usize sizeAtStart = cacheSize(*first);
    buildPipeline(*first);
    stop(first);

    const usize savedSize = savedFile(directory.Path()).size();
    REQUIRE(savedSize > sizeAtStart);

    // This start doesn't build the pipeline, so it can only be in the cache because of the file.
    Scope<VulkanContext> second = start(directory.Path());
    CHECK(cacheSize(*second) == savedSize);
    stop(second);
}

TEST_CASE("VulkanContext - writes the cache file only when the cache has changed", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;
    const std::filesystem::path file = directory.Path() / kFileName;

    Scope<VulkanContext> first = start(directory.Path());
    stop(first);

    // Set an old time. If the file is written again, its time changes.
    const std::filesystem::file_time_type longAgo = std::filesystem::last_write_time(file) - std::chrono::hours{ 24 };
    std::filesystem::last_write_time(file, longAgo);
    const usize firstSize = savedFile(directory.Path()).size();

    Scope<VulkanContext> unchanged = start(directory.Path());
    stop(unchanged);
    REQUIRE(std::filesystem::last_write_time(file) == longAgo);

    Scope<VulkanContext> changed = start(directory.Path());
    skipIfDriverSavesNoPipelines(*changed);
    buildPipeline(*changed);
    stop(changed);
    REQUIRE(std::filesystem::last_write_time(file) != longAgo);
    REQUIRE(savedFile(directory.Path()).size() > firstSize);
}

TEST_CASE("VulkanContext - starts empty from a file it can't use, and replaces it", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;

    Scope<VulkanContext> first = start(directory.Path());
    const VulkanDeviceIdentity identity = first->GetVulkanDeviceCapabilities().Identity;
    const usize sizeAtStart = cacheSize(*first);
    buildPipeline(*first);
    stop(first);

    Bytes file = savedFile(directory.Path());

    SECTION("empty") {
        file.clear();
    }

    SECTION("cut off inside its header") {
        file.resize(sizeof(VkPipelineCacheHeaderVersionOne) - 1);
    }

    SECTION("not a cache") {
        std::ranges::fill(file, std::byte{ 0x20 });
    }

    SECTION("from another driver") {
        file[offsetof(VkPipelineCacheHeaderVersionOne, pipelineCacheUUID)] ^= std::byte{ 1 };
    }

    directory.Write(kFileName, file);

    Scope<VulkanContext> second = start(directory.Path());
    REQUIRE(VK_NULL_HANDLE != second->PipelineCache());
    CHECK(cacheSize(*second) == sizeAtStart);
    stop(second);

    CHECK(namesIn(directory.Path()) == Names{ std::string{ kFileName } });
    CHECK(PipelineCacheValid(savedFile(directory.Path()), identity));
}

TEST_CASE("VulkanContext - shuts down normally if the cache folder can't be created", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;
    directory.Write("file", {});

    // The path contains a file where a folder is needed, so the cache folder can't be created.
    Scope<VulkanContext> context = start(directory.Path() / "file" / "cache");
    REQUIRE(VK_NULL_HANDLE != context->PipelineCache());
    buildPipeline(*context);
    stop(context);

    REQUIRE(namesIn(directory.Path()) == Names{ "file" });
}

TEST_CASE("VulkanContext - deletes its temporary file if it can't replace the cache file", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;
    Scope<VulkanContext> context = start(directory.Path());

    // There is a folder with the name of the cache file, so the file can't be written.
    std::filesystem::create_directory(directory.Path() / kFileName);
    stop(context);

    REQUIRE(namesIn(directory.Path()) == Names{ std::string{ kFileName } });
    REQUIRE(std::filesystem::is_directory(directory.Path() / kFileName));
}

TEST_CASE("VulkanContext - saves nothing if the driver can't return the whole cache", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;
    Scope<VulkanContext> context = start(directory.Path());

    FailingRead::sSizeResult = VK_SUCCESS;
    FailingRead::sDataResult = VK_SUCCESS;

    SECTION("it can't say how big the cache is") {
        FailingRead::sSizeResult = VK_ERROR_OUT_OF_HOST_MEMORY;
    }

    SECTION("it can't copy the cache") {
        FailingRead::sDataResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }

    SECTION("it copies only part of the cache") {
        FailingRead::sDataResult = VK_INCOMPLETE;
    }

    {
        const FunctionOverride getPipelineCacheData(vkGetPipelineCacheData, &failingGetPipelineCacheData);
        stop(context);
    }

    REQUIRE(namesIn(directory.Path()).empty());
}

TEST_CASE("VulkanContext - destroys its pipeline cache once", "[gpu][vulkan][pipelinecachefile]") {
    const TemporaryDirectory directory;
    Scope<VulkanContext> context = start(directory.Path());
    const VkPipelineCache cache = context->PipelineCache();
    REQUIRE(VK_NULL_HANDLE != cache);

    DestroyedCaches::sHandles.clear();
    DestroyedCaches::sDestroyPipelineCache = vkDestroyPipelineCache;

    {
        const FunctionOverride destroyPipelineCache(vkDestroyPipelineCache, &recordingDestroyPipelineCache);
        stop(context);
    }

    REQUIRE(DestroyedCaches::sHandles.size() == 1);
    REQUIRE((DestroyedCaches::sHandles.front() == cache));
}
