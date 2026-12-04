// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include "IAccountPinCodeService.h"

namespace skyline::service::account {
    IAccountPinCodeService::IAccountPinCodeService(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}

    Result IAccountPinCodeService::GetPinCodeLength(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        response.Push<u32>(0);
        return {};
    }
}
