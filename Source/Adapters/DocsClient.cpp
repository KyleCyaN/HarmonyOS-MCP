#include "Adapters/DocsClient.h"

namespace HarmonyMcp {

namespace {

const char* const serverAddress = "https://connect-api.cloud.huawei.com/api/developerknowledge/mcp";
const uint32_t serverTimeoutMilliseconds = 30000;
const size_t maximumAnswerBytes = 16777216;
const size_t maximumReportBytes = 500;
const int64_t requestId = 1;
const char* const invalidAnswer = "The document server sent an invalid or mismatched response.";

class RealTransport : public DocsTransport {
public:
    HttpResult Post(const String& body, const Event* cancellation) const override {
        return PostJson(String(serverAddress), body, serverTimeoutMilliseconds, maximumAnswerBytes, cancellation, DocsReplyEnd);
    }
};

String CutText(const String& text, size_t maximumBytes) {
    if (text.Length() <= maximumBytes) {
        return text;
    }
    // Step back to the start of a UTF-8 character.
    size_t end = maximumBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    return text.Substring(0, end);
}

String FirstContentText(const JsonValue& result) {
    const JsonValue* content = result.Find(String("content"));
    if (content == nullptr || !content->IsArray() || content->ItemAt(0).GetText("type") != "text") {
        return String();
    }
    return content->ItemAt(0).GetText(String("text"));
}

// One POST carries one call. A stream may also include notifications and replies to other requests.
bool CollectReply(const String& text, JsonValue& reply) {
    JsonValue message;
    JsonParseError error;
    if (!ParseJson(text, message, error) || message.GetText("jsonrpc") != "2.0") {
        return false;
    }
    const JsonValue* id = message.Find("id");
    if (message.Find("method")) {
        return !message.GetText("method").IsEmpty() && !message.Find("error") && !message.Find("result");
    }
    if (!id || (!id->IsInteger() && !id->IsText())) {
        return false;
    }
    if (!id->IsInteger() || id->AsInteger() != requestId) {
        return true;
    }
    if (!reply.IsNull() || (message.Find("result") != nullptr) == (message.Find("error") != nullptr)) {
        return false;
    }
    reply = Move(message);
    return true;
}

bool ReadReply(const String& body, JsonValue& reply) {
    const size_t start = body.StartsWith("\xEF\xBB\xBF") ? 3 : 0;
    size_t textStart = start;
    while (textStart < body.Length() && (body[textStart] == ' ' || body[textStart] == '\t'
        || body[textStart] == '\r' || body[textStart] == '\n')) {
        ++textStart;
    }
    if (textStart < body.Length() && body[textStart] == '{') {
        return CollectReply(body.Substring(textStart), reply) && reply.IsObject();
    }
    // SSE joins the data fields of one event with line feeds. Accept LF, CRLF and CR.
    String payload;
    size_t position = start;
    while (position < body.Length()) {
        size_t lineEnd = position;
        while (lineEnd < body.Length() && body[lineEnd] != '\n' && body[lineEnd] != '\r') {
            ++lineEnd;
        }
        const String line = body.Substring(position, lineEnd - position);
        if (line.IsEmpty()) {
            if (!payload.IsEmpty() && payload != "[DONE]" && !CollectReply(payload, reply)) {
                return false;
            }
            payload.Clear();
        } else if (line == "data" || line.StartsWith("data:")) {
            if (!payload.IsEmpty()) {
                payload.AppendCharacter('\n');
            }
            payload.Append(line.Substring(line.StartsWith("data: ") ? 6 : 5));
        }
        position = lineEnd + 1;
        if (position < body.Length() && body[lineEnd] == '\r' && body[position] == '\n') {
            ++position;
        }
    }
    return (payload.IsEmpty() || payload == "[DONE]" || CollectReply(payload, reply)) && reply.IsObject();
}

bool ServerProblem(const String& message, String& problem) {
    problem = message.IsEmpty() ? String(invalidAnswer) :
        String("The document server reported: ") + CutText(message, maximumReportBytes);
    return false;
}

}  // namespace

size_t DocsReplyEnd(const String& body, size_t& scanned, size_t& eventStart) {
    // Scan each byte once. Ignore heartbeats and unrelated replies until a
    // complete event contains our request ID. Plain JSON still ends at EOF.
    const size_t first = body.StartsWith("\xEF\xBB\xBF") ? 3 : 0;
    if (first < body.Length() && body[first] == '{') {
        return 0;
    }
    size_t matchedEnd = 0;
    for (; scanned < body.Length(); ++scanned) {
        const char ch = body[scanned];
        if (ch != '\r' && ch != '\n') {
            continue;
        }
        size_t previous = scanned;
        if (ch == '\n' && previous > 0 && body[previous - 1] == '\r') {
            --previous;
        }
        if (previous <= eventStart || (body[previous - 1] != '\r' && body[previous - 1] != '\n')) {
            continue;
        }
        const size_t end = scanned + ((ch == '\r' && scanned + 1 < body.Length() && body[scanned + 1] == '\n') ? 2 : 1);
        if (!matchedEnd) {
            JsonValue reply;
            if (ReadReply(body.Substring(eventStart, end - eventStart), reply)) {
                matchedEnd = end;
            }
        } else {
            // Keep complete events already buffered so ReadReply can reject conflicting replies.
            matchedEnd = end;
        }
        eventStart = end;
    }
    return matchedEnd;
}

DocsClient::DocsClient(const DocsTransport* usedTransport, const Event* cancellationEvent) noexcept
    : transport(usedTransport), cancellation(cancellationEvent) {
}

bool DocsClient::CallServer(const char* toolName, const JsonValue& arguments, JsonValue& results, String& problem) const {
    JsonValue request = JsonValue::NewObject();
    request.SetText(String("jsonrpc"), String("2.0"));
    request.SetInteger(String("id"), requestId);
    request.SetText(String("method"), String("tools/call"));
    JsonValue parameters = JsonValue::NewObject();
    parameters.SetText(String("name"), String(toolName));
    parameters.Set(String("arguments"), arguments);
    request.Set(String("params"), Move(parameters));

    const DocsTransport* usedTransport = transport;
    if (usedTransport == nullptr) {
        static const RealTransport realTransport;
        usedTransport = &realTransport;
    }
    const HttpResult answer = usedTransport->Post(request.Serialize(), cancellation);
    if (!answer.succeeded) {
        problem = answer.problem;
        return false;
    }
    JsonValue envelope;
    if (!ReadReply(answer.body, envelope)) {
        problem = invalidAnswer;
        return false;
    }
    const JsonValue* errorMember = envelope.Find(String("error"));
    if (errorMember) {
        return ServerProblem(errorMember->GetText("message"), problem);
    }
    const JsonValue* resultMember = envelope.Find(String("result"));
    if (resultMember == nullptr || !resultMember->IsObject()) {
        problem = invalidAnswer;
        return false;
    }
    const JsonValue& result = *resultMember;
    const JsonValue* isError = result.Find("isError");
    if (isError && isError->Kind() != JsonKind::Boolean) {
        problem = invalidAnswer;
        return false;
    }
    if (result.GetBoolean(String("isError"), false)) {
        return ServerProblem(FirstContentText(result), problem);
    }
    JsonValue parsed;
    const JsonValue* data = result.Find("structuredContent");
    if (!data) {
        JsonParseError dataError;
        if (!ParseJson(FirstContentText(result), parsed, dataError)) {
            problem = invalidAnswer;
            return false;
        }
        data = &parsed;
    }
    const JsonValue* code = data->Find("code");
    if (!data->IsObject() || (code && !code->IsInteger())) {
        problem = invalidAnswer;
        return false;
    }
    if (code && code->AsInteger() != 0) {
        return ServerProblem(data->GetText("message"), problem);
    }
    const JsonValue* resultList = data->Find("resultList");
    if (!resultList || !resultList->IsArray()) {
        problem = invalidAnswer;
        return false;
    }
    results = *resultList;
    return true;
}

bool DocsClient::Search(const String& query, int64_t count, Array<DocsHit>& hits, String& problem) const {
    JsonValue searchRequest = JsonValue::NewObject();
    searchRequest.SetText(String("query"), query);
    searchRequest.SetInteger(String("topK"), count);
    JsonValue arguments = JsonValue::NewObject();
    arguments.Set(String("SearchDocumentsReq"), Move(searchRequest));
    JsonValue results;
    if (!CallServer("searchDocuments", arguments, results, problem)) {
        return false;
    }
    Array<DocsHit> foundHits;
    for (size_t i = 0; i < results.Count(); ++i) {
        const JsonValue& item = results.ItemAt(i);
        const String name = item.GetText(String("parent"));
        const JsonValue* content = item.Find("content");
        if (name.Trim().IsEmpty() || !content || !content->IsText()) {
            problem = invalidAnswer;
            return false;
        }
        DocsHit hit;
        hit.name = name;
        hit.content = content->AsText();
        foundHits.Push(Move(hit));
    }
    hits = Move(foundHits);
    return true;
}

bool DocsClient::ReadDocument(const String& name, DocsDocument& document, String& problem) const {
    JsonValue names = JsonValue::NewArray();
    names.Push(JsonValue::FromText(name));
    JsonValue readRequest = JsonValue::NewObject();
    readRequest.Set(String("names"), Move(names));
    JsonValue arguments = JsonValue::NewObject();
    arguments.Set(String("GetDocumentsByIdRequest"), Move(readRequest));
    JsonValue results;
    if (!CallServer("getDocumentsById", arguments, results, problem)) {
        return false;
    }
    if (results.Count() == 0) {
        problem = String("No document has this name: ") + name + String(". Use a name from docs_search.");
        return false;
    }
    const JsonValue& item = results.ItemAt(0);
    const JsonValue* content = item.Find("content");
    if (results.Count() != 1 || item.GetText("name") != name || !content || !content->IsText() ||
        (item.Find("title") && !item.Find("title")->IsText()) || (item.Find("uri") && !item.Find("uri")->IsText())) {
        problem = invalidAnswer;
        return false;
    }
    DocsDocument found;
    found.name = item.GetText(String("name"));
    found.title = item.GetText(String("title"));
    found.address = item.GetText(String("uri"));
    found.content = content->AsText();
    document = Move(found);
    return true;
}

String DocumentNameOf(const String& nameOrAddress) {
    const String trimmed = nameOrAddress.Trim();
    const String prefix("https://developer.huawei.com/consumer/");
    if (!trimmed.StartsWith(prefix)) {
        return trimmed;
    }
    String rest = trimmed.Substring(prefix.Length());
    const size_t questionMark = rest.IndexOf(String("?"));
    if (questionMark != String::notFound) {
        rest = rest.Substring(0, questionMark);
    }
    const size_t hash = rest.IndexOf(String("#"));
    if (hash != String::notFound) {
        rest = rest.Substring(0, hash);
    }
    if (rest.EndsWith(String("/"))) {
        rest = rest.Substring(0, rest.Length() - 1);
    }
    const size_t docStart = rest.IndexOf(String("/doc/"));
    if (docStart == String::notFound || docStart == 0) {
        return trimmed;
    }
    const String language = rest.Substring(0, docStart);
    const String page = rest.Substring(docStart + String("/doc/").Length());
    if (language.IsEmpty() || page.IsEmpty()) {
        return trimmed;
    }
    return String("alliance/document/") + language + String("/") + page;
}

Array<DocsHeading> FindHeadings(const String& content) {
    Array<DocsHeading> headings;
    bool insideBlock = false;
    size_t position = 0;
    while (position < content.Length()) {
        size_t lineEnd = position;
        while (lineEnd < content.Length() && content[lineEnd] != '\n') {
            ++lineEnd;
        }
        const String line = content.Substring(position, lineEnd - position);
        const String trimmed = line.Trim();
        if (trimmed.StartsWith(String("```"))) {
            insideBlock = !insideBlock;
        } else if (!insideBlock) {
            size_t level = 0;
            while (level < trimmed.Length() && level < 6 && trimmed[level] == '#') {
                ++level;
            }
            if (level >= 1 && level < trimmed.Length() && trimmed[level] == ' ') {
                DocsHeading heading;
                heading.offset = position;
                heading.level = level;
                heading.title = trimmed.Substring(level + 1).Trim();
                headings.Push(Move(heading));
            }
        }
        position = lineEnd + 1;
    }
    return headings;
}

}  // namespace HarmonyMcp
