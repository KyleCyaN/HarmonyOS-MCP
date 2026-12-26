#pragma once

#include "Core/Array.h"
#include "Core/HttpClient.h"
#include "Core/Json.h"
#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

// Incremental event boundary check for long-lived HTTP responses.
size_t DocsReplyEnd(const String& body, size_t& scanned, size_t& eventStart);

// Way to the server, replaced by a fake in tests.
class DocsTransport {
public:
    virtual ~DocsTransport() = default;
    virtual HttpResult Post(const String& body, const Event* cancellation) const = 0;
};

struct DocsHit {
    String name;                        // name of the document for ReadDocument
    String content;                     // part of the document
};

struct DocsDocument {
    String name;
    String title;
    String address;                     // web page
    String content;                     // Markdown
};

struct DocsHeading {
    size_t offset = 0;                  // byte offset of the line in the content
    size_t level = 1;                   // number of '#'
    String title;
};

class DocsClient {
public:
    DocsClient(const DocsTransport* usedTransport, const Event* cancellationEvent) noexcept;   // nullptr: the real server; both must outlive the client
    bool Search(const String& query, int64_t count, Array<DocsHit>& hits, String& problem) const;
    bool ReadDocument(const String& name, DocsDocument& document, String& problem) const;
private:
    bool CallServer(const char* toolName, const JsonValue& arguments, JsonValue& results, String& problem) const;
    const DocsTransport* transport;
    const Event* cancellation;
};

// "https://developer.huawei.com/consumer/cn/doc/<group>/<page>" -> "alliance/document/cn/<group>/<page>"; other texts are returned trimmed.
String DocumentNameOf(const String& nameOrAddress);
Array<DocsHeading> FindHeadings(const String& content);          // lines "# text" to "###### text" outside of ``` blocks

}  // namespace HarmonyMcp
