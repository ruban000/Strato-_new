// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <string>
#include <cstdint>
#include <chrono>
#include <vulkan/vulkan.h>

namespace skyline::gpu::diagnostics {
    // Strato uses one Vulkan device per emulation process.
    PFN_vkGetInstanceProcAddr Install(PFN_vkGetInstanceProcAddr original, const std::string &reportPath);
    enum class Command : unsigned { Draw, Indexed, RenderPass, Barrier, Submit, Present, FormatAlias, MutableFormatAlias, ViewCacheHit, ViewCacheMiss, UploadBarrier, SkippedUploadBarrier, CombinedClear, FormatListImage, Count };
    void RecordCommand(Command command, uint64_t count = 1);
    void RecordCopyStages(double destinationSubmit, double sourceSubmit, double backing, double destinationFence,
                          double semaphoreWait, double scheduler, double finish);
    enum class Stage : unsigned { Allocate, Record, QueueLock, QueueSubmit, Notify, WaiterQueue, RecordSlot, PipelineFuture, PipelineCompile, PipelineMiss, ViewCreate, GpuCopy, GpuRender, PresentQueueAge, PresentEnqueue, PipelineQueue, Count };
    void RecordStage(Stage stage, uint64_t nanoseconds);
    class ScopedStage {
        Stage stage;
        std::chrono::steady_clock::time_point start{std::chrono::steady_clock::now()};
      public:
        explicit ScopedStage(Stage value) : stage{value} {}
        ~ScopedStage() { RecordStage(stage, static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count())); }
        ScopedStage(const ScopedStage&) = delete;
    };
    struct PassProfile {
        uint32_t width{}, height{}, attachments{}, loads{}, clears{}, stores{};
        bool operator==(const PassProfile &) const = default;
    };
    void RecordPassTiming(uint32_t ordinal, PassProfile profile, uint64_t ns);
    void WriteDriverInfo(const VkPhysicalDeviceProperties &properties, VkDriverId driverId, const char *driverName);
    void RecordRenderArea(uint32_t width, uint32_t height);
    void WriteFrameSample(const char *frameSample, uint32_t frames);
}
