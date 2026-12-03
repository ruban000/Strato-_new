// SPDX-License-Identifier: MPL-2.0
// Copyright © 2022 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include <boost/functional/hash.hpp>
#include <fstream>
#include <atomic>
#include <filesystem>
#include <gpu.h>
#include <common/trace.h>
#include "graphics_pipeline_assembler.h"
#include "trait_manager.h"
#include "vulkan_wrapper.h"

namespace skyline::gpu {
    /**
     * @brief Unique header serialized into the pipeline cache filename as a hexdump to identify a particular driver
     */
    struct PipelineCacheFileNameHeader {
        u32 vendorId; //!< The driver reported vendor ID
        u32 deviceId; //!< The driver reported device ID
        u32 driverVersion; //!< The driver reported version
        std::array<u8, VK_UUID_SIZE> uuid; //!< The driver reported pipeline cache UUID

        PipelineCacheFileNameHeader(const TraitManager &traits)
            : vendorId{traits.vendorId},
              deviceId{traits.deviceId},
              driverVersion{traits.driverVersion},
              uuid{traits.pipelineCacheUuid} {}

        std::string HexDump() {
            return util::HexDump(span<u8>{reinterpret_cast<u8 *>(this), sizeof(PipelineCacheFileNameHeader)});
        }
    };

    /**
     * @brief Header that precedes serialized pipeline cache data in the pipeline cache file
     */
    struct PipelineCacheFileDataHeader {
        u64 size;
        u64 hash;
        u8 data[];
    };
    static_assert(sizeof(PipelineCacheFileDataHeader) == 0x10);

    static vk::raii::PipelineCache DeserialisePipelineCache(GPU &gpu, std::string_view pipelineCacheDir) {
        std::filesystem::create_directories(pipelineCacheDir);
        PipelineCacheFileNameHeader expectedFilenameHeader{gpu.traits};
        std::filesystem::path path{std::filesystem::path{pipelineCacheDir} / expectedFilenameHeader.HexDump()};

        if (!std::filesystem::exists(path)) {
            LOGI("Vulkan pipeline cache cold: {}", path.string());
            return {gpu.vkDevice, vk::PipelineCacheCreateInfo{}};
        }

        std::ifstream stream{path, std::ios::binary};
        if (stream.fail()) {
            LOGW("Failed to open Vulkan pipeline cache!");
            return {gpu.vkDevice, vk::PipelineCacheCreateInfo{}};
        }

        PipelineCacheFileDataHeader header{};
        stream.read(reinterpret_cast<char *>(&header), sizeof(PipelineCacheFileDataHeader));
        std::error_code ec;
        const auto fileSize = std::filesystem::file_size(path, ec);
        constexpr u64 MaxCacheBytes = 256ULL * 1024 * 1024;
        if (!stream || ec || fileSize < sizeof(header) || header.size > MaxCacheBytes ||
            header.size != fileSize - sizeof(header)) {
            LOGW("Ignoring truncated or oversized Vulkan pipeline cache");
            return {gpu.vkDevice, vk::PipelineCacheCreateInfo{}};
        }

        std::vector<u8> readData(header.size);
        stream.read(reinterpret_cast<char *>(readData.data()), static_cast<std::streamsize>(header.size));

        if (!stream || header.hash != XXH64(readData.data(), readData.size(), 0)) {
            LOGW("Ignoring invalid pipeline cache file!");
            return {gpu.vkDevice, vk::PipelineCacheCreateInfo{}};
        }

        LOGI("Vulkan pipeline cache loaded: {} bytes", readData.size());
        return {gpu.vkDevice, vk::PipelineCacheCreateInfo{
            .initialDataSize = readData.size(),
            .pInitialData = readData.data(),
        }};
    }

    static void SerialisePipelineCache(GPU &gpu, std::string_view pipelineCacheDir, span<u8> data) {
        PipelineCacheFileNameHeader expectedFilenameHeader{gpu.traits};
        std::filesystem::path path{std::filesystem::path{pipelineCacheDir} / expectedFilenameHeader.HexDump()};

        PipelineCacheFileDataHeader header{
            .size = data.size(),
            .hash = XXH64(data.data(), data.size(), 0)
        };
        auto temporary = path;
        temporary += ".tmp";
        std::ofstream stream{temporary, std::ios::binary | std::ios::trunc};
        if (stream.fail()) {
            LOGW("Failed to write Vulkan pipeline cache!");
            return;
        }

        stream.write(reinterpret_cast<char *>(&header), sizeof(PipelineCacheFileDataHeader));
        stream.write(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(data.size()));

        stream.close();
        if (stream.fail()) {
            LOGW("Failed to finish writing Vulkan pipeline cache");
            return;
        }
        std::error_code ec;
        std::filesystem::rename(temporary, path, ec);
        if (ec) {
            LOGW("Failed to replace Vulkan pipeline cache: {}", ec.message());
            return;
        }

        LOGI("Wrote Vulkan pipeline cache to {} (size: 0x{:X} bytes)", path.string(), data.size());
    }

    GraphicsPipelineAssembler::GraphicsPipelineAssembler(GPU &gpu, std::string_view pipelineCacheDir)
        : gpu{gpu},
          vkPipelineCache{DeserialisePipelineCache(gpu, pipelineCacheDir)},
          pool{gpu.traits.quirks.brokenMultithreadedPipelineCompilation ? 1U : 0U},
          pipelineCacheDir{pipelineCacheDir} {}

    #define VEC_CPY(pointer, size) state.pointer, state.pointer + state.size

    GraphicsPipelineAssembler::PipelineDescription::PipelineDescription(const GraphicsPipelineAssembler::PipelineState &state)
        : shaderStages(state.shaderStages.begin(), state.shaderStages.end()),
          vertexState(state.vertexState),
          vertexBindings(VEC_CPY(VertexInputState().pVertexBindingDescriptions, VertexInputState().vertexBindingDescriptionCount)),
          vertexAttributes(VEC_CPY(VertexInputState().pVertexAttributeDescriptions, VertexInputState().vertexAttributeDescriptionCount)),
          vertexDivisors(VEC_CPY(VertexDivisorState().pVertexBindingDivisors, VertexDivisorState().vertexBindingDivisorCount)),
          inputAssemblyState(state.inputAssemblyState),
          tessellationState(state.tessellationState),
          viewportState(state.viewportState),
          viewports(VEC_CPY(viewportState.pViewports, viewportState.viewportCount)),
          scissors(VEC_CPY(viewportState.pScissors, viewportState.scissorCount)),
          rasterizationState(state.rasterizationState),
          multisampleState(state.multisampleState),
          depthStencilState(state.depthStencilState),
          colorBlendState(state.colorBlendState),
          dynamicStates(VEC_CPY(dynamicState.pDynamicStates, dynamicState.dynamicStateCount)),
          dynamicState(state.dynamicState),
          colorBlendAttachments(VEC_CPY(colorBlendState.pAttachments, colorBlendState.attachmentCount)) {
        auto &vertexInputState{vertexState.get<vk::PipelineVertexInputStateCreateInfo>()};
        vertexInputState.pVertexBindingDescriptions = vertexBindings.data();
        vertexInputState.pVertexAttributeDescriptions = vertexAttributes.data();
        vertexState.get<vk::PipelineVertexInputDivisorStateCreateInfoEXT>().pVertexBindingDivisors = vertexDivisors.data();

        viewportState.pViewports = viewports.data();
        viewportState.pScissors = scissors.data();

        colorBlendState.pAttachments = colorBlendAttachments.data();

        dynamicState.pDynamicStates = dynamicStates.data();

        for (auto &colorFormat : state.colorFormats)
            colorFormats.emplace_back(colorFormat);

        depthStencilFormat = state.depthStencilFormat;
        sampleCount = state.sampleCount;
        destroyShaderModules = state.destroyShaderModules;
    }

    #undef VEC_CPY

    vk::raii::Pipeline GraphicsPipelineAssembler::AssemblePipeline(std::list<PipelineDescription>::iterator pipelineDescIt, vk::PipelineLayout pipelineLayout) {
        boost::container::small_vector<vk::AttachmentDescription, 8> attachmentDescriptions;
        boost::container::small_vector<vk::AttachmentReference, 8> attachmentReferences;

        auto pushAttachment{[&](vk::Format format) {
            if (format != vk::Format::eUndefined) {
                attachmentDescriptions.push_back(vk::AttachmentDescription{
                    .format = format,
                    .samples = pipelineDescIt->sampleCount,
                    .loadOp = vk::AttachmentLoadOp::eLoad,
                    .storeOp = vk::AttachmentStoreOp::eStore,
                    .stencilLoadOp = vk::AttachmentLoadOp::eLoad,
                    .stencilStoreOp = vk::AttachmentStoreOp::eStore,
                    .initialLayout = vk::ImageLayout::eGeneral,
                    .finalLayout = vk::ImageLayout::eGeneral,
                    .flags = vk::AttachmentDescriptionFlagBits::eMayAlias
                });
                attachmentReferences.push_back(vk::AttachmentReference{
                    .attachment = static_cast<u32>(attachmentDescriptions.size() - 1),
                    .layout = vk::ImageLayout::eGeneral,
                });
            } else {
                attachmentReferences.push_back(vk::AttachmentReference{
                    .attachment = VK_ATTACHMENT_UNUSED,
                    .layout = vk::ImageLayout::eUndefined,
                });
            }
        }};

        vk::SubpassDescription subpassDescription{
            .pipelineBindPoint = vk::PipelineBindPoint::eGraphics,
        };

        for (auto &colorAttachment : pipelineDescIt->colorFormats)
            pushAttachment(colorAttachment);

        if (pipelineDescIt->depthStencilFormat != vk::Format::eUndefined) {
            pushAttachment(pipelineDescIt->depthStencilFormat);

            subpassDescription.pColorAttachments = attachmentReferences.data();
            subpassDescription.colorAttachmentCount = static_cast<u32>(attachmentReferences.size() - 1);
            subpassDescription.pDepthStencilAttachment = &attachmentReferences.back();
        } else {
            subpassDescription.pColorAttachments = attachmentReferences.data();
            subpassDescription.colorAttachmentCount = static_cast<u32>(attachmentReferences.size());
        }

        vk::raii::RenderPass renderPass{gpu.vkDevice, vk::RenderPassCreateInfo{
            .attachmentCount = static_cast<u32>(attachmentDescriptions.size()),
            .pAttachments = attachmentDescriptions.data(),
            .subpassCount = 1,
            .pSubpasses = &subpassDescription,
        }};

        static std::atomic<u32> gpuTracePipelineCompileCount{};
        const u32 tracePipelineIndex{gpuTracePipelineCompileCount.fetch_add(1, std::memory_order_relaxed)};
        const bool tracePipeline{tracePipelineIndex < 32};
        if (tracePipeline)
            LOGI("GPU trace: graphics pipeline creation begin #{} (shader stages: {}, color attachments: {}, depth format: {}, samples: {})",
                 tracePipelineIndex + 1, pipelineDescIt->shaderStages.size(), pipelineDescIt->colorFormats.size(),
                 static_cast<u32>(pipelineDescIt->depthStencilFormat), static_cast<u32>(pipelineDescIt->sampleCount));

        TRACE_EVENT("gpu", "VulkanGraphicsPipelineCompile");
        auto pipeline{[&] {
            diagnostics::ScopedStage timer{diagnostics::Stage::PipelineCompile};
            return gpu.vkDevice.createGraphicsPipeline(vkPipelineCache, vk::GraphicsPipelineCreateInfo{
            .pStages = pipelineDescIt->shaderStages.data(),
            .stageCount = static_cast<u32>(pipelineDescIt->shaderStages.size()),
            .pVertexInputState = &pipelineDescIt->vertexState.get<vk::PipelineVertexInputStateCreateInfo>(),
            .pInputAssemblyState = &pipelineDescIt->inputAssemblyState,
            .pTessellationState = &pipelineDescIt->tessellationState,
            .pViewportState = &pipelineDescIt->viewportState,
            .pRasterizationState = &pipelineDescIt->rasterizationState.get<vk::PipelineRasterizationStateCreateInfo>(),
            .pMultisampleState = &pipelineDescIt->multisampleState,
            .pDepthStencilState = &pipelineDescIt->depthStencilState,
            .pColorBlendState = &pipelineDescIt->colorBlendState,
            .pDynamicState = &pipelineDescIt->dynamicState,
            .layout = pipelineLayout,
            .renderPass = *renderPass,
            .subpass = 0,
        });
        }()};

        if (tracePipeline)
            LOGI("GPU trace: graphics pipeline creation completed #{}", tracePipelineIndex + 1);

        if (pipelineDescIt->destroyShaderModules)
            for (auto &shaderStage : pipelineDescIt->shaderStages)
                (*gpu.vkDevice).destroyShaderModule(shaderStage.module, nullptr,  *gpu.vkDevice.getDispatcher());

        {
            std::scoped_lock lock{mutex};
            compilePendingDescs.erase(pipelineDescIt);
            if (compilationCallback)
                compilationCallback();
        }
        const auto completed = completedSinceSave.fetch_add(1, std::memory_order_relaxed) + 1;
        // Persist small sessions too: Android can terminate the process without
        // running C++ destructors. Keep checkpoint I/O off the recording thread.
        if (completed == 1 || completed == 8 || completed % 32 == 0)
            SavePipelineCache();

        return pipeline;
    }


    GraphicsPipelineAssembler::CompiledPipeline GraphicsPipelineAssembler::AssemblePipelineAsync(const PipelineState &state, span<const vk::DescriptorSetLayoutBinding> layoutBindings, span<const vk::PushConstantRange> pushConstantRanges, bool noPushDescriptors) {
        vk::raii::DescriptorSetLayout descriptorSetLayout{gpu.vkDevice, vk::DescriptorSetLayoutCreateInfo{
            .flags = vk::DescriptorSetLayoutCreateFlags{(!noPushDescriptors && gpu.traits.supportsPushDescriptors) ? vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR : vk::DescriptorSetLayoutCreateFlags{}},
            .pBindings = layoutBindings.data(),
            .bindingCount = static_cast<u32>(layoutBindings.size()),
        }};

        vk::raii::PipelineLayout pipelineLayout{gpu.vkDevice, vk::PipelineLayoutCreateInfo{
            .pSetLayouts = &*descriptorSetLayout,
            .setLayoutCount = 1,
            .pPushConstantRanges = pushConstantRanges.data(),
            .pushConstantRangeCount = static_cast<u32>(pushConstantRanges.size()),
        }};

        auto descIt{[this, &state]() {
            std::scoped_lock lock{mutex};
            compilePendingDescs.emplace_back(state);
            return std::prev(compilePendingDescs.end());
        }()};

        static std::atomic<u32> gpuTracePipelineQueueCount{};
        const u32 traceQueueIndex{gpuTracePipelineQueueCount.fetch_add(1, std::memory_order_relaxed)};
        if (traceQueueIndex < 32)
            LOGI("GPU trace: graphics pipeline queued #{} (shader stages: {}, color attachments: {})",
                 traceQueueIndex + 1, state.shaderStages.size(), state.colorFormats.size());

        const auto queuedAt = std::chrono::steady_clock::now();
        auto pipelineFuture{pool.submit([this, descIt, layout = *pipelineLayout, queuedAt]() {
            diagnostics::RecordStage(diagnostics::Stage::PipelineQueue,
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - queuedAt).count());
            return AssemblePipeline(descIt, layout);
        })};
        return CompiledPipeline{std::move(descriptorSetLayout), std::move(pipelineLayout), std::move(pipelineFuture)};
    }

    GraphicsPipelineAssembler::~GraphicsPipelineAssembler() {
        // Keep cache, callbacks and pending descriptions alive until workers stop.
        pool.wait_for_tasks();
        if (completedSinceSave.load(std::memory_order_relaxed)) {
            try {
                std::vector<u8> rawData{vkPipelineCache.getData()};
                SerialisePipelineCache(gpu, pipelineCacheDir, rawData);
            } catch (const std::exception &e) {
                LOGW("Final Vulkan pipeline cache save failed: {}", e.what());
            }
        }
    }

    void GraphicsPipelineAssembler::WaitIdle() {
        pool.wait_for_tasks();
    }

    void GraphicsPipelineAssembler::SavePipelineCache() {
        if (!completedSinceSave.load(std::memory_order_relaxed))
            return; // Don't create/replace a cache with an empty warm-up.
        std::ignore = pool.submit([this] () {
            try {
                std::scoped_lock lock{cacheSaveMutex};
                std::vector<u8> rawData{vkPipelineCache.getData()};
                SerialisePipelineCache(gpu, pipelineCacheDir, rawData);
            } catch (const std::exception &e) {
                LOGW("Vulkan pipeline cache checkpoint failed: {}", e.what());
            }
        });
    }

    void GraphicsPipelineAssembler::RegisterCompilationCallback(std::function<void()> callback) {
        if (compilationCallback)
            throw exception("A compilation callback is already registered");

        compilationCallback = std::move(callback);
    }

    void GraphicsPipelineAssembler::UnregisterCompilationCallback() {
        compilationCallback = {};
    }
}
