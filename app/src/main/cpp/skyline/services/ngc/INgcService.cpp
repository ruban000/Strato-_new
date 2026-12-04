// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include <algorithm>
#include <cstring>
#include "INgcService.h"

namespace skyline::service::ngc {
    namespace {
        constexpr u32 NgcContentVersion{1};

        struct ProfanityFilterOption {
            u8 data[0x20];
        };
        static_assert(sizeof(ProfanityFilterOption) == 0x20);

        struct InputParameters {
            u32 flags;
            ProfanityFilterOption option;
        };
        static_assert(sizeof(InputParameters) == 0x24);
    }

    INgcService::INgcService(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}

    Result INgcService::GetContentVersion(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        response.Push<u32>(NgcContentVersion);
        return {};
    }

    Result INgcService::Check(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto parameters{request.Pop<InputParameters>()};
        [[maybe_unused]] const auto &input{request.inputBuf.at(0)};
        response.Push<u32>(0);
        return {};
    }

    Result INgcService::Mask(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto parameters{request.Pop<InputParameters>()};
        const auto &input{request.inputBuf.at(0)};
        auto &output{request.outputBuf.at(0)};
        std::memcpy(output.data(), input.data(), std::min(output.size(), input.size()));
        response.Push<u32>(0);
        return {};
    }

    Result INgcService::Reload(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }
}
