// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <array>
#include <atomic>
#include <vulkan/vulkan_raii.hpp>
#include "vulkan_wrapper.h"

namespace skyline::gpu::diagnostics {
    // Sample 1/16 of recorded slots, not 1/16 of displayed frames.
    // Query pools are read after the existing slot fence, never with WAIT_BIT.
    class PassTimestampPool {
        static constexpr uint32_t MaxPasses = 64;
        inline static std::atomic<uint64_t> sequence{};
        const vk::raii::Device *device{};
        vk::raii::QueryPool pool{nullptr};
        uint32_t bits{};
        double period{};
        bool active{}, open{}, pending{};
        uint32_t count{};
        std::array<PassProfile, MaxPasses> profiles{};
      public:
        PassTimestampPool(const vk::raii::Device &d, const vk::raii::PhysicalDevice &physical, uint32_t family)
            : device{&d} {
            const auto families = physical.getQueueFamilyProperties();
            if (family < families.size()) {
                bits = families[family].timestampValidBits;
                period = physical.getProperties().limits.timestampPeriod;
            }
        }
        PassTimestampPool(PassTimestampPool &&) = default;
        void Prepare(const vk::raii::CommandBuffer &cmd) {
            count = 0;
            open = false;
            active = bits && period > 0.0 && (sequence.fetch_add(1, std::memory_order_relaxed) % 16 == 0);
            if (!active) return;
            if (!*pool) {
                try {
                    pool = vk::raii::QueryPool{*device, vk::QueryPoolCreateInfo{
                        .queryType = vk::QueryType::eTimestamp, .queryCount = MaxPasses * 2,
                    }};
                } catch (...) { active = false; bits = 0; return; }
            }
            cmd.resetQueryPool(*pool, 0, MaxPasses * 2);
        }
        void Disable() { active = false; open = false; count = 0; }
        bool IsActive() const { return active && count < MaxPasses; }
        void BeginPass(const vk::raii::CommandBuffer &cmd, PassProfile profile) {
            if (!active || count >= MaxPasses) return;
            profiles[count] = profile;
            cmd.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, *pool, count * 2);
            open = true;
        }
        void EndPass(const vk::raii::CommandBuffer &cmd) {
            if (!open) return;
            cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, *pool, count * 2 + 1);
            ++count;
            open = false;
        }
        void Submitted() { pending = active && count && !open; }
        void Read() {
            if (!pending) return;
            pending = false;
            std::array<uint64_t, MaxPasses * 2> values{};
            const auto result = device->getDispatcher()->vkGetQueryPoolResults(
                static_cast<VkDevice>(**device), static_cast<VkQueryPool>(*pool), 0, count * 2,
                count * 2 * sizeof(uint64_t), values.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
            if (result != VK_SUCCESS) return;
            for (uint32_t i = 0; i < count; ++i) {
                uint64_t delta = values[i * 2 + 1] - values[i * 2];
                if (bits < 64) delta &= (uint64_t{1} << bits) - 1;
                RecordPassTiming(i, profiles[i], static_cast<uint64_t>(delta * period));
            }
        }
    };
}
