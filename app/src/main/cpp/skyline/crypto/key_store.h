// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#pragma once

#include <vfs/backing.h>

namespace skyline::crypto {
    /**
     * @brief The KeyStore class looks for title.keys and prod.keys files in rootPath
     * @note Both files are created on kotlin side, prod.keys contains keys that are used to decrypt ROMs and title key, decrypted title keys are used for ctr backing.
     */
    class KeyStore {
      public:
        KeyStore(const std::string &rootPath);

        using Key128 = std::array<u8, 16>;
        using Key256 = std::array<u8, 32>;
        using IndexedKeys128 = std::array<std::optional<Key128>, 0x20>;

        std::optional<Key256> headerKey;

        IndexedKeys128 titleKek;
        IndexedKeys128 areaKeyApplication;
        IndexedKeys128 areaKeyOcean;
        IndexedKeys128 areaKeySystem;

      private:
        std::map<Key128, Key128> titleKeys;

        // Master keys and the console-provided sources needed to derive newer generations.
        IndexedKeys128 masterKeys;
        IndexedKeys128 tsecRootKeys;
        IndexedKeys128 masterKekSources;
        IndexedKeys128 marikoMasterKekSources;

        std::optional<Key128> masterKeySource;
        std::optional<Key128> aesKekGenerationSource;
        std::optional<Key128> aesKeyGenerationSource;
        std::optional<Key128> titleKekSource;
        std::optional<Key128> areaKeyApplicationSource;
        std::optional<Key128> areaKeyOceanSource;
        std::optional<Key128> areaKeySystemSource;
        std::optional<Key128> marikoKek;

        std::unordered_map<std::string_view, std::optional<Key256> &> key256Names{
            {"header_key", headerKey},
        };

        std::unordered_map<std::string_view, std::optional<Key128> &> key128Names{
            {"master_key_source", masterKeySource},
            {"aes_kek_generation_source", aesKekGenerationSource},
            {"aes_key_generation_source", aesKeyGenerationSource},
            {"titlekek_source", titleKekSource},
            {"key_area_key_application_source", areaKeyApplicationSource},
            {"key_area_key_ocean_source", areaKeyOceanSource},
            {"key_area_key_system_source", areaKeySystemSource},
            {"mariko_kek", marikoKek},
        };

        std::unordered_map<std::string_view, IndexedKeys128 &> indexedKey128Names{
            {"titlekek_", titleKek},
            {"key_area_key_application_", areaKeyApplication},
            {"key_area_key_ocean_", areaKeyOcean},
            {"key_area_key_system_", areaKeySystem},
            {"master_key_", masterKeys},
            {"tsec_root_key_", tsecRootKeys},
            {"master_kek_source_", masterKekSources},
            {"mariko_master_kek_source_", marikoMasterKekSources},
        };

        using ReadPairsCallback = void (skyline::crypto::KeyStore::*)(std::string_view, std::string_view);

        void ReadPairs(const std::shared_ptr<vfs::Backing> &backing, ReadPairsCallback callback);

        void PopulateTitleKeys(std::string_view keyName, std::string_view value);

        void PopulateKeys(std::string_view keyName, std::string_view value);

        void DeriveMissingKeys();

      public:
        std::optional<Key128> GetTitleKey(const Key128 &title) {
            auto it{titleKeys.find(title)};
            if (it == titleKeys.end())
                return std::nullopt;
            return it->second;
        }

        /**
         * @note Any title keys which are already in the store will not have their values updated
         */
        void PopulateTitleKey(Key128 keyName, Key128 value);
    };
}
