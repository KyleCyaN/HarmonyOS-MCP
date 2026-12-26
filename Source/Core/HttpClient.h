#pragma once

#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

struct HttpResult {
    bool succeeded = false;             // an answer with the status 200 was read completely
    uint32_t statusCode = 0;            // 0: no answer
    String body;
    String problem;                     // text for the user, empty on success
};

// A nonzero return marks the end of a complete reply in a streaming response.
using HttpReplyEnd = size_t (*)(const String& body, size_t& scanned, size_t& eventStart);

// Sends a JSON text with POST and reads the answer. Uses the proxy settings of Windows. Follows no redirects to other hosts.
HttpResult PostJson(const String& url, const String& body, uint32_t timeoutMilliseconds, size_t maximumBytes, const Event* cancellation,
                    HttpReplyEnd replyEnd = nullptr);

}  // namespace HarmonyMcp
