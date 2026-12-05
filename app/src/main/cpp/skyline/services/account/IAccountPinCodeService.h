// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#pragma once

#include <services/serviceman.h>

namespace skyline::service::account {
    /**
     * @brief Minimal ACC_SU / ACC_U1 surface for firmware 22 PIN-code queries.
     */
    class IAccountPinCodeService : public BaseService {
      public:
        IAccountPinCodeService(const DeviceState &state, ServiceManager &manager);

        Result GetPinCodeLength(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        SERVICE_DECL(
            SFUNC(0x191, IAccountPinCodeService, GetPinCodeLength)
        )
    };
}
