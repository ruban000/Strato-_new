// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include <algorithm>
#include <cctype>
#include <crypto/aes_cipher.h>
#include <vfs/os_filesystem.h>
#include "key_store.h"

namespace skyline::crypto {
    namespace {
        bool IsHex(std::string_view value, size_t expectedSize) {
            return value.size() == expectedSize && std::all_of(value.begin(), value.end(), [](char c) {
                return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            });
        }

        void Trim(std::string_view &value) {
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front())))
                value.remove_prefix(1);
            while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
                value.remove_suffix(1);
        }

        KeyStore::Key128 DecryptEcb(const KeyStore::Key128 &key, const KeyStore::Key128 &input) {
            auto mutableKey{key};
            auto mutableInput{input};
            KeyStore::Key128 output{};
            AesCipher cipher(mutableKey, MBEDTLS_CIPHER_AES_128_ECB);
            cipher.Decrypt(output.data(), mutableInput.data(), mutableInput.size());
            return output;
        }
    }

    KeyStore::KeyStore(const std::string &rootPath) {
        vfs::OsFileSystem root(rootPath);
        if (root.FileExists("title.keys"))
            ReadPairs(root.OpenFile("title.keys"), &KeyStore::PopulateTitleKeys);
        if (root.FileExists("prod.keys"))
            ReadPairs(root.OpenFile("prod.keys"), &KeyStore::PopulateKeys);

        // Newer generations may be represented by source material in prod.keys rather
        // than precomputed master/key-area/title KEKs. Derive what can be derived.
        DeriveMissingKeys();
    }

    void KeyStore::ReadPairs(const std::shared_ptr<vfs::Backing> &backing, ReadPairsCallback callback) {
        std::vector<char> fileContent(backing->size);
        backing->Read(span(fileContent));

        size_t lineStart{};
        while (lineStart < fileContent.size()) {
            size_t lineEnd{lineStart};
            while (lineEnd < fileContent.size() && fileContent[lineEnd] != '\n')
                ++lineEnd;

            std::string_view line(fileContent.data() + lineStart, lineEnd - lineStart);
            Trim(line);
            if (!line.empty() && line.front() != '#') {
                auto separator{line.find('=')};
                if (separator != std::string_view::npos) {
                    auto key{line.substr(0, separator)};
                    auto value{line.substr(separator + 1)};
                    Trim(key);
                    Trim(value);
                    if (!key.empty() && !value.empty())
                        (this->*callback)(key, value);
                }
            }

            lineStart = lineEnd + 1;
        }
    }

    void KeyStore::PopulateTitleKeys(std::string_view keyName, std::string_view value) {
        if (!IsHex(keyName, 32) || !IsHex(value, 32))
            return;
        Key128 key{util::HexStringToArray<16>(keyName)};
        Key128 valueArray{util::HexStringToArray<16>(value)};
        titleKeys.emplace(key, valueArray);
    }

    void KeyStore::PopulateTitleKey(Key128 keyName, Key128 value) {
        if (!titleKeys.contains(keyName))
            titleKeys.emplace(keyName, value);
    }

    void KeyStore::PopulateKeys(std::string_view keyName, std::string_view value) {
        std::string normalized{keyName};
        std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        keyName = normalized;

        {
            auto it{key256Names.find(keyName)};
            if (it != key256Names.end()) {
                if (!IsHex(value, 64))
                    return;
                it->second = util::HexStringToArray<32>(value);
                return;
            }
        }

        {
            auto it{key128Names.find(keyName)};
            if (it != key128Names.end()) {
                if (!IsHex(value, 32))
                    return;
                it->second = util::HexStringToArray<16>(value);
                return;
            }
        }

        if (keyName.size() > 2) {
            auto it{indexedKey128Names.find(keyName.substr(0, keyName.size() - 2))};
            if (it != indexedKey128Names.end()) {
                auto suffix{keyName.substr(it->first.size())};
                if (!IsHex(suffix, 2) || !IsHex(value, 32))
                    return;
                size_t index{std::stoul(std::string(suffix), nullptr, 16)};
                if (index >= it->second.size())
                    return;
                it->second[index] = util::HexStringToArray<16>(value);
            }
        }
    }

    void KeyStore::DeriveMissingKeys() {
        // Master-key generations 6+ are derived from the generation-specific master
        // KEK source and the shared master_key_source. The key material is supplied
        // by the user's own prod.keys; no key material is embedded in Strato.
        if (masterKeySource) {
            for (size_t generation{6}; generation < masterKeys.size(); ++generation) {
                if (masterKeys[generation])
                    continue;

                std::optional<Key128> derivedMaster;
                const size_t tsecIndex{std::min<size_t>(generation, 8) - 6};
                if (tsecRootKeys[tsecIndex] && masterKekSources[generation]) {
                    auto masterKek{DecryptEcb(*tsecRootKeys[tsecIndex], *masterKekSources[generation])};
                    derivedMaster = DecryptEcb(masterKek, *masterKeySource);
                } else if (marikoKek && marikoMasterKekSources[generation]) {
                    auto masterKek{DecryptEcb(*marikoKek, *marikoMasterKekSources[generation])};
                    derivedMaster = DecryptEcb(masterKek, *masterKeySource);
                }

                if (derivedMaster)
                    masterKeys[generation] = *derivedMaster;
            }
        }

        // Derive missing key-area keys and title KEKs for every generation with a
        // master key. Preserve explicitly supplied values.
        for (size_t generation{}; generation < masterKeys.size(); ++generation) {
            if (!masterKeys[generation])
                continue;

            if (aesKekGenerationSource && aesKeyGenerationSource) {
                auto kek{DecryptEcb(*masterKeys[generation], *aesKekGenerationSource)};

                auto deriveAreaKey = [&](const std::optional<Key128> &source, std::optional<Key128> &destination) {
                    if (!source || destination)
                        return;
                    auto areaKey{DecryptEcb(kek, *source)};
                    destination = DecryptEcb(areaKey, *aesKeyGenerationSource);
                };

                deriveAreaKey(areaKeyApplicationSource, areaKeyApplication[generation]);
                deriveAreaKey(areaKeyOceanSource, areaKeyOcean[generation]);
                deriveAreaKey(areaKeySystemSource, areaKeySystem[generation]);
            }

            if (titleKekSource && !titleKek[generation])
                titleKek[generation] = DecryptEcb(*masterKeys[generation], *titleKekSource);
        }
    }
}
