#include "Adapters/DocsClient.h"

namespace HarmonyMcp {

namespace {

const char* const serverAddress = "https://connect-api.cloud.huawei.com/api/developerknowledge/mcp";
const uint32_t serverTimeoutMilliseconds = 30000;
const size_t maximumAnswerBytes = 16777216;
const size_t maximumReportBytes = 500;

class RealTransport : public DocsTransport {
public:
    HttpResult Post(const String& body, const Event* cancellation) const override {
        return PostJson(String(serverAddress), body, serverTimeoutMilliseconds, maximumAnswerBytes, cancellation);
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
    if (content == nullptr || !content->IsArray()) {
        return String();
    }
    return content->ItemAt(0).GetText(String("text"));
}

// Picks the JSON text of an answer: the body itself or the payload of a data line.
String AnswerTextOf(const String& body) {
    size_t textStart = 0;
    while (textStart < body.Length() && (body[textStart] == ' ' || body[textStart] == '\t'
        || body[textStart] == '\r' || body[textStart] == '\n')) {
        ++textStart;
    }
    if (textStart < body.Length() && body[textStart] == '{') {
        return body;
    }
    String answer;
    size_t position = 0;
    while (position <= body.Length()) {
        size_t lineEnd = position;
        while (lineEnd < body.Length() && body[lineEnd] != '\n') {
            ++lineEnd;
        }
        const String line = body.Substring(position, lineEnd - position);
        if (line.StartsWith(String("data:"))) {
            answer = line.Substring(String("data:").Length()).Trim();
        }
        if (lineEnd >= body.Length()) {
            break;
        }
        position = lineEnd + 1;
    }
    return answer;
}

}  // namespace

DocsClient::DocsClient(const DocsTransport* usedTransport, const Event* cancellationEvent) noexcept
    : transport(usedTransport), cancellation(cancellationEvent) {
}

bool DocsClient::CallServer(const char* toolName, const JsonValue& arguments, JsonValue& results, String& problem) const {
    JsonValue request = JsonValue::NewObject();
    request.SetText(String("jsonrpc"), String("2.0"));
    request.SetInteger(String("id"), 1);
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
    const String answerText = AnswerTextOf(answer.body);
    JsonValue envelope;
    JsonParseError parseError;
    if (!ParseJson(answerText, envelope, parseError) || !envelope.IsObject()) {
        problem = String("The document server sent an answer that cannot be read.");
        return false;
    }
    const JsonValue* errorMember = envelope.Find(String("error"));
    if (errorMember != nullptr && errorMember->IsObject()) {
        problem = String("The document server reported: ") + errorMember->GetText(String("message"));
        return false;
    }
    const JsonValue* resultMember = envelope.Find(String("result"));
    if (resultMember == nullptr || !resultMember->IsObject()) {
        problem = String("The document server sent an answer that cannot be read.");
        return false;
    }
    const JsonValue& result = *resultMember;
    if (result.GetBoolean(String("isError"), false)) {
        problem = String("The document server reported: ") + CutText(FirstContentText(result), maximumReportBytes);
        return false;
    }
    JsonValue data;
    const JsonValue* structured = result.Find(String("structuredContent"));
    if (structured != nullptr && structured->IsObject()) {
        data = *structured;
    } else {
        JsonParseError dataError;
        if (!ParseJson(FirstContentText(result), data, dataError)) {
            problem = String("The document server sent an answer that cannot be read.");
            return false;
        }
    }
    const int64_t code = data.GetInteger(String("code"), 0);
    if (code != 0) {
        problem = String("The document server reported: ") + data.GetText(String("message"));
        return false;
    }
    const JsonValue* resultList = data.Find(String("resultList"));
    if (resultList != nullptr && resultList->IsArray()) {
        results = *resultList;
    } else {
        results = JsonValue::NewArray();
    }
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
        if (name.IsEmpty()) {
            continue;
        }
        DocsHit hit;
        hit.name = name;
        hit.content = item.GetText(String("content"));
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
    DocsDocument found;
    found.name = item.GetText(String("name"));
    found.title = item.GetText(String("title"));
    found.address = item.GetText(String("uri"));
    found.content = item.GetText(String("content"));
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
