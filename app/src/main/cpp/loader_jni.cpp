// SPDX-License-Identifier: MPL-2.0
// Copyright © 2020 Skyline Team and Contributors (https://github.com/skyline-emu/)

#include <android/log.h>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <set>
#include "skyline/crypto/key_store.h"
#include "skyline/vfs/nca.h"
#include "skyline/vfs/os_backing.h"
#include "skyline/vfs/os_filesystem.h"
#include "skyline/loader/nro.h"
#include "skyline/loader/nso.h"
#include "skyline/loader/nca.h"
#include "skyline/loader/xci.h"
#include "skyline/loader/nsp.h"
#include "skyline/jvm.h"

extern "C" JNIEXPORT jint JNICALL Java_org_stratoemu_strato_loader_RomFile_populate(JNIEnv *env, jobject thiz, jint jformat, jint fd, jstring appFilesPathJstring, jint systemLanguage) {
    skyline::signal::ScopedStackBlocker stackBlocker;

    skyline::loader::RomFormat format{static_cast<skyline::loader::RomFormat>(jformat)};

    try {
        auto keyStore{std::make_shared<skyline::crypto::KeyStore>(skyline::JniString(env, appFilesPathJstring))};
        std::unique_ptr<skyline::loader::Loader> loader;
        auto backing{std::make_shared<skyline::vfs::OsBacking>(fd)};

        switch (format) {
            case skyline::loader::RomFormat::NRO:
                loader = std::make_unique<skyline::loader::NroLoader>(backing);
                break;
            case skyline::loader::RomFormat::NSO:
                loader = std::make_unique<skyline::loader::NsoLoader>(backing);
                break;
            case skyline::loader::RomFormat::NCA:
                loader = std::make_unique<skyline::loader::NcaLoader>(backing, keyStore);
                break;
            case skyline::loader::RomFormat::XCI:
                loader = std::make_unique<skyline::loader::XciLoader>(backing, keyStore);
                break;
            case skyline::loader::RomFormat::NSP:
                loader = std::make_unique<skyline::loader::NspLoader>(backing, keyStore);
                break;
            default:
                return static_cast<jint>(skyline::loader::LoaderResult::ParsingError);
        }

    jclass clazz{env->GetObjectClass(thiz)};
    jfieldID applicationNameField{env->GetFieldID(clazz, "applicationName", "Ljava/lang/String;")};
    jfieldID applicationTitleIdField{env->GetFieldID(clazz, "applicationTitleId", "Ljava/lang/String;")};
    jfieldID applicationAuthorField{env->GetFieldID(clazz, "applicationAuthor", "Ljava/lang/String;")};
    jfieldID rawIconField{env->GetFieldID(clazz, "rawIcon", "[B")};
    jfieldID applicationVersionField{env->GetFieldID(clazz, "applicationVersion", "Ljava/lang/String;")};

    if (loader->nacp) {
        auto language{skyline::language::GetApplicationLanguage(static_cast<skyline::language::SystemLanguage>(systemLanguage))};
        if (((1 << static_cast<skyline::u32>(language)) & loader->nacp->supportedTitleLanguages) == 0)
            language = loader->nacp->GetFirstSupportedTitleLanguage();

        env->SetObjectField(thiz, applicationNameField, env->NewStringUTF(loader->nacp->GetApplicationName(language).c_str()));
        env->SetObjectField(thiz, applicationVersionField, env->NewStringUTF(loader->nacp->GetApplicationVersion().c_str()));
        env->SetObjectField(thiz, applicationTitleIdField, env->NewStringUTF(loader->nacp->GetSaveDataOwnerId().c_str()));
        env->SetObjectField(thiz, applicationAuthorField, env->NewStringUTF(loader->nacp->GetApplicationPublisher(language).c_str()));

        auto icon{loader->GetIcon(language)};
        jbyteArray iconByteArray{env->NewByteArray(static_cast<jsize>(icon.size()))};
        env->SetByteArrayRegion(iconByteArray, 0, static_cast<jsize>(icon.size()), reinterpret_cast<const jbyte *>(icon.data()));
        env->SetObjectField(thiz, rawIconField, iconByteArray);
    }

        return static_cast<jint>(skyline::loader::LoaderResult::Success);
    } catch (const skyline::loader::loader_exception &e) {
        return static_cast<jint>(e.error);
    } catch (const std::exception &) {
        __android_log_write(ANDROID_LOG_ERROR, "StratoRomScan", "Native metadata or key parsing failed");
        return static_cast<jint>(skyline::loader::LoaderResult::ParsingError);
    }
}

extern "C" JNIEXPORT jstring Java_org_stratoemu_strato_preference_FirmwareImportPreference_fetchFirmwareVersion(JNIEnv *env, jobject thiz, jstring systemArchivesPathJstring, jstring keysPathJstring) {
    struct SystemVersion {
        skyline::u8 major;
        skyline::u8 minor;
        skyline::u8 micro;
        skyline::u8 _pad0_;
        skyline::u8 revisionMajor;
        skyline::u8 revisionMinor;
        skyline::u8 _pad1_[2];
        skyline::u8 platformString[0x20];
        skyline::u8 versionHash[0x40];
        skyline::u8 displayVersion[0x18];
        skyline::u8 displayTitle[0x80];
    };
    static_assert(sizeof(SystemVersion) == 0x100);
    constexpr skyline::u64 systemVersionProgramId{0x0100000000000809};

    size_t scanned{};
    size_t systemVersionCandidates{};
    std::string lastError;
    std::string systemVersionError;
    try {
        auto systemArchivesFileSystem{std::make_shared<skyline::vfs::OsFileSystem>(skyline::JniString(env, systemArchivesPathJstring))};
        auto systemArchives{systemArchivesFileSystem->OpenDirectory("")};
        auto keyStore{std::make_shared<skyline::crypto::KeyStore>(skyline::JniString(env, keysPathJstring))};

        for (const auto &entry : systemArchives->Read()) {
            ++scanned;
            bool isSystemVersionCandidate{};
            try {
                auto backing{systemArchivesFileSystem->OpenFile(entry.name)};
                // Read only the NCA header first. Constructing a full NCA here
                // would decrypt every unrelated section and can fail on a newer
                // key generation before the SystemVersion archive is reached.
                auto ncaHeader{skyline::vfs::NCA(backing, keyStore, false, false)};
                if (ncaHeader.header.programId != systemVersionProgramId)
                    continue;

                // The CNMT/meta NCA shares this title ID but contains PFS0
                // metadata rather than the RomFS SystemVersion "file".
                if (ncaHeader.header.contentType == skyline::vfs::NcaContentType::Meta)
                    continue;

                ++systemVersionCandidates;
                isSystemVersionCandidate = true;
                // Header inspection consumes the backing's sequential read cursor.
                // Reopen the archive so full NCA parsing starts at byte zero.
                auto fullBacking{systemArchivesFileSystem->OpenFile(entry.name)};
                auto nca{skyline::vfs::NCA(fullBacking, keyStore)};
                if (nca.romFs == nullptr) {
                    systemVersionError = "SystemVersion NCA " + entry.name + " has no supported RomFS section. NCA content type=" + std::to_string(static_cast<unsigned>(nca.header.contentType)) + "; sections=[";
                    for (size_t i{}; i < nca.header.sectionHeaders.size(); ++i) {
                        const auto &section{nca.header.sectionHeaders[i]};
                        const auto &range{nca.header.fsEntries[i]};
                        if (range.startOffset == range.endOffset)
                            continue;
                        if (systemVersionError.back() != '[')
                            systemVersionError += "; ";
                        systemVersionError += std::to_string(i) + ":fs=" + std::to_string(static_cast<unsigned>(section.fsType)) +
                            ",hash=" + std::to_string(static_cast<unsigned>(section.hashType)) +
                            ",enc=" + std::to_string(static_cast<unsigned>(section.encryptionType)) +
                            ",gen=" + std::to_string(section.generation) +
                            ",range=" + std::to_string(range.startOffset) + "-" + std::to_string(range.endOffset);
                    }
                    systemVersionError += "].";
                    continue;
                }

                auto controlRomFs{std::make_shared<skyline::vfs::RomFileSystem>(nca.romFs)};
                auto file{controlRomFs->OpenFile("file")};
                SystemVersion systemVersion{};
                file->Read<SystemVersion>(systemVersion);
                const auto *version{reinterpret_cast<const char *>(systemVersion.displayVersion)};
                const auto length{strnlen(version, sizeof(systemVersion.displayVersion))};
                if (length == 0 || length == sizeof(systemVersion.displayVersion)) {
                    lastError = "SystemVersion NCA was decrypted, but its displayVersion field is empty or invalid.";
                    continue;
                }
                return env->NewStringUTF(std::string(version, length).c_str());
            } catch (const std::exception &e) {
                auto message{std::string(entry.name) + ": " + e.what()};
                if (isSystemVersionCandidate)
                    systemVersionError = "SystemVersion candidate could not be decrypted/read: " + message;
                else
                    lastError = message;
                __android_log_print(ANDROID_LOG_WARN, "StratoFirmware", "Firmware NCA rejected %s: %s", entry.name.c_str(), e.what());
            } catch (...) {
                auto message{std::string(entry.name) + ": unknown native error"};
                if (isSystemVersionCandidate)
                    systemVersionError = "SystemVersion candidate could not be decrypted/read: " + message;
                else
                    lastError = message;
                __android_log_print(ANDROID_LOG_WARN, "StratoFirmware", "Firmware NCA rejected %s: unknown native error", entry.name.c_str());
            }
        }
    } catch (const std::exception &e) {
        lastError = e.what();
        __android_log_print(ANDROID_LOG_ERROR, "StratoFirmware", "Firmware scan failed: %s", e.what());
    } catch (...) {
        lastError = "unknown native error while opening firmware directory or key files";
        __android_log_write(ANDROID_LOG_ERROR, "StratoFirmware", "Firmware scan failed: unknown native error");
    }

    std::string diagnostic{"ERROR: Firmware scan found " + std::to_string(scanned) + " NCA files; SystemVersion matches: " + std::to_string(systemVersionCandidates) + "."};
    if (!systemVersionError.empty())
        diagnostic += " SystemVersion failure: " + systemVersionError;
    else if (!lastError.empty())
        diagnostic += " Last unrelated NCA failure: " + lastError;
    else if (scanned == 0)
        diagnostic += " The selected directory is empty.";
    else if (systemVersionCandidates == 0)
        diagnostic += " None of the NCAs had program ID 0100000000000809; this may be the wrong firmware package or a key/header-decryption problem.";
    return env->NewStringUTF(diagnostic.c_str());
}

extern "C" JNIEXPORT jstring JNICALL Java_org_stratoemu_strato_preference_FirmwareImportPreference_fetchFirmwareVersionRecord(JNIEnv *env, jobject thiz, jstring systemArchivesPathJstring, jstring keysPathJstring) {
    struct SystemVersion {
        skyline::u8 major;
        skyline::u8 minor;
        skyline::u8 micro;
        skyline::u8 _pad0_;
        skyline::u8 revisionMajor;
        skyline::u8 revisionMinor;
        skyline::u8 _pad1_[2];
        skyline::u8 platformString[0x20];
        skyline::u8 versionHash[0x40];
        skyline::u8 displayVersion[0x18];
        skyline::u8 displayTitle[0x80];
    };
    static_assert(sizeof(SystemVersion) == 0x100);

    try {
        constexpr skyline::u64 systemVersionProgramId{0x0100000000000809};
        auto systemArchivesFileSystem{std::make_shared<skyline::vfs::OsFileSystem>(skyline::JniString(env, systemArchivesPathJstring))};
        auto systemArchives{systemArchivesFileSystem->OpenDirectory("")};
        auto keyStore{std::make_shared<skyline::crypto::KeyStore>(skyline::JniString(env, keysPathJstring))};

        constexpr char hexDigits[]{"0123456789abcdef"};
        for (const auto &entry : systemArchives->Read()) {
            auto backing{systemArchivesFileSystem->OpenFile(entry.name)};
            auto nca{skyline::vfs::NCA(backing, keyStore)};
            if (nca.header.programId == systemVersionProgramId && nca.romFs != nullptr) {
                auto controlRomFs{std::make_shared<skyline::vfs::RomFileSystem>(nca.romFs)};
                auto file{controlRomFs->OpenFile("file")};
                SystemVersion systemVersion{};
                file->Read<SystemVersion>(systemVersion);
                const auto *bytes{reinterpret_cast<const skyline::u8 *>(&systemVersion)};
                std::string encoded;
                encoded.reserve(sizeof(SystemVersion) * 2);
                for (size_t i{}; i < sizeof(SystemVersion); ++i) {
                    encoded.push_back(hexDigits[bytes[i] >> 4]);
                    encoded.push_back(hexDigits[bytes[i] & 0xF]);
                }
                return env->NewStringUTF(encoded.c_str());
            }
        }
    } catch (const std::exception &e) {
        __android_log_print(ANDROID_LOG_ERROR, "StratoFirmware", "Could not read firmware version record: %s", e.what());
    } catch (...) {
        __android_log_write(ANDROID_LOG_ERROR, "StratoFirmware", "Unknown error reading firmware version record");
    }
    return env->NewStringUTF("");
}

std::vector<skyline::u8> decodeBfttfFont(const std::shared_ptr<skyline::vfs::Backing> bfttfFile){
    constexpr skyline::u32 fontKey{0x06186249};
    constexpr skyline::u32 BFTTFMagic{0x18029a7f};

    auto firstBytes{bfttfFile->Read<skyline::u32>()};
    auto firstBytesXor{firstBytes ^ fontKey};

    if (firstBytesXor == BFTTFMagic) {
        constexpr size_t initialOffset{8};
        std::vector<skyline::u8> font(bfttfFile->size - initialOffset);

        for (size_t offset = initialOffset; offset < bfttfFile->size; offset += 4) {
            skyline::u32 decodedData{bfttfFile->Read<skyline::u32>(offset) ^ fontKey};

            font[offset - 8] = static_cast<skyline::u8>(decodedData >> 0);
            font[offset - 7] = static_cast<skyline::u8>(decodedData >> 8);
            font[offset - 6] = static_cast<skyline::u8>(decodedData >> 16);
            font[offset - 5] = static_cast<skyline::u8>(decodedData >> 24);
        }

        return font;
    }
    return {};
}

extern "C" JNIEXPORT void Java_org_stratoemu_strato_preference_FirmwareImportPreference_extractFonts(JNIEnv *env, jobject thiz, jstring systemArchivesPathJstring, jstring keysPathJstring, jstring fontsPath) {
    try {
    // Fonts are stored in the following NCAs
    // 0x0100000000000810 -> "FontNintendoExtended"
    // 0x0100000000000811 -> "FontStandard"
    // 0x0100000000000812 -> "FontKorean"
    // 0x0100000000000813 -> "FontChineseTraditional"
    // 0x0100000000000814 -> "FontChineseSimplified"

    constexpr skyline::u64 firstFontProgramId{0x0100000000000810};
    constexpr skyline::u64 lastFontProgramId{0x0100000000000814};

    const std::map<std::string, std::string> sharedFontFilenameDictionary = {
        {"nintendo_ext_003.bfttf", "FontNintendoExtended"},
        {"nintendo_ext2_003.bfttf", "FontNintendoExtended2"},
        {"nintendo_udsg-r_std_003.bfttf", "FontStandard"},
        {"nintendo_udsg-r_ko_003.bfttf", "FontKorean"},
        {"nintendo_udjxh-db_zh-tw_003.bfttf", "FontChineseTraditional"},
        {"nintendo_udsg-r_org_zh-cn_003.bfttf", "FontChineseSimplified"},
        {"nintendo_udsg-r_ext_zh-cn_003.bfttf", "FontExtendedChineseSimplified"}
    };

    auto fontsFileSystem{std::make_shared<skyline::vfs::OsFileSystem>(skyline::JniString(env, fontsPath))};
    auto systemArchivesFileSystem{std::make_shared<skyline::vfs::OsFileSystem>(skyline::JniString(env, systemArchivesPathJstring))};
    auto systemArchives{systemArchivesFileSystem->OpenDirectory("")};
    auto keyStore{std::make_shared<skyline::crypto::KeyStore>(skyline::JniString(env, keysPathJstring))};

    for (const auto &entry : systemArchives->Read()) {
        std::shared_ptr<skyline::vfs::Backing> backing{systemArchivesFileSystem->OpenFile(entry.name)};
        auto nca{skyline::vfs::NCA(backing, keyStore)};

        if (nca.header.programId >= firstFontProgramId && nca.header.programId <= lastFontProgramId && nca.romFs != nullptr) {
            auto controlRomFs{std::make_shared<skyline::vfs::RomFileSystem>(nca.romFs)};

            for (auto fileEntry = controlRomFs->fileMap.begin(); fileEntry != controlRomFs->fileMap.end(); fileEntry++) {
                auto fileName{fileEntry->first};
                auto bfttfFile{controlRomFs->OpenFile(fileName)};

                auto decodedFont{decodeBfttfFont(bfttfFile)};
                if (decodedFont.empty())
                    continue;

                auto ttfFileName{sharedFontFilenameDictionary.at(fileName) + ".ttf"};
                if (fontsFileSystem->FileExists(ttfFileName))
                    fontsFileSystem->DeleteFile(ttfFileName);

                fontsFileSystem->CreateFile(ttfFileName, decodedFont.size());
                std::shared_ptr<skyline::vfs::Backing> ttfFile{fontsFileSystem->OpenFile(ttfFileName, {true, true, false})};

                ttfFile->Write(decodedFont);
            }
        }
    }

    } catch (const std::exception &e) {
        __android_log_print(ANDROID_LOG_ERROR, "StratoFirmware", "Font extraction failed: %s", e.what());
    } catch (...) {
        __android_log_write(ANDROID_LOG_ERROR, "StratoFirmware", "Unknown error extracting firmware fonts");
    }
}


namespace {
    std::shared_ptr<skyline::vfs::FileSystem> OpenProgramExeFs(JNIEnv *env, jint format, jint fd, jstring keysPath) {
        auto keyStore{std::make_shared<skyline::crypto::KeyStore>(skyline::JniString(env, keysPath))};
        auto backing{std::make_shared<skyline::vfs::OsBacking>(fd)};
        if (format == static_cast<jint>(skyline::loader::RomFormat::NSP)) {
            skyline::loader::NspLoader loader(backing, keyStore);
            return loader.GetExeFs();
        }
        if (format == static_cast<jint>(skyline::loader::RomFormat::XCI)) {
            skyline::loader::XciLoader loader(backing, keyStore);
            return loader.GetExeFs();
        }
        return nullptr;
    }

    bool IsSafeExeFsName(const std::string &name) {
        return !name.empty() && name != "." && name != ".." &&
            name.find('/') == std::string::npos && name.find('\\') == std::string::npos;
    }
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_stratoemu_strato_loader_ExeFsExporter_listFiles(JNIEnv *env, jobject, jint format, jint fd, jstring keysPath) {
    try {
        auto exefs{OpenProgramExeFs(env, format, fd, keysPath)};
        if (!exefs)
            return nullptr;
        auto directory{exefs->OpenDirectory("", {false, true})};
        auto entries{directory->Read()};
        std::vector<std::string> names;
        for (const auto &entry : entries) {
            if (entry.type == skyline::vfs::Directory::EntryType::File && IsSafeExeFsName(entry.name))
                names.push_back(entry.name);
        }
        jclass stringClass{env->FindClass("java/lang/String")};
        jobjectArray result{env->NewObjectArray(static_cast<jsize>(names.size()), stringClass, nullptr)};
        for (size_t i{}; i < names.size(); ++i)
            env->SetObjectArrayElement(result, static_cast<jsize>(i), env->NewStringUTF(names[i].c_str()));
        return result;
    } catch (const std::exception &e) {
        __android_log_print(ANDROID_LOG_ERROR, "StratoExeFS", "Could not list ExeFS: %s", e.what());
        return nullptr;
    } catch (...) {
        __android_log_write(ANDROID_LOG_ERROR, "StratoExeFS", "Could not list ExeFS: unknown native error");
        return nullptr;
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_stratoemu_strato_loader_ExeFsExporter_extractFiles(JNIEnv *env, jobject, jint format, jint fd, jstring keysPath, jobjectArray selectedNames, jstring outputPath) {
    try {
        auto exefs{OpenProgramExeFs(env, format, fd, keysPath)};
        if (!exefs)
            return JNI_FALSE;
        auto directory{exefs->OpenDirectory("", {false, true})};
        auto entries{directory->Read()};
        std::set<std::string> available;
        for (const auto &entry : entries)
            if (entry.type == skyline::vfs::Directory::EntryType::File && IsSafeExeFsName(entry.name))
                available.insert(entry.name);

        const std::filesystem::path outputDir{skyline::JniString(env, outputPath)};
        std::filesystem::create_directories(outputDir);
        std::vector<skyline::u8> buffer(1024 * 1024);
        const jsize count{env->GetArrayLength(selectedNames)};
        for (jsize i{}; i < count; ++i) {
            auto nameString{static_cast<jstring>(env->GetObjectArrayElement(selectedNames, i))};
            const std::string name{skyline::JniString(env, nameString)};
            env->DeleteLocalRef(nameString);
            if (!IsSafeExeFsName(name) || !available.contains(name))
                return JNI_FALSE;

            auto file{exefs->OpenFile(name)};
            std::ofstream output(outputDir / name, std::ios::binary | std::ios::trunc);
            if (!output)
                return JNI_FALSE;
            size_t offset{};
            while (offset < file->size) {
                const size_t amount{std::min(buffer.size(), file->size - offset)};
                file->Read(skyline::span<skyline::u8>{buffer.data(), amount}, offset);
                output.write(reinterpret_cast<const char *>(buffer.data()), static_cast<std::streamsize>(amount));
                if (!output)
                    return JNI_FALSE;
                offset += amount;
            }
        }
        return JNI_TRUE;
    } catch (const std::exception &e) {
        __android_log_print(ANDROID_LOG_ERROR, "StratoExeFS", "ExeFS extraction failed: %s", e.what());
        return JNI_FALSE;
    } catch (...) {
        __android_log_write(ANDROID_LOG_ERROR, "StratoExeFS", "ExeFS extraction failed: unknown native error");
        return JNI_FALSE;
    }
}
