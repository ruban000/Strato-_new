// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright © 2023 Strato Team and Contributors (https://github.com/strato-emu/)

#include <atomic>
#include <chrono>
#include <mutex>
#include <fstream>
#include <string_view>
#include <utility>
#include <pthread.h>
#include <thread>
#include <common/base.h>
#include <common/circular_queue.h>
#include <android/log.h>
#include <common/format.h>
#include <fmt/compile.h>
#include "logger.h"

namespace skyline {
    constexpr size_t PrefixLength{8}; //!< The length of the prefix "emu-cpp-"
    constexpr size_t MaxThreadNameLength{16}; //!< The maximum length of a thread name

    /**
     * @brief The logging context for the current thread
     */
    thread_local struct ThreadLogContext {
        /**
         * @brief The shared storage for the thread name and log tag
         */
        std::array<char, PrefixLength + MaxThreadNameLength> threadNameStorage{"emu-cpp-unk"};

        /**
         * @returns A span of the thread name
         */
        constexpr std::span<char> GetThreadName() {
            return {threadNameStorage.begin() + PrefixLength, threadNameStorage.end()};
        }

        /**
         * @return A span of the log tag
         */
        constexpr std::span<char> GetLogTag() {
            return {threadNameStorage.begin(), threadNameStorage.end()};
        }
    } threadContext;

    using LogLevel = AsyncLogger::LogLevel;

    using clock = std::chrono::steady_clock;
    using microseconds = std::chrono::microseconds;
    using log_time_point = std::chrono::time_point<clock>;

    struct LogMessage {
        LogLevel level; //!< The level of the log message
        const char *function; //!< The name of the function that pushed this message
        std::string str; //!< The log message string
        log_time_point time; //!< The time when the message was pushed
        ThreadLogContext *threadContext; //!< The context for the thread that pushed this message

        LogMessage(LogLevel level, const char *function, std::string &&str, log_time_point time, ThreadLogContext *threadContext)
            : level(level), function(function), str(std::move(str)), time(time), threadContext(threadContext) {}

        // Disable copy constructor to prevent copying the string
        LogMessage(const LogMessage &) = delete;

        // Disable copy assignment to prevent copying the string
        LogMessage &operator=(const LogMessage &) = delete;

        LogMessage(LogMessage &&) = default;

        LogMessage &operator=(LogMessage &&) = default;
    };

    /**
     * @brief The implementation class of the logger, holds instance data and the writer thread
     */
    class AsyncLogger::Impl {
        std::mutex fileMutex; //!< Synchronizes write operations to the log file
        std::ofstream logFile; //!< An output stream to the full log file
        std::ofstream gpuLogFile; //!< Compact shareable GPU diagnostics
        size_t gpuLogBytes{};
        bool gpuLogTruncated{};
        size_t gpuTraceCount{};
        size_t gpuWarningCount{};
        size_t gpuErrorCount{};
        static constexpr size_t GpuLogMaxBytes{128 * 1024};
        log_time_point start; //!< A time point when the logger was started, used as the base for all log timestamps
        std::atomic<log_time_point> stop; //!< A time point when the logger was stopped, used by the writer thread to know when to stop

        LogLevel currentLevel; //!< The minimum level of logs to write
        CircularQueue<LogMessage> messageQueue{AsyncLogger::LogQueueSize}; //!< The queue where all log messages are sent

        std::atomic<bool> running{true}; //!< If the logger thread should continue running
        std::thread thread; //!< The thread that handles writing log entries from the logger queue

      public:
        /**
         * @brief Constructs an empty instance that does not write any logs
         */
        Impl() noexcept : currentLevel(LogLevel::Disabled) {}

        /**
         * @brief Constructs an instance that writes logs to the file at the given path
         */
        Impl(AsyncLogger::LogLevel level, const std::filesystem::path &path) : currentLevel(level) {
            start = clock::now();
            std::filesystem::create_directories(path.parent_path());
            logFile.open(path, std::ios::trunc);
            gpuLogFile.open(path.parent_path() / "emulation_gpu.log", std::ios::trunc);
            if (gpuLogFile.is_open()) {
                constexpr std::string_view header{
                    "Strato dictionary-compressed GPU diagnostic log\n"
                    "Replace each token with its dictionary entry to decode.\n"
                    "~0~=GPU trace: | ~1~=WARNING | ~2~=ERROR | ~3~=INFO | ~4~=DEBUG | "
                    "~5~=Vulkan | ~6~=render-pass | ~7~=submission | ~8~=Maxwell3D | "
                    "~9~=GPFIFO | ~a~=pushbuffer | ~b~=Binder | ~c~=Buffer | "
                    "~d~=first | ~e~=completed | ~f~=starting | ~g~=queued | "
                    "~h~=entered | ~i~=received | ~j~=prepared | ~k~=processing | "
                    "~l~=constant buffer | ~m~=draw active | ~n~=true | ~o~=false | "
                    "~p~=slot | ~q~=status | ~r~=frame | ~s~=worker | ~t~=command | "
                    "~u~=engine | ~v~=graphics | ~w~=image | ~x~=queue | ~y~=success | ~z~=failed\n\n"};
                gpuLogFile << header;
                gpuLogBytes = header.size();
            }
            thread = std::thread{&Impl::WriterThread, this};
        }

        /**
         * @brief Finalizes the logger and flushes all pending logs
         * @param wait If the function should wait for the writer thread to exit
         */
        void Finalize(bool wait = false) {
            stop.store(clock::now(), std::memory_order_release);
            running.store(false, std::memory_order_release);
            if (wait)
                thread.join();

            std::scoped_lock lock{fileMutex};
            logFile.close();
            if (gpuLogFile.is_open())
                gpuLogFile.close();
        }

        /**
         * @brief The function that runs on the writer thread, polls the queue for new messages and writes them out
         */
        void WriterThread() {
            pthread_setname_np(pthread_self(), "Sky-Logger");

            while (running.load(std::memory_order_acquire)) {
                auto message{messageQueue.Pop()};
                Write(message);
            }

            log_time_point stopTime = stop.load(std::memory_order_acquire);
            // Write out remaining messages in the queue up to the stop time
            while (!messageQueue.Empty()) {
                auto message{messageQueue.Pop()};
                Write(message);

                if (message.time > stopTime)
                    break;
            }
            if (gpuLogFile.is_open()) {
                std::scoped_lock lock{fileMutex};
                gpuLogFile << "\n===== GPU DIAGNOSTIC SUMMARY =====\n"
                           << "GPU trace entries: " << gpuTraceCount << "\n"
                           << "Warnings: " << gpuWarningCount << "\n"
                           << "Errors: " << gpuErrorCount << "\n"
                           << "Full log: emulation.log\n";
                gpuLogFile.flush();
            }
        }

        /**
         * @brief Pushes a log message into the queue
         */
        void Push(LogMessage &&message) {
            messageQueue.Push(std::move(message));
        }

        /**
         * @return Whether the message with the given log level should be written
         */
        bool CheckLogLevel(AsyncLogger::LogLevel level) {
            return level >= currentLevel;
        }

        /**
         * @brief Writes a message to the log file and logcat
         */
        void Write(LogMessage &message) {
            // Prefix the function name to the message
            if (message.function)
                message.str = fmt::format(FMT_COMPILE("{}: {}"), message.function, message.str);

            WriteAndroid(message);
            WriteFile(message);
            WriteGpuFile(message);
        }

      private:
        void WriteAndroid(const LogMessage &message) {
            constexpr std::array<int, 5> androidLevel{
                ANDROID_LOG_VERBOSE,
                ANDROID_LOG_DEBUG,
                ANDROID_LOG_INFO,
                ANDROID_LOG_WARN,
                ANDROID_LOG_ERROR,
            }; // The LogLevel as Android NDK log level

            __android_log_write(androidLevel[static_cast<u32>(message.level)], message.threadContext->GetLogTag().data(), message.str.c_str());
        }

        void WriteFile(const LogMessage &message) {
            constexpr std::array<const char *, 5> levelTag{
                "VERBOSE",
                "DEBUG",
                "INFO",
                "WARNING",
                "ERROR",
            };

            std::scoped_lock lock{fileMutex};

            // LEVEL__ | ______TIME | ____THREAD_____ | MESSAGE
            logFile << fmt::format(
                "{:7} | {:>10} | {:^15} | {}\n",
                levelTag[static_cast<u32>(message.level)],
                duration_cast<microseconds>(message.time - start).count(),
                message.threadContext->GetThreadName().data(),
                message.str
            );
            logFile.flush();
        }
        
        // Keep a compact, upload-friendly file beside the complete emulator log.
        // Retain every GPU trace and all warnings/errors, with a hard size limit.
        void WriteGpuFile(const LogMessage &message) {
            if (!gpuLogFile.is_open() || gpuLogTruncated)
                return;
            if (message.level < LogLevel::Warning && message.str.find("GPU trace:") == std::string::npos)
                return;

            constexpr std::array<const char *, 5> levelTag{"VERBOSE", "DEBUG", "INFO", "WARNING", "ERROR"};
            std::scoped_lock lock{fileMutex};
            if (message.str.find("GPU trace:") != std::string::npos)
                ++gpuTraceCount;
            if (message.level == LogLevel::Warning)
                ++gpuWarningCount;
            if (message.level == LogLevel::Error)
                ++gpuErrorCount;
            auto line{fmt::format("{:7} | {:>10} | {:^15} | {}\n",
                levelTag[static_cast<u32>(message.level)],
                duration_cast<microseconds>(message.time - start).count(),
                message.threadContext->GetThreadName().data(), message.str)};

            // Replace recurring diagnostic vocabulary with short dictionary tokens.
            // The dictionary is written once in the file header; no external decoder is needed.
            static constexpr std::array<std::pair<std::string_view, std::string_view>, 36> dictionary{{
                {"GPU trace:", "~0~"}, {"WARNING", "~1~"}, {"ERROR", "~2~"}, {"INFO", "~3~"},
                {"DEBUG", "~4~"}, {"Vulkan", "~5~"}, {"render-pass", "~6~"}, {"submission", "~7~"},
                {"Maxwell3D", "~8~"}, {"GPFIFO", "~9~"}, {"pushbuffer", "~a~"}, {"Binder", "~b~"},
                {"Buffer", "~c~"}, {"first", "~d~"}, {"completed", "~e~"}, {"starting", "~f~"},
                {"queued", "~g~"}, {"entered", "~h~"}, {"received", "~i~"}, {"prepared", "~j~"},
                {"processing", "~k~"}, {"constant buffer", "~l~"}, {"draw active", "~m~"},
                {"true", "~n~"}, {"false", "~o~"}, {"slot", "~p~"}, {"status", "~q~"},
                {"frame", "~r~"}, {"worker", "~s~"}, {"command", "~t~"}, {"engine", "~u~"},
                {"graphics", "~v~"}, {"image", "~w~"}, {"queue", "~x~"}, {"success", "~y~"},
                {"failed", "~z~"}
            }};
            for (const auto &[word, token] : dictionary) {
                size_t position{};
                while ((position = line.find(word, position)) != std::string::npos) {
                    line.replace(position, word.size(), token);
                    position += token.size();
                }
            }
            if (gpuLogBytes + line.size() > GpuLogMaxBytes) {
                constexpr std::string_view marker{"\n[GPU diagnostic log truncated at 128 KiB]\n"};
                gpuLogFile << marker;
                gpuLogFile.flush();
                gpuLogTruncated = true;
                return;
            }
            gpuLogFile << line;
            gpuLogFile.flush();
            gpuLogBytes += line.size();
        }
    };

    AsyncLogger::Impl impl{};

    void AsyncLogger::Initialize(LogLevel level, const std::filesystem::path &path) {
        std::construct_at(&impl, level, path);
        UpdateTag(); // Update the tag for the calling thread
    }

    void AsyncLogger::Finalize(bool wait) {
        impl.Finalize(wait);
        std::destroy_at(&impl);
    }

    void AsyncLogger::UpdateTag() {
        pthread_getname_np(pthread_self(), threadContext.GetThreadName().data(), MaxThreadNameLength);
    }

    bool AsyncLogger::CheckLogLevel(LogLevel level) {
        return impl.CheckLogLevel(level);
    }

    void AsyncLogger::LogAsync(LogLevel level, std::string &&str, const char *function) {
        impl.Push(LogMessage{
            level,
            function,
            std::move(str),
            clock::now(),
            &threadContext
        });
    }

    void AsyncLogger::LogSync(LogLevel level, std::string &&str, const char *function) {
        auto message = LogMessage{
            level,
            function,
            std::move(str),
            clock::now(),
            &threadContext
        };
        impl.Write(message);
    }
}
