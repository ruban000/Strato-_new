// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <vulkan/vulkan_raii.hpp>
#include "vulkan_wrapper.h"

namespace skyline::gpu::diagnostics {
    // One query pair per reusable command slot. Read only after its fence
    // completed; never insert a CPU wait for a timestamp result.
    class TimestampPair {
        const vk::raii::Device *device{};
        vk::raii::QueryPool pool{nullptr};
        uint32_t bits{};
        double period{};
        bool pending{};
        Stage stage{};
      public:
        TimestampPair(const vk::raii::Device &d, const vk::raii::PhysicalDevice &physical,
                      uint32_t family, Stage s) : device{&d}, stage{s} {
            const auto families = physical.getQueueFamilyProperties();
            if (family >= families.size()) return;
            bits = families[family].timestampValidBits;
            period = physical.getProperties().limits.timestampPeriod;
            if (!bits || period <= 0.0) return;
            try {
                pool = vk::raii::QueryPool{d, vk::QueryPoolCreateInfo{
                    .queryType = vk::QueryType::eTimestamp, .queryCount = 2,
                }};
            } catch (...) { bits = 0; }
        }
        TimestampPair(TimestampPair &&) = default;
        void Begin(const vk::raii::CommandBuffer &cmd) {
            if (!bits) return;
            cmd.resetQueryPool(*pool, 0, 2);
            cmd.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, *pool, 0);
        }
        void End(const vk::raii::CommandBuffer &cmd) {
            if (bits) cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, *pool, 1);
        }
        void Submitted() { pending = bits != 0; }
        void Read() {
            if (!pending) return;
            pending = false;
            uint64_t values[2]{};
            const auto result = device->getDispatcher()->vkGetQueryPoolResults(
                static_cast<VkDevice>(**device), static_cast<VkQueryPool>(*pool), 0, 2,
                sizeof(values), values, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
            if (result != VK_SUCCESS) return;
            uint64_t delta = values[1] - values[0];
            if (bits < 64) delta &= (uint64_t{1} << bits) - 1;
            RecordStage(stage, static_cast<uint64_t>(delta * period));
        }
    };
}
