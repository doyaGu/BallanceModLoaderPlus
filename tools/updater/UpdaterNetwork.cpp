#include "UpdaterNetwork.h"

#include <Windows.h>
#include <winhttp.h>

#include <array>
#include <atomic>
#include <chrono>
#include <string>
#include <memory>
#include <utility>

#include "UpdaterPaths.h"

namespace bmlupdater {
    namespace {
        struct Handle {
            HINTERNET value{};
            ~Handle() {
                if (value) {
                    WinHttpCloseHandle(value);
                }
            }
            operator HINTERNET() const { return value; }
        };

        Result LastErrorResult(const char *prefix, DWORD error = GetLastError()) {
            return Result::Failure(std::string(prefix) + " (WinHTTP error " + std::to_string(error) + ")");
        }

        using Clock = std::chrono::steady_clock;

        Result DeadlineExceeded() {
            return Result::Failure("HTTP request exceeded its total deadline");
        }

#ifdef BML_UPDATER_NETWORK_TEST
        constexpr auto NetworkTimeout = std::chrono::milliseconds(900);
        constexpr auto ProxyMode = WINHTTP_ACCESS_TYPE_NO_PROXY;
#else
        constexpr auto NetworkTimeout = std::chrono::minutes(10);
        constexpr auto ProxyMode = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
#endif

        struct CallbackState {
            HANDLE Completed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            std::atomic<DWORD> Error{ERROR_SUCCESS};
            std::atomic<DWORD> BytesRead{0};
            std::array<char, 64 * 1024> Buffer{};

            ~CallbackState() {
                if (Completed)
                    CloseHandle(Completed);
            }
        };

        struct AsyncRequest {
            Handle Request;
            std::unique_ptr<CallbackState> State = std::make_unique<CallbackState>();
            bool Armed = false;

            ~AsyncRequest() {
                // Closing the request can deliver callbacks after cancellation.
                // Hand the buffer and event to the final HANDLE_CLOSING callback
                // before Request closes, without waiting past the deadline.
                if (Armed)
                    State.release();
            }

            bool RegisterCallback() {
                if (!State->Completed)
                    return false;
                DWORD_PTR context = reinterpret_cast<DWORD_PTR>(State.get());
                if (!WinHttpSetOption(Request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)))
                    return false;
                constexpr DWORD flags = WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS |
                                        WINHTTP_CALLBACK_FLAG_HANDLES;
                Armed = WinHttpSetStatusCallback(Request, &OnStatus, flags, 0) !=
                    WINHTTP_INVALID_STATUS_CALLBACK;
                return Armed;
            }

            template <class Submit>
            Result RunUntil(Clock::time_point deadline, const char *failure, Submit submit) {
                if (Clock::now() >= deadline)
                    return DeadlineExceeded();
                State->Error.store(ERROR_SUCCESS);
                State->BytesRead.store(0);
                if (!submit()) {
                    const DWORD error = GetLastError();
                    if (error != ERROR_IO_PENDING)
                        return LastErrorResult(failure, error);
                }
                const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
                if (remaining.count() <= 0)
                    return DeadlineExceeded();
                const DWORD wait = WaitForSingleObject(State->Completed, static_cast<DWORD>(remaining.count()));
                if (wait == WAIT_TIMEOUT || Clock::now() >= deadline)
                    return DeadlineExceeded();
                if (wait != WAIT_OBJECT_0)
                    return LastErrorResult(failure);
                const DWORD error = State->Error.load();
                return error == ERROR_SUCCESS ? Result::Success() : LastErrorResult(failure, error);
            }

        private:
            static void CALLBACK OnStatus(HINTERNET, DWORD_PTR context, DWORD status,
                                          void *information, DWORD length) {
                auto *operation = reinterpret_cast<CallbackState *>(context);
                if (!operation)
                    return;
                switch (status) {
                case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
                    delete operation;
                    return;
                case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                    operation->Error.store(static_cast<const WINHTTP_ASYNC_RESULT *>(information)->dwError);
                    break;
                case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
                    operation->BytesRead.store(length);
                    break;
                case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
                case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
                    break;
                default:
                    return;
                }
                SetEvent(operation->Completed);
            }
        };

        Result OpenHttpsGetRequest(const std::wstring &url,
                                   Handle &session,
                                   Handle &connect,
                                   AsyncRequest &operation, Clock::time_point deadline) {
            auto &request = operation.Request;
            URL_COMPONENTSW parts{};
            parts.dwStructSize = sizeof(parts);
            parts.dwSchemeLength = static_cast<DWORD>(-1);
            parts.dwHostNameLength = static_cast<DWORD>(-1);
            parts.dwUrlPathLength = static_cast<DWORD>(-1);
            parts.dwExtraInfoLength = static_cast<DWORD>(-1);
            if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts)) {
                return LastErrorResult("Unable to parse URL");
            }
            std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
            DWORD flags = WINHTTP_FLAG_SECURE;
#ifdef BML_UPDATER_NETWORK_TEST
            // Only the standalone regression probe can use a plain loopback server.
            if (host != L"127.0.0.1")
                return Result::Failure("Test requests must use loopback");
            if (parts.nScheme == INTERNET_SCHEME_HTTP)
                flags = 0;
            else
#endif
            if (parts.nScheme != INTERNET_SCHEME_HTTPS)
                return Result::Failure("Updater remote sources must use HTTPS");

            session.value = WinHttpOpen(L"BMLPlusUpdater/1.0", ProxyMode, WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
            if (!session) {
                return LastErrorResult("Unable to open WinHTTP session");
            }

            if (!WinHttpSetTimeouts(session, 10000, 10000, 30000, 30000))
                return LastErrorResult("Unable to configure HTTP timeouts");

            connect.value = WinHttpConnect(session, host.c_str(), parts.nPort, 0);
            if (!connect) {
                return LastErrorResult("Unable to connect");
            }

            std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
            if (parts.dwExtraInfoLength > 0) {
                path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
            }
            request.value = WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
            if (!request) {
                return LastErrorResult("Unable to open HTTP request");
            }

            DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
            if (!WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect)))
                return LastErrorResult("Unable to enforce HTTPS redirects");

            if (!operation.RegisterCallback())
                return LastErrorResult("Unable to initialize asynchronous HTTP request");
            auto sent = operation.RunUntil(deadline, "Unable to send HTTP request", [&] {
                return WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                          WINHTTP_NO_REQUEST_DATA, 0, 0,
                                          reinterpret_cast<DWORD_PTR>(operation.State.get()));
            });
            if (!sent.ok)
                return sent;
            auto received = operation.RunUntil(deadline, "Unable to receive HTTP headers", [&] {
                return WinHttpReceiveResponse(request, nullptr);
            });
            if (!received.ok)
                return received;

            DWORD status = 0;
            DWORD statusSize = sizeof(status);
            if (!WinHttpQueryHeaders(request,
                                     WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX,
                                     &status,
                                     &statusSize,
                                     WINHTTP_NO_HEADER_INDEX)) {
                return LastErrorResult("Unable to read HTTP status");
            }
            if (status != 200) {
                return Result::Failure("HTTP GET failed with status " + std::to_string(status));
            }
            return Result::Success();
        }

        template <class Sink>
        Result ReadResponse(const std::wstring &url, Sink sink) {
            const auto deadline = Clock::now() + NetworkTimeout;
            Handle session, connection;
            AsyncRequest request;
            auto &buffer = request.State->Buffer;
            auto opened = OpenHttpsGetRequest(url, session, connection, request, deadline);
            if (!opened.ok)
                return opened;
            uint64_t total = 0;
            for (;;) {
                auto received = request.RunUntil(deadline, "Unable to read HTTP response data", [&] {
                    return WinHttpReadData(request.Request, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr);
                });
                if (!received.ok)
                    return received;
                const DWORD read = request.State->BytesRead.load();
                if (!read)
                    return Result::Success();
                total += read;
                auto result = sink(buffer.data(), read, total);
                if (!result.ok)
                    return result;
            }
        }

        struct DownloadFile {
            std::wstring Path;
            HANDLE File = INVALID_HANDLE_VALUE;
            ~DownloadFile() {
                if (File != INVALID_HANDLE_VALUE)
                    CloseHandle(File);
                if (!Path.empty())
                    DeleteFileW(Path.c_str());
            }
        };
    } // namespace

    Result HttpGetUtf8(const std::wstring &url, std::string &body) {
        body.clear();
        std::string response;
        auto result = ReadResponse(url, [&](const char *data, DWORD read, uint64_t) {
            response.append(data, read);
            return Result::Success();
        });
        if (result.ok)
            body = std::move(response);
        return result;
    }

    Result HttpDownloadFile(const std::wstring &url, const std::wstring &destination,
                            ProgressCallback progress) {
        if (!CreateDirectories(ParentPath(destination)))
            return Result::Failure("Unable to prepare download destination");
        static std::atomic<uint64_t> sequence{0};
        const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
        auto temporary = destination + L".download-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(ticks) + L"-" + std::to_wstring(sequence.fetch_add(1));
        DownloadFile download;
        download.File = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        if (download.File == INVALID_HANDLE_VALUE)
            return LastErrorResult("Unable to create download file");
        download.Path = std::move(temporary);
        auto result = ReadResponse(url, [&](const char *data, DWORD read, uint64_t total) {
            DWORD written = 0;
            if (!WriteFile(download.File, data, read, &written, nullptr) || written != read)
                return LastErrorResult("Unable to write download file");
            if (progress)
                progress("downloaded " + std::to_string(total) + " bytes");
            return Result::Success();
        });
        if (!result.ok)
            return result;
        if (!FlushFileBuffers(download.File))
            return LastErrorResult("Unable to flush download file");
        const bool closed = CloseHandle(download.File) != FALSE;
        download.File = INVALID_HANDLE_VALUE;
        if (!closed || !MoveFileExW(download.Path.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING))
            return LastErrorResult("Unable to publish downloaded file");
        download.Path.clear();
        return Result::Success("download complete");
    }
} // namespace bmlupdater
