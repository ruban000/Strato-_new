// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include "IPrepoService.h"

namespace skyline::service::prepo {
    IPrepoService::IPrepoService(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}

    Result IPrepoService::SaveReportWithUserOld (type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }

    Result IPrepoService::SaveReportWithUserOld2 (type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }

    Result IPrepoService::SaveReport (type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }

    Result IPrepoService::SaveReportWithUser(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }

    Result IPrepoService::RequestImmediateTransmission(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return {};
    }

    Result IPrepoService::SaveSystemReportOld(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto titleId{request.Pop<u64>()};
        return {};
    }

    Result IPrepoService::SaveSystemReportWithUserOld(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        request.Skip<u128>();
        [[maybe_unused]] auto titleId{request.Pop<u64>()};
        return {};
    }

    Result IPrepoService::SaveSystemReport(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto field0{request.Pop<u64>()};
        [[maybe_unused]] auto titleId{request.Pop<u64>()};
        return {};
    }

    Result IPrepoService::SaveSystemReportWithUser(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto field0{request.Pop<u64>()};
        request.Skip<u128>();
        [[maybe_unused]] auto titleId{request.Pop<u64>()};
        return {};
    }
}
