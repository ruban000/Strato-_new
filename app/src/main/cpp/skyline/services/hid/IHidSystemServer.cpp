// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include "IHidSystemServer.h"

namespace skyline::service::hid {
    IHidSystemServer::IHidSystemServer(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}

    Result IHidSystemServer::UnimplementedCommand(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return result::NotImplemented;
    }
}
