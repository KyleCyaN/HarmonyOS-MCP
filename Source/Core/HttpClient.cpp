#include "Core/HttpClient.h"

#include <windows.h>
#include <winhttp.h>

#include <limits.h>
#include <string.h>

#include "Core/WideString.h"

namespace HarmonyMcp {

namespace {

class InternetHandle {
public:
    explicit InternetHandle(HINTERNET value) noexcept : handle(value) {}
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
    ~InternetHandle() {
        if (handle != nullptr) {
            WinHttpCloseHandle(handle);
        }
    }
    HINTERNET Value() const noexcept {
        return handle;
    }
private:
    HINTERNET handle;
};

String DescribeWinHttpError(DWORD errorNumber) {
    switch (errorNumber) {
    case ERROR_WINHTTP_TIMEOUT:
        return String("the connection timed out");
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        return String("the name of the server is unknown");
    case ERROR_WINHTTP_CANNOT_CONNECT:
        return String("no connection");
    case ERROR_WINHTTP_SECURE_FAILURE:
        return String("the certificate of the server is not valid");
    default:
        return String::Format("error %lu", static_cast<unsigned long>(errorNumber));
    }
}

HttpResult Failure(const String& problem) {
    HttpResult result;
    result.problem = problem;
    return result;
}

}  // namespace

HttpResult PostJson(const String& url, const String& body, uint32_t timeoutMilliseconds, size_t maximumBytes, const Event* cancellation,
                    HttpReplyEnd replyEnd) {
    const uint64_t deadline = GetTickCount64() + timeoutMilliseconds;
    if (cancellation && cancellation->IsSignaled()) {
        return Failure("The operation was cancelled.");
    }
    if (url.Length() > static_cast<size_t>(INT_MAX)) {
        return Failure(String("The address is not valid: ") + url);
    }
    const WideString wideUrl(url);
    const DWORD wideLength = static_cast<DWORD>(wideUrl.Length());
    URL_COMPONENTS components;
    memset(&components, 0, sizeof(components));
    components.dwStructSize = sizeof(components);
    components.dwHostNameLength = static_cast<DWORD>(-1);
    components.dwUrlPathLength = static_cast<DWORD>(-1);
    components.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wideUrl.Data(), wideLength, 0, &components)) {
        return Failure(String("The address is not valid: ") + url);
    }
    const bool secure = components.nScheme == INTERNET_SCHEME_HTTPS;
    if (!secure && components.nScheme != INTERNET_SCHEME_HTTP) {
        return Failure(String("The address is not valid: ") + url);
    }
    const String host = WideToUtf8(components.lpszHostName, static_cast<size_t>(components.dwHostNameLength));
    String path = WideToUtf8(components.lpszUrlPath, static_cast<size_t>(components.dwUrlPathLength));
    if (components.dwExtraInfoLength > 0 && components.lpszExtraInfo != nullptr) {
        path.Append(WideToUtf8(components.lpszExtraInfo, static_cast<size_t>(components.dwExtraInfoLength)));
    }
    const WideString wideHost(host);
    const WideString widePath(path);

    const InternetHandle session(WinHttpOpen(L"harmonyos-mcp", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (session.Value() == nullptr) {
        return Failure(String("The server could not be reached: ") + DescribeWinHttpError(GetLastError()));
    }
    WinHttpSetTimeouts(session.Value(), 10000, 10000, static_cast<int>(timeoutMilliseconds), static_cast<int>(timeoutMilliseconds));
    const InternetHandle connection(WinHttpConnect(session.Value(), wideHost.Data(),
        static_cast<INTERNET_PORT>(components.nPort), 0));
    if (connection.Value() == nullptr) {
        return Failure(String("The server could not be reached: ") + DescribeWinHttpError(GetLastError()));
    }
    const InternetHandle request(WinHttpOpenRequest(connection.Value(), L"POST", widePath.Data(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0));
    if (request.Value() == nullptr) {
        return Failure(String("The server could not be reached: ") + DescribeWinHttpError(GetLastError()));
    }
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!WinHttpSetOption(request.Value(), WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy))) {
        return Failure("Could not disable HTTP redirects.");
    }
    const auto prepare = [&]() {
        const uint64_t now = GetTickCount64();
        if ((cancellation && cancellation->IsSignaled()) || now >= deadline) {
            return false;
        }
        const int remaining = static_cast<int>(deadline - now);
        const int connectionLimit = remaining < 10000 ? remaining : 10000;
        return WinHttpSetTimeouts(request.Value(), connectionLimit, connectionLimit, remaining, remaining) != FALSE;
    };
    const auto interrupted = [&]() {
        return Failure(cancellation && cancellation->IsSignaled() ? "The operation was cancelled." :
            "The HTTP request timed out or its timeout could not be set.");
    };

    const wchar_t* const headers = L"Content-Type: application/json\r\nAccept: application/json, text/event-stream\r\n";
    if (body.Length() > static_cast<size_t>(INT_MAX)) {
        return Failure(String("The request is too large."));
    }
    const DWORD bodyLength = static_cast<DWORD>(body.Length());
    if (!prepare()) {
        return interrupted();
    }
    if (!WinHttpSendRequest(request.Value(), headers, static_cast<DWORD>(-1L),
        const_cast<char*>(body.Data()), bodyLength, bodyLength, 0)) {
        return Failure(String("The server could not be reached: ") + DescribeWinHttpError(GetLastError()));
    }
    if (!prepare()) {
        return interrupted();
    }
    if (!WinHttpReceiveResponse(request.Value(), nullptr)) {
        return Failure(String("The server could not be reached: ") + DescribeWinHttpError(GetLastError()));
    }
    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(request.Value(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        return Failure(String("The server could not be reached: ") + DescribeWinHttpError(GetLastError()));
    }

    HttpResult result;
    result.statusCode = static_cast<uint32_t>(statusCode);
    size_t scanned = 0;
    size_t eventStart = 0;
    for (;;) {
        if (!prepare()) {
            return interrupted();
        }
        char buffer[16384];
        DWORD bytesRead = 0;
        if (!WinHttpReadData(request.Value(), buffer, sizeof(buffer), &bytesRead)) {
            return Failure(String("The server could not be reached: ") + DescribeWinHttpError(GetLastError()));
        }
        if (GetTickCount64() >= deadline || (cancellation && cancellation->IsSignaled())) {
            return interrupted();
        }
        if (bytesRead == 0) {
            break;
        }
        if (result.body.Length() + bytesRead > maximumBytes) {
            return Failure(String("The answer of the server is too large."));
        }
        result.body.Append(buffer, bytesRead);
        if (replyEnd && statusCode == 200) {
            const size_t end = replyEnd(result.body, scanned, eventStart);
            if (end && end <= result.body.Length()) {
                result.body = result.body.Substring(0, end);
                break;
            }
        }
    }
    if (statusCode != 200) {
        result.problem = String::Format("The server answered with status %lu.", static_cast<unsigned long>(statusCode));
        return result;
    }
    result.succeeded = true;
    return result;
}

}  // namespace HarmonyMcp
