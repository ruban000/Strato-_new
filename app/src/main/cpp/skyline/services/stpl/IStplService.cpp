// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include <kernel/results.h>
#include "IStplService.h"

namespace skyline::service::stpl {
    IUserShimScopedObject::IUserShimScopedObject(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}
    IUserService::IUserService(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}
    ISystemShimScopedObject::ISystemShimScopedObject(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}
    ISystemService::ISystemService(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}

    Result IUserShimScopedObject::OpenSaveData(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto uid{request.Pop<Uid>()};
        return kernel::result::NotSupported;
    }

    Result IUserShimScopedObject::ReadSaveSlot(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto offset{request.Pop<i32>()};
        [[maybe_unused]] auto handle{request.Pop<SaveDataHandle>()};
        return kernel::result::NotSupported;
    }

    Result IUserShimScopedObject::WriteSaveSlot(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto offset{request.Pop<i32>()};
        [[maybe_unused]] auto handle{request.Pop<SaveDataHandle>()};
        return {};
    }

    Result IUserService::Cmd0(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        [[maybe_unused]] auto input{request.Pop<u32>()};
        manager.RegisterService(std::make_shared<IUserShimScopedObject>(state, manager), session, response);
        return {};
    }

    Result ISystemShimScopedObject::Cmd108(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return kernel::result::NotSupported;
    }

    Result ISystemShimScopedObject::Cmd208(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        return kernel::result::NotSupported;
    }

    Result ISystemService::Cmd0(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        manager.RegisterService(std::make_shared<ISystemShimScopedObject>(state, manager), session, response);
        return {};
    }
}
