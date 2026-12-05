// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#pragma once

#include <services/serviceman.h>

namespace skyline::service::ngc {
    /**
     * @brief NGC profanity filtering service (ngc:u).
     * @note The emulator does not ship a profanity database, so checks report no matches
     *       and masking returns the original input unchanged.
     */
    class INgcService : public BaseService {
      public:
        INgcService(const DeviceState &state, ServiceManager &manager);

        Result GetContentVersion(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);
        Result Check(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);
        Result Mask(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);
        Result Reload(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        SERVICE_DECL(
            SFUNC(0x0, INgcService, GetContentVersion),
            SFUNC(0x1, INgcService, Check),
            SFUNC(0x2, INgcService, Mask),
            SFUNC(0x3, INgcService, Reload),
            SFUNC(0x4, INgcService, Check),
            SFUNC(0x5, INgcService, Mask)
        )
    };
}
