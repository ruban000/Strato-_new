// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#pragma once

#include <vfs/nca.h>
#include <vfs/rom_filesystem.h>
#include <vfs/partition_filesystem.h>
#include <crypto/key_store.h>
#include "loader.h"

namespace skyline::loader {
    /**
     * @brief The NspLoader class consolidates all the data in an NSP providing a simple way to load an application and access its metadata
     * @url https://switchbrew.org/wiki/NCA_Format#PFS0
     */
    class NspLoader : public Loader {
      private:
        std::shared_ptr<vfs::PartitionFileSystem> nsp;
        std::shared_ptr<vfs::RomFileSystem> controlRomFs;
        std::optional<vfs::NCA> programNca;
        std::optional<vfs::NCA> controlNca;

      public:
        NspLoader(const std::shared_ptr<vfs::Backing> &backing, const std::shared_ptr<crypto::KeyStore> &keyStore);

        std::shared_ptr<vfs::FileSystem> GetExeFs() const {
            return programNca ? programNca->exeFs : nullptr;
        }

        std::vector<u8> GetIcon(language::ApplicationLanguage language) override;
        void *LoadProcessData(const std::shared_ptr<kernel::type::KProcess> &process, const DeviceState &state) override;
    };
}
