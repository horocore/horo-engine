#include "WorkspaceLivePipe.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Horo::Application::Internal {
    namespace WorkspaceLiveErrors {
        const ErrorCodeDescriptor Unavailable{.domain = ErrorDomainId{"horo.workspace.local"},
                                              .code = ErrorCode{"workspace.local.unavailable"},
                                              .defaultSeverity = ErrorSeverity::Error,
                                              .summary = "The live Workspace connection is unavailable."};
        const ErrorCodeDescriptor InvalidMessage{.domain = ErrorDomainId{"horo.workspace.local"},
                                                 .code = ErrorCode{"workspace.local.invalid_message"},
                                                 .defaultSeverity = ErrorSeverity::Error,
                                                 .summary = "The live Workspace message or session token is invalid."};
        const ErrorCodeDescriptor Rejected{.domain = ErrorDomainId{"horo.workspace.local"},
                                           .code = ErrorCode{"workspace.local.request_rejected"},
                                           .defaultSeverity = ErrorSeverity::Error,
                                           .summary =
                                               "The live Editor rejected the workspace request. Check the Workspace Commands panel."};
    }  // namespace WorkspaceLiveErrors

    namespace {
        using WorkspaceLiveErrors::InvalidMessage;
        using WorkspaceLiveErrors::Unavailable;
#if defined(_WIN32)
        /** @brief Synthesizes only private local pipe names from exactly one displayed session token. */
        std::optional<std::wstring> PipeName(const std::string_view token) {
            if (token.size() != WorkspaceLivePipe::TokenLength || !std::ranges::all_of(token, [](char value) {
                return std::string_view{"0123456789abcdef"}.find(value) != std::string_view::npos;
            }))
                return std::nullopt;
            return L"\\\\.\\pipe\\horo-workspace-" + std::wstring{token.begin(), token.end()};
        }

        /** @brief Supplies a single-user DACL, independent of a process's default pipe access list. */
        struct PipeSecurity final {
            SECURITY_DESCRIPTOR descriptor{};
            alignas(ACL) std::array<std::byte, sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE> accessList{};
            SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};

            bool Initialize() {
                HANDLE token{};
                if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
                    return false;
                alignas(TOKEN_USER) std::array<std::byte, sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE> storage;
                DWORD written{};
                const auto loaded = GetTokenInformation(token, TokenUser, storage.data(), static_cast<DWORD>(storage.size()), &written);
                CloseHandle(token);
                if (!loaded)
                    return false;
                const auto sid = reinterpret_cast<TOKEN_USER *>(storage.data())->User.Sid;
                auto *acl = reinterpret_cast<ACL *>(accessList.data());
                return InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) &&
                       InitializeAcl(acl, static_cast<DWORD>(accessList.size()), ACL_REVISION) &&
                       AddAccessAllowedAce(acl, ACL_REVISION, FILE_GENERIC_READ | FILE_GENERIC_WRITE, sid) &&
                       SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) &&
                       SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED);
            }
        };
#endif
    }  // namespace

    bool WorkspaceLivePipe::Supported() noexcept {
#if defined(_WIN32)
        return true;
#else
        return false;
#endif
    }

    WorkspaceLivePipe::WorkspaceLivePipe(void *handle, const bool listener) noexcept
        : handle_(handle), listener_(listener), connected_(!listener) {}

    WorkspaceLivePipe::WorkspaceLivePipe(WorkspaceLivePipe &&other) noexcept
        : handle_(std::exchange(other.handle_, nullptr)), listener_(other.listener_), connected_(other.connected_) {}

    WorkspaceLivePipe::~WorkspaceLivePipe() {
#if defined(_WIN32)
        if (handle_)
            CloseHandle(handle_);
#endif
    }

    Result<WorkspaceLivePipe> WorkspaceLivePipe::Listen(const std::string_view token) {
        using Output = Result<WorkspaceLivePipe>;
#if defined(_WIN32)
        const auto name = PipeName(token);
        if (!name)
            return Output::Failure(MakeError(InvalidMessage));
        PipeSecurity security;
        if (!security.Initialize())
            return Output::Failure(MakeError(Unavailable));
        const auto pipe = CreateNamedPipeW(name->c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                           PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                           MaximumMessageBytes, MaximumMessageBytes, 0, &security.attributes);
        if (pipe != INVALID_HANDLE_VALUE)
            return Output::Success(WorkspaceLivePipe{pipe, true});
#else
        static_cast<void>(token);
#endif
        return Output::Failure(MakeError(Unavailable));
    }

    Result<WorkspaceLivePipe> WorkspaceLivePipe::Connect(const std::string_view token) {
        using Output = Result<WorkspaceLivePipe>;
#if defined(_WIN32)
        const auto name = PipeName(token);
        if (!name)
            return Output::Failure(MakeError(InvalidMessage));
        const auto pipe = CreateFileW(name->c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                      SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            WorkspaceLivePipe connection{pipe, false};
            DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
            if (SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr))
                return Output::Success(std::move(connection));
        }
#else
        static_cast<void>(token);
#endif
        return Output::Failure(MakeError(Unavailable));
    }

    Result<std::optional<std::string>> WorkspaceLivePipe::Receive() {
        using Output = Result<std::optional<std::string>>;
#if defined(_WIN32)
        if (listener_ && !connected_) {
            if (!ConnectNamedPipe(handle_, nullptr)) {
                const auto error = GetLastError();
                if (error == ERROR_PIPE_LISTENING)
                    return Output::Success(std::nullopt);
                if (error != ERROR_PIPE_CONNECTED)
                    return Output::Failure(MakeError(Unavailable));
            }
            connected_ = true;
        }
        std::array<char, MaximumMessageBytes> buffer;
        DWORD count{};
        if (ReadFile(handle_, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr)) {
            if (count == 0)
                return Output::Failure(MakeError(InvalidMessage));
            return Output::Success(std::string{buffer.data(), count});
        }
        const auto error = GetLastError();
        if (error == ERROR_NO_DATA)
            return Output::Success(std::nullopt);
        if (listener_ && error == ERROR_PIPE_LISTENING) {
            connected_ = false;
            return Output::Success(std::nullopt);
        }
        if (error == ERROR_MORE_DATA)
            return Output::Failure(MakeError(InvalidMessage));
#endif
        return Output::Failure(MakeError(Unavailable));
    }

    Result<void> WorkspaceLivePipe::Send(const std::string_view message) {
        if (message.empty() || message.size() > MaximumMessageBytes)
            return Result<void>::Failure(MakeError(InvalidMessage));
#if defined(_WIN32)
        DWORD written{};
        if (connected_ && WriteFile(handle_, message.data(), static_cast<DWORD>(message.size()), &written, nullptr) &&
            written == message.size())
            return Result<void>::Success();
#endif
        return Result<void>::Failure(MakeError(Unavailable));
    }

    void WorkspaceLivePipe::DropPeer() noexcept {
#if defined(_WIN32)
        if (listener_ && handle_) {
            DisconnectNamedPipe(handle_);
            connected_ = !ConnectNamedPipe(handle_, nullptr) && GetLastError() == ERROR_PIPE_CONNECTED;
        }
#endif
    }
}  // namespace Horo::Application::Internal
