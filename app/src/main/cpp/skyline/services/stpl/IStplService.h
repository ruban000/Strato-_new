// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#pragma once

#include <services/serviceman.h>

namespace skyline::service::stpl {
    struct Uid {
        std::array<u8, 0x10> data{};
    };
    static_assert(sizeof(Uid) == 0x10);

    struct SaveDataHandle {
        u64 value{};
    };
    static_assert(sizeof(SaveDataHandle) == 0x8);

    class IUserShimScopedObject : public BaseService {
      public:
        IUserShimScopedObject(const DeviceState &state, ServiceManager &manager);

        Result OpenSaveData(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);
        Result ReadSaveSlot(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);
        Result WriteSaveSlot(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        SERVICE_DECL(
            SFUNC(0x1C4, IUserShimScopedObject, OpenSaveData),
            SFUNC(0x1C6, IUserShimScopedObject, ReadSaveSlot),
            SFUNC(0x1C7, IUserShimScopedObject, WriteSaveSlot)
        )
    };

    class IUserService : public BaseService {
      public:
        IUserService(const DeviceState &state, ServiceManager &manager);
        Result Cmd0(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        SERVICE_DECL(
            SFUNC(0x0, IUserService, Cmd0)
        )
    };

    class ISystemShimScopedObject : public BaseService {
      public:
        ISystemShimScopedObject(const DeviceState &state, ServiceManager &manager);
        Result Cmd108(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);
        Result Cmd208(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        SERVICE_DECL(
            SFUNC(0x6C, ISystemShimScopedObject, Cmd108),
            SFUNC(0xD0, ISystemShimScopedObject, Cmd208)
        )
    };

    class ISystemService : public BaseService {
      public:
        ISystemService(const DeviceState &state, ServiceManager &manager);
        Result Cmd0(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        SERVICE_DECL(
            SFUNC(0x0, ISystemService, Cmd0)
        )
    };
}
