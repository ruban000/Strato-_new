// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include "ISystemSettingsServer.h"
#include <common/settings.h>

namespace skyline::service::settings {
    ISystemSettingsServer::ISystemSettingsServer(const DeviceState &state, ServiceManager &manager) : BaseService(state, manager) {}

    Result ISystemSettingsServer::GetFirmwareVersion(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        SysVerTitle version{.major=9, .minor=0, .micro=0, .revMajor=4, .revMinor=0, .platform="NX", .verHash="4de65c071fd0869695b7629f75eb97b2551dbf2f", .dispVer="9.0.0", .dispTitle="NintendoSDK Firmware for NX 9.0.0-4.0"};
        const auto &encoded{*state.settings->firmwareVersionData};
        if (encoded.size() == sizeof(SysVerTitle) * 2) {
            auto decodeNibble = [](char value) -> int {
                if (value >= '0' && value <= '9') return value - '0';
                if (value >= 'a' && value <= 'f') return value - 'a' + 10;
                if (value >= 'A' && value <= 'F') return value - 'A' + 10;
                return -1;
            };
            SysVerTitle imported{};
            auto *bytes{reinterpret_cast<u8 *>(&imported)};
            bool valid{true};
            for (size_t i{}; i < sizeof(SysVerTitle); ++i) {
                int high{decodeNibble(encoded[i * 2])};
                int low{decodeNibble(encoded[i * 2 + 1])};
                if (high < 0 || low < 0) {
                    valid = false;
                    break;
                }
                bytes[i] = static_cast<u8>((high << 4) | low);
            }
            if (valid)
                version = imported;
            else
                LOGW("Imported firmware SystemVersion record is malformed; using fallback version");
        }
        request.outputBuf.at(0).as<SysVerTitle>() = version;
        return {};
    }

    Result ISystemSettingsServer::GetColorSetId(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        response.Push<u32>(0); // Basic White
        return {};
    }

    Result ISystemSettingsServer::GetHttpAuthConfigs(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        // The emulator has no HTTP authentication profiles configured.
        response.Push<i32>(0);
        return {};
    }

    Result ISystemSettingsServer::GetAccountUserSettings(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        response.Push<u32>(0);
        request.outputBuf.at(0).as<AccountUserSettings>() = AccountUserSettings{};
        return {};
    }

    Result ISystemSettingsServer::GetDefaultAccountUserSettings(type::KSession &session, ipc::IpcRequest &request, ipc::IpcResponse &response) {
        request.outputBuf.at(0).as<AccountUserSettings>() = AccountUserSettings{};
        return {};
    }
}
