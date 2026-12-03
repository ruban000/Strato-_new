// SPDX-License-Identifier: MPL-2.0
#include "vulkan_wrapper.h"
#include <atomic>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>
#include <mutex>
#include <vector>

namespace skyline::gpu::diagnostics {
    void MaybeWritePeriodicSample();

    namespace {
        using Counter = std::atomic<uint64_t>;
        using Clock = std::chrono::steady_clock;
        PFN_vkGetInstanceProcAddr realGipa{};
        std::atomic<PFN_vkGetDeviceProcAddr> realGdpa{};
        std::string reportFile;
        Counter draws{}, indexed{}, dispatches{}, barriers{}, imageBarriers{}, bufferBarriers{},
            passes{}, copies{}, blits{}, submissions{}, presents{}, submitNs{}, presentNs{},
            graphicsPipelines{}, computePipelines{}, pipelineNs{}, allocations{}, allocatedBytes{};
        std::array<Counter, static_cast<unsigned>(Command::Count)> direct{};
        struct CopyStages {
            unsigned count{};
            double dstSubmit{}, srcSubmit{}, backing{}, dstFence{}, sema{}, scheduler{}, finish{};
        };
        thread_local CopyStages copyStages;
        struct StageStats { Counter count{}, ns{}, maxNs{}; };
        std::array<StageStats, static_cast<unsigned>(Stage::Count)> stageStats{};
        struct PassStats {
            uint32_t ordinal{};
            PassProfile profile{};
            uint64_t count{}, totalNs{}, maxNs{};
        };
        std::mutex passMutex;
        std::vector<PassStats> passStats;
        uint64_t droppedPassSamples{};
        Counter maxRenderExtent{}, renderPixels{};
        std::atomic_flag sampleLock = ATOMIC_FLAG_INIT;
        std::atomic<uint64_t> lastPeriodicSampleNs{};
        uint64_t Take(Counter &counter) { return counter.exchange(0, std::memory_order_relaxed); }
        void Add(Counter &counter, uint64_t n = 1) {
            counter.fetch_add(n, std::memory_order_relaxed);
            // Dispatch hooks and direct counters must also wake the sampler.
            // Otherwise a game that never reaches RecordStage/RecordCommand
            // can leave the report with only its driver header.
            MaybeWritePeriodicSample();
        }
        uint64_t Elapsed(Clock::time_point start) {
            return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
        }

#define VOID_HOOK(name, params, args, body) \
        std::atomic<PFN_##name> real_##name{}; \
        VKAPI_ATTR void VKAPI_CALL Hook_##name params { body; real_##name.load(std::memory_order_relaxed) args; }

        VOID_HOOK(vkCmdDraw, (VkCommandBuffer c, uint32_t v, uint32_t i, uint32_t fv, uint32_t fi),
            (c,v,i,fv,fi), Add(draws))
        VOID_HOOK(vkCmdDrawIndexed, (VkCommandBuffer c, uint32_t n, uint32_t i, uint32_t f, int32_t v, uint32_t fi),
            (c,n,i,f,v,fi), Add(indexed))
        VOID_HOOK(vkCmdDrawIndirect, (VkCommandBuffer c, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t stride),
            (c,b,o,n,stride), Add(draws,n))
        VOID_HOOK(vkCmdDrawIndexedIndirect, (VkCommandBuffer c, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t stride),
            (c,b,o,n,stride), Add(indexed,n))
        VOID_HOOK(vkCmdDispatch, (VkCommandBuffer c, uint32_t x, uint32_t y, uint32_t z),
            (c,x,y,z), Add(dispatches))
        VOID_HOOK(vkCmdDispatchIndirect, (VkCommandBuffer c, VkBuffer b, VkDeviceSize o),
            (c,b,o), Add(dispatches))
        VOID_HOOK(vkCmdBeginRenderPass, (VkCommandBuffer c, const VkRenderPassBeginInfo *p, VkSubpassContents s),
            (c,p,s), Add(passes))
        VOID_HOOK(vkCmdPipelineBarrier, (VkCommandBuffer c, VkPipelineStageFlags src, VkPipelineStageFlags dst,
            VkDependencyFlags f, uint32_t mc, const VkMemoryBarrier *m, uint32_t bc, const VkBufferMemoryBarrier *b,
            uint32_t ic, const VkImageMemoryBarrier *i),
            (c,src,dst,f,mc,m,bc,b,ic,i), Add(barriers); Add(imageBarriers,ic); Add(bufferBarriers,bc))
        VOID_HOOK(vkCmdCopyImage, (VkCommandBuffer c, VkImage a, VkImageLayout al, VkImage b, VkImageLayout bl,
            uint32_t n, const VkImageCopy *r), (c,a,al,b,bl,n,r), Add(copies))
        VOID_HOOK(vkCmdBlitImage, (VkCommandBuffer c, VkImage a, VkImageLayout al, VkImage b, VkImageLayout bl,
            uint32_t n, const VkImageBlit *r, VkFilter f), (c,a,al,b,bl,n,r,f), Add(blits))
#undef VOID_HOOK

        std::atomic<PFN_vkQueueSubmit> real_vkQueueSubmit{};
        VKAPI_ATTR VkResult VKAPI_CALL Hook_vkQueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *i, VkFence f) {
            auto start = Clock::now();
            auto result = real_vkQueueSubmit.load(std::memory_order_relaxed)(q,n,i,f);
            Add(submissions,n); Add(submitNs,Elapsed(start)); return result;
        }
        std::atomic<PFN_vkQueuePresentKHR> real_vkQueuePresentKHR{};
        VKAPI_ATTR VkResult VKAPI_CALL Hook_vkQueuePresentKHR(VkQueue q, const VkPresentInfoKHR *i) {
            auto start = Clock::now();
            auto result = real_vkQueuePresentKHR.load(std::memory_order_relaxed)(q,i);
            Add(presents); Add(presentNs,Elapsed(start)); return result;
        }
        std::atomic<PFN_vkCreateGraphicsPipelines> real_vkCreateGraphicsPipelines{};
        VKAPI_ATTR VkResult VKAPI_CALL Hook_vkCreateGraphicsPipelines(VkDevice d, VkPipelineCache cache, uint32_t n,
            const VkGraphicsPipelineCreateInfo *i, const VkAllocationCallbacks *a, VkPipeline *p) {
            auto start = Clock::now();
            auto result = real_vkCreateGraphicsPipelines.load(std::memory_order_relaxed)(d,cache,n,i,a,p);
            Add(graphicsPipelines,n); Add(pipelineNs,Elapsed(start)); return result;
        }
        std::atomic<PFN_vkCreateComputePipelines> real_vkCreateComputePipelines{};
        VKAPI_ATTR VkResult VKAPI_CALL Hook_vkCreateComputePipelines(VkDevice d, VkPipelineCache cache, uint32_t n,
            const VkComputePipelineCreateInfo *i, const VkAllocationCallbacks *a, VkPipeline *p) {
            auto start = Clock::now();
            auto result = real_vkCreateComputePipelines.load(std::memory_order_relaxed)(d,cache,n,i,a,p);
            Add(computePipelines,n); Add(pipelineNs,Elapsed(start)); return result;
        }
        std::atomic<PFN_vkAllocateMemory> real_vkAllocateMemory{};
        VKAPI_ATTR VkResult VKAPI_CALL Hook_vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo *i,
            const VkAllocationCallbacks *a, VkDeviceMemory *m) {
            auto result = real_vkAllocateMemory.load(std::memory_order_relaxed)(d,i,a,m);
            if (result == VK_SUCCESS) { Add(allocations); Add(allocatedBytes,i->allocationSize); }
            return result;
        }

        PFN_vkVoidFunction Intercept(const char *name, PFN_vkVoidFunction original) {
            if (!original || !name) return original;
#define MATCH(fn) if (std::strcmp(name,#fn)==0) { real_##fn.store(reinterpret_cast<PFN_##fn>(original), std::memory_order_relaxed); return reinterpret_cast<PFN_vkVoidFunction>(&Hook_##fn); }
            MATCH(vkCmdDraw)
            MATCH(vkCmdDrawIndexed)
            MATCH(vkCmdDrawIndirect)
            MATCH(vkCmdDrawIndexedIndirect)
            MATCH(vkCmdDispatch)
            MATCH(vkCmdDispatchIndirect)
            MATCH(vkCmdBeginRenderPass)
            MATCH(vkCmdPipelineBarrier)
            MATCH(vkCmdCopyImage)
            MATCH(vkCmdBlitImage)
            MATCH(vkQueueSubmit)
            MATCH(vkQueuePresentKHR)
            MATCH(vkCreateGraphicsPipelines)
            MATCH(vkCreateComputePipelines)
            MATCH(vkAllocateMemory)
#undef MATCH
            return original;
        }
        VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char *name) {
            auto original = realGdpa.load(std::memory_order_relaxed)(device,name);
            return Intercept(name,original);
        }
        VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char *name) {
            auto original = realGipa(instance,name);
            if (!original || !name) return original;
            if (std::strcmp(name,"vkGetInstanceProcAddr")==0)
                return reinterpret_cast<PFN_vkVoidFunction>(&GetInstanceProcAddr);
            if (std::strcmp(name,"vkGetDeviceProcAddr")==0) {
                realGdpa.store(reinterpret_cast<PFN_vkGetDeviceProcAddr>(original),std::memory_order_relaxed);
                return reinterpret_cast<PFN_vkVoidFunction>(&GetDeviceProcAddr);
            }
            // Device commands are intercepted via GDPA, not GIPA, to avoid
            // mixing loader trampolines with device-specific function pointers.
            return original;
        }
    }

    PFN_vkGetInstanceProcAddr Install(PFN_vkGetInstanceProcAddr original, const std::string &reportPath) {
        if (!original) return original;
        realGipa = original;
        reportFile = reportPath;
        if (auto *f = std::fopen(reportFile.c_str(),"w")) {
            std::fputs("Strato Vulkan wrapper v8.2: direct core counters plus optional dispatch hooks; host timings, recorded commands and cumulative allocation traffic per sample; CPU counters are host timings; gpu_copy/gpu_render are device timestamp intervals on completed slots.\n",f);
            std::fclose(f);
        }
        return &GetInstanceProcAddr;
    }

    void WriteDriverInfo(const VkPhysicalDeviceProperties &properties, VkDriverId driverId, const char *driverName) {
        if (auto *f=std::fopen(reportFile.c_str(),"a")) {
            std::fprintf(f,"driver device=%s name=%s id=%u vendor=0x%x device_id=0x%x api=%u.%u.%u version=0x%x\n",
                properties.deviceName,driverName,static_cast<unsigned>(driverId),properties.vendorID,properties.deviceID,
                VK_VERSION_MAJOR(properties.apiVersion),VK_VERSION_MINOR(properties.apiVersion),VK_VERSION_PATCH(properties.apiVersion),
                properties.driverVersion);
            std::fclose(f);
        }
        // Always emit a baseline row after driver detection. Periodic samples
        // are otherwise event-triggered and a stalled GPU path can leave the
        // report with only its header and driver line.
        MaybeWritePeriodicSample();
    }

    void RecordPassTiming(uint32_t ordinal, PassProfile profile, uint64_t ns) {
        std::scoped_lock lock{passMutex};
        auto it = std::find_if(passStats.begin(), passStats.end(), [&](const PassStats &p) {
            return p.ordinal == ordinal && p.profile == profile;
        });
        if (it == passStats.end()) {
            if (passStats.size() >= 128) { ++droppedPassSamples; return; }
            passStats.push_back(PassStats{ordinal, profile, 1, ns, ns});
        } else {
            ++it->count;
            it->totalNs += ns;
            it->maxNs = std::max(it->maxNs, ns);
        }
    }

    void RecordStage(Stage stage, uint64_t nanoseconds) {
        auto &sample=stageStats[static_cast<unsigned>(stage)];
        Add(sample.ns,nanoseconds); Add(sample.count);
        auto previous = sample.maxNs.load(std::memory_order_relaxed);
        while (previous < nanoseconds && !sample.maxNs.compare_exchange_weak(previous, nanoseconds, std::memory_order_relaxed)) {}
        MaybeWritePeriodicSample();
    }

    void RecordCommand(Command command, uint64_t count) {
        Add(direct[static_cast<unsigned>(command)], count);
        MaybeWritePeriodicSample();
    }

    void RecordCopyStages(double destinationSubmit, double sourceSubmit, double backing, double destinationFence,
                          double semaphoreWait, double scheduler, double finish) {
        auto &s = copyStages;
        ++s.count;
        s.dstSubmit += destinationSubmit; s.srcSubmit += sourceSubmit; s.backing += backing;
        s.dstFence += destinationFence; s.sema += semaphoreWait; s.scheduler += scheduler; s.finish += finish;
    }

    void RecordRenderArea(uint32_t width, uint32_t height) {
        const uint64_t extent = (uint64_t{width} << 32) | height;
        const uint64_t pixels = uint64_t{width} * height;
        Add(renderPixels, pixels);
        auto old = maxRenderExtent.load(std::memory_order_relaxed);
        while (uint64_t{old >> 32} * static_cast<uint32_t>(old) < pixels &&
            !maxRenderExtent.compare_exchange_weak(old, extent, std::memory_order_relaxed)) {}
    }

    void WriteFrameSample(const char *frameSample, uint32_t frames) {
        if (sampleLock.test_and_set(std::memory_order_acquire))
            return;
        struct SampleUnlock {
            ~SampleUnlock() { sampleLock.clear(std::memory_order_release); }
        } sampleUnlock;
        const auto extent = Take(maxRenderExtent), pixels = Take(renderPixels);
        const double frameCount = frames ? frames : 1;
        auto d=Take(draws), ix=Take(indexed), ds=Take(dispatches), ba=Take(barriers), ib=Take(imageBarriers),
            bb=Take(bufferBarriers), rp=Take(passes), cp=Take(copies), bl=Take(blits), su=Take(submissions),
            pr=Take(presents), sn=Take(submitNs), pn=Take(presentNs), gp=Take(graphicsPipelines),
            cm=Take(computePipelines), pl=Take(pipelineNs), al=Take(allocations), ab=Take(allocatedBytes);
        std::array<uint64_t, static_cast<unsigned>(Command::Count)> core{};
        for (unsigned i=0;i<core.size();++i) core[i]=Take(direct[i]);
        std::array<uint64_t, static_cast<unsigned>(Stage::Count)> counts{}, times{}, maxima{};
        for (unsigned i=0;i<counts.size();++i) { counts[i]=Take(stageStats[i].count); times[i]=Take(stageStats[i].ns); maxima[i]=Take(stageStats[i].maxNs); }
        std::vector<PassStats> passSnapshot;
        uint64_t dropped{};
        {
            std::scoped_lock lock{passMutex};
            passSnapshot.swap(passStats);
            dropped = droppedPassSamples;
            droppedPassSamples = 0;
        }
        std::sort(passSnapshot.begin(), passSnapshot.end(), [](const PassStats &a, const PassStats &b) {
            return a.totalNs > b.totalNs;
        });
        auto stages=copyStages;
        copyStages={};
        if (auto *f=std::fopen(reportFile.c_str(),"a")) {
            std::fprintf(f,"%s\n",frameSample);
            std::fprintf(f,"vk draws=%llu indexed=%llu dispatch=%llu barriers=%llu image_barriers=%llu buffer_barriers=%llu renderpasses=%llu copy_image=%llu blit_image=%llu submits=%llu presents=%llu submit_cpu_ms=%.3f present_cpu_ms=%.3f graphics_pipelines=%llu compute_pipelines=%llu pipeline_cpu_ms=%.3f allocations=%llu allocated_mib=%.3f\n",
                (unsigned long long)d,(unsigned long long)ix,(unsigned long long)ds,(unsigned long long)ba,
                (unsigned long long)ib,(unsigned long long)bb,(unsigned long long)rp,(unsigned long long)cp,
                (unsigned long long)bl,(unsigned long long)su,(unsigned long long)pr,sn/1e6,pn/1e6,
                (unsigned long long)gp,(unsigned long long)cm,pl/1e6,(unsigned long long)al,ab/1048576.0);
            std::fprintf(f,"core draws=%llu indexed=%llu renderpasses=%llu full_barriers=%llu submits=%llu presents=%llu hook_active=%u immutable_format_aliases=%llu mutable_format_aliases=%llu view_cache_hits=%llu view_cache_misses=%llu upload_barriers=%llu skipped_upload_barriers=%llu combined_clears=%llu format_list_images=%llu\n",
                (unsigned long long)core[0],(unsigned long long)core[1],(unsigned long long)core[2],
                (unsigned long long)core[3],(unsigned long long)core[4],(unsigned long long)core[5],
                static_cast<unsigned>(su!=0 || pr!=0 || d!=0 || ix!=0), (unsigned long long)core[6], (unsigned long long)core[7], (unsigned long long)core[8], (unsigned long long)core[9], (unsigned long long)core[10], (unsigned long long)core[11], (unsigned long long)core[12], (unsigned long long)core[13]);
            std::fprintf(f,"quality max_render_area=%ux%u render_area_pixels_per_frame=%.0f renderpasses_per_frame=%.2f full_barriers_per_frame=%.2f upload_barriers_per_frame=%.2f submits_per_frame=%.2f pipeline_create_calls_per_frame=%.3f framegen=unimplemented gpu_interp_ms=unavailable\n",
                static_cast<unsigned>(extent >> 32), static_cast<unsigned>(extent),
                pixels/frameCount, core[2]/frameCount, core[3]/frameCount, core[10]/frameCount, core[4]/frameCount,
                counts[static_cast<unsigned>(Stage::PipelineCompile)]/frameCount);
            const double n=stages.count ? stages.count : 1;
            std::fprintf(f,"copy_detail samples=%u dst_submit_ms=%.3f src_submit_ms=%.3f backing_ms=%.3f dst_fence_ms=%.3f semaphore_wait_ms=%.3f scheduler_ms=%.3f finish_ms=%.3f\n",
                stages.count, stages.dstSubmit/n,stages.srcSubmit/n,stages.backing/n,stages.dstFence/n,
                stages.sema/n,stages.scheduler/n,stages.finish/n);
            const char *names[]={"alloc","record","queue_lock","queue_submit","notify","waiter_queue","record_slot","pipeline_future","pipeline_compile","pipeline_miss","view_create","gpu_copy","gpu_render","present_queue_age","present_enqueue","pipeline_queue"};
            std::fputs("scheduler_detail",f);
            for (unsigned i=0;i<counts.size();++i)
                std::fprintf(f," %s_count=%llu %s_avg_ms=%.3f %s_max_ms=%.3f",names[i],(unsigned long long)counts[i],names[i],counts[i] ? times[i]/(1e6*counts[i]) : 0.0,names[i],maxima[i]/1e6);
            std::fputc('\n',f);
            std::fprintf(f,"renderpass_profile sampled_slots_stride=16 groups=%zu dropped=%llu\n", passSnapshot.size(), (unsigned long long)dropped);
            for (size_t i = 0; i < std::min<size_t>(12, passSnapshot.size()); ++i) {
                const auto &p = passSnapshot[i];
                std::fprintf(f,"gpu_pass slot_ordinal=%u size=%ux%u attachments=%u loads=%u clears=%u stores=%u samples=%llu avg_ms=%.3f max_ms=%.3f\n",
                    p.ordinal,p.profile.width,p.profile.height,p.profile.attachments,p.profile.loads,p.profile.clears,p.profile.stores,
                    (unsigned long long)p.count,p.totalNs/(1e6*p.count),p.maxNs/1e6);
            }
            std::fclose(f);
        }
    }

    // Performance samples must not depend on PresentFrame(): a black-screen
    // failure can prevent presentation entirely, which otherwise leaves the
    // report with only its driver header. Emit a snapshot whenever GPU/host
    // diagnostics are active, at most once every two seconds.
    void MaybeWritePeriodicSample() {
        const auto now = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
            Clock::now().time_since_epoch()).count());
        auto previous = lastPeriodicSampleNs.load(std::memory_order_relaxed);
        if (now - previous < 2000000000ULL ||
            !lastPeriodicSampleNs.compare_exchange_strong(previous, now, std::memory_order_relaxed))
            return;
        char sample[96];
        std::snprintf(sample, sizeof(sample), "periodic_sample=1 elapsed_since_boot_ms=%llu frames=0",
                      static_cast<unsigned long long>(now / 1000000ULL));
        WriteFrameSample(sample, 0);
    }
}
