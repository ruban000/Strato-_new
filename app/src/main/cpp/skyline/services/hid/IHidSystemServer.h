// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#pragma once

#include <services/serviceman.h>
#include "IHidServer.h"

namespace skyline::service::hid {
    /**
     * @brief Firmware 21+ HID system service command surface.
     * Commands are exposed as explicit not-implemented results until the
     * touchscreen auto-tuning backend is available.
     */
    class IHidSystemServer : public BaseService {
      public:
        IHidSystemServer(const DeviceState &state, ServiceManager &manager);

        Result UnimplementedCommand(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response);

        SERVICE_DECL(
            SFUNC(0x52B, IHidSystemServer, UnimplementedCommand),
            SFUNC(0x52C, IHidSystemServer, UnimplementedCommand),
            SFUNC(0x52D, IHidSystemServer, UnimplementedCommand),
            SFUNC(0x52E, IHidSystemServer, UnimplementedCommand)
        )
    };
}
