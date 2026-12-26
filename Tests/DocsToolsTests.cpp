#include "TestFramework.h"

#include "Adapters/DocsClient.h"
#include "App/Configuration.h"
#include "Core/HttpClient.h"
#include "Core/Json.h"
#include "Core/String.h"
#include "ToolTestSupport.h"
#include "Tools/DocsTools.h"

namespace HarmonyMcp {

namespace {

// Answers from the knowledge server, replaced by a fake in tests.
class FakeTransport : public DocsTransport {
public:
    HttpResult Post(const String& body, const Event* cancellation) const override {
        (void)cancellation;
        lastBody = body;
        HttpResult result;
        if (succeeds) {
            result.succeeded = true;
            result.statusCode = 200;
            result.body = answer;
        } else {
            result.problem = String("The server could not be reached: no connection");
        }
        return result;
    }
    String answer;
    bool succeeds = true;
    mutable String lastBody;
};

String MemberTextOf(const JsonValue& object, const char* name) {
    const JsonValue* member = object.Find(String(name));
    if (member == nullptr) {
        return String();
    }
    return member->AsText();
}

// Builds the data object with the code, the message and one result item.
JsonValue MakeSearchData(const char* name, const char* content) {
    JsonValue item = JsonValue::NewObject();
    item.SetText(String("parent"), String(name));
    item.SetText(String("content"), String(content));
    JsonValue items = JsonValue::NewArray();
    items.Push(Move(item));
    JsonValue data = JsonValue::NewObject();
    data.SetInteger(String("code"), 0);
    data.SetText(String("message"), String("ok"));
    data.Set(String("resultList"), Move(items));
    return data;
}

String WrapStructured(const JsonValue& data) {
    JsonValue result = JsonValue::NewObject();
    JsonValue contentArray = JsonValue::NewArray();
    JsonValue contentItem = JsonValue::NewObject();
    contentItem.SetText(String("type"), String("text"));
    contentItem.SetText(String("text"), data.Serialize());
    contentArray.Push(Move(contentItem));
    result.Set(String("content"), Move(contentArray));
    result.SetBoolean(String("isError"), false);
    result.Set(String("structuredContent"), data);
    JsonValue envelope = JsonValue::NewObject();
    envelope.SetText(String("jsonrpc"), String("2.0"));
    envelope.SetInteger(String("id"), 1);
    envelope.Set(String("result"), Move(result));
    return envelope.Serialize();
}

String WrapText(const JsonValue& data) {
    JsonValue result = JsonValue::NewObject();
    JsonValue contentArray = JsonValue::NewArray();
    JsonValue contentItem = JsonValue::NewObject();
    contentItem.SetText(String("type"), String("text"));
    contentItem.SetText(String("text"), data.Serialize());
    contentArray.Push(Move(contentItem));
    result.Set(String("content"), Move(contentArray));
    result.SetBoolean(String("isError"), false);
    JsonValue envelope = JsonValue::NewObject();
    envelope.SetText(String("jsonrpc"), String("2.0"));
    envelope.SetInteger(String("id"), 1);
    envelope.Set(String("result"), Move(result));
    return envelope.Serialize();
}

JsonValue MakeDocumentData(const String& content) {
    JsonValue item = JsonValue::NewObject();
    item.SetText(String("name"), String("alliance/document/cn/x/y"));
    item.SetText(String("title"), String("Title"));
    item.SetText(String("uri"), String("https://developer.huawei.com/consumer/cn/doc/x/y"));
    item.SetText(String("content"), content);
    JsonValue items = JsonValue::NewArray();
    items.Push(Move(item));
    JsonValue data = JsonValue::NewObject();
    data.SetInteger(String("code"), 0);
    data.SetText(String("message"), String("ok"));
    data.Set(String("resultList"), Move(items));
    return data;
}

}  // namespace

TEST_CASE(DocsNames) {
    CHECK_TEXT(
        DocumentNameOf(String("https://developer.huawei.com/consumer/cn/doc/harmonyos-guides/hap-package?x=1#a")).Data(),
        "alliance/document/cn/harmonyos-guides/hap-package");
    CHECK_TEXT(DocumentNameOf(String(" a/b ")).Data(), "a/b");
}

TEST_CASE(DocsHeadings) {
    const String content("# A\ntext\n```\n# no\n```\n## B\n");
    const Array<DocsHeading> headings = FindHeadings(content);
    REQUIRE(headings.Count() == 2);
    CHECK_INTEGER(headings[0].level, 1);
    CHECK_TEXT(headings[0].title.Data(), "A");
    CHECK_INTEGER(headings[1].level, 2);
    CHECK_TEXT(headings[1].title.Data(), "B");
    CHECK_INTEGER(headings[1].offset, 22);
}

TEST_CASE(DocsSearch) {
    FakeTransport fake;
    fake.answer = WrapStructured(MakeSearchData("alliance/document/cn/x/y", "part"));
    const ToolResult result = CallTool(CreateDocsSearchTool(&fake), "{\"query\":\"TextInput\",\"count\":3}", nullptr, nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger(String("count"), -1), 1);
    const JsonValue* results = data.Find(String("results"));
    REQUIRE(results != nullptr);
    REQUIRE(results->Count() == 1);
    const JsonValue& hit = results->ItemAt(0);
    CHECK_TEXT(MemberTextOf(hit, "name").Data(), "alliance/document/cn/x/y");
    CHECK_TEXT(MemberTextOf(hit, "content").Data(), "part");
    CHECK(fake.lastBody.Contains(String("\"SearchDocumentsReq\":{\"query\":\"TextInput\",\"topK\":3}")));
}

TEST_CASE(DocsSearchTextAnswer) {
    FakeTransport fake;
    fake.answer = WrapText(MakeSearchData("alliance/document/cn/x/y", "part"));
    const ToolResult result = CallTool(CreateDocsSearchTool(&fake), "{\"query\":\"TextInput\",\"count\":3}", nullptr, nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_INTEGER(data.GetInteger(String("count"), -1), 1);
}

TEST_CASE(DocsSseCollectsMatchingMultilineResponse) {
    FakeTransport fake;
    const String reply = WrapText(MakeSearchData("matching", "part"));
    const String other = WrapStructured(MakeSearchData("other", "unrelated")).Replace("\"id\":1", "\"id\":2");
    fake.answer = String("\xEF\xBB\xBF: keepalive\r\n\r\nevent: message\r\ndata: ") +
        reply.Replace(",\"result\":", ",\r\ndata:\"result\":") +
        "\r\n\r\ndata: {\"jsonrpc\":\"2.0\",\"method\":\"notifications/progress\"}\n\n"
        "data: " + other + "\r\rdata: [DONE]\r\r";
    const ToolResult result = CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button"})", nullptr, nullptr);
    REQUIRE(!result.IsError());
    const JsonValue data = DataOf(result);
    REQUIRE(data.Find("results") && data.Find("results")->Count() == 1);
    CHECK_TEXT(data.Find("results")->ItemAt(0).GetText("name").Data(), "matching");
    fake.answer = String("data: ") + other + "\n\ndata: " + reply;
    CHECK(!CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button"})", nullptr, nullptr).IsError());
    fake.answer = String("data: ") + reply + "\n\ndata: " + reply + "\n\n";
    CHECK(CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button"})", nullptr, nullptr).IsError());
}

TEST_CASE(DocsRejectsWrongIdAndMalformedSearchResults) {
    FakeTransport fake;
    const String good = WrapStructured(MakeSearchData("x/y", "part"));
    const String invalid[] = {
        good.Replace("\"id\":1", "\"id\":2"), good.Replace("\"id\":1", "\"id\":\"1\""),
        good.Replace("\"jsonrpc\":\"2.0\"", "\"jsonrpc\":\"1.0\""),
        good.Replace("\"id\":1", "\"id\":1,\"error\":null"),
        good.Replace("\"isError\":false", "\"isError\":\"false\""),
        good.Replace("\"structuredContent\":", "\"structuredContent\":null,\"unused\":"),
        R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":0}}})",
        R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":"failure","resultList":[]}}})",
        R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":0,"resultList":{}}}})",
        R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":0,"resultList":[{}]}}})",
        R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":0,"resultList":[{"parent":"x","content":3}]}}})",
        R"({"jsonrpc":"2.0","id":1,"result":{"content":[{"type":"text","text":"[]"}]}})"
    };
    for (const auto& answer : invalid) {
        fake.answer = answer;
        CHECK(CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button"})", nullptr, nullptr).IsError());
    }
    fake.answer = R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":0,"resultList":[]}}})";
    const ToolResult empty = CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button"})", nullptr, nullptr);
    REQUIRE(!empty.IsError());
    CHECK_INTEGER(DataOf(empty).GetInteger("count", -1), 0);
    fake.answer = R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":0,"resultList":[{"parent":"one","content":"a"},{"parent":"two","content":"b"}]}}})";
    const ToolResult limited = CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button","count":1})", nullptr, nullptr);
    REQUIRE(!limited.IsError());
    CHECK_INTEGER(DataOf(limited).GetInteger("count", -1), 1);
    CHECK(!TextOf(limited).Contains("two"));
}

TEST_CASE(DocsReadVerifiesReturnedDocumentIdentity) {
    FakeTransport fake;
    fake.answer = WrapStructured(MakeDocumentData("markdown"));
    const ToolResult wrong = CallTool(CreateDocsReadTool(&fake), R"({"name":"alliance/document/cn/x/z"})", nullptr, nullptr);
    CHECK(wrong.IsError());
    CHECK(!TextOf(wrong).Contains("markdown"));
    fake.answer = R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":0,"resultList":[{"name":"x/y","content":false}]}}})";
    CHECK(CallTool(CreateDocsReadTool(&fake), R"({"name":"x/y"})", nullptr, nullptr).IsError());
    fake.answer = String("event: message\ndata: ") + WrapStructured(MakeDocumentData("markdown")) + "\n\n";
    CHECK(!CallTool(CreateDocsReadTool(&fake),
        R"({"name":"https://developer.huawei.com/consumer/cn/doc/x/y"})", nullptr, nullptr).IsError());
}

TEST_CASE(DocsServerProblem) {
    FakeTransport fake;
    fake.answer = "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"bad\"}],\"isError\":true}}";
    const ToolResult result = CallTool(CreateDocsSearchTool(&fake), "{\"query\":\"TextInput\"}", nullptr, nullptr);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The document server reported: bad");
    fake.answer = R"({"jsonrpc":"2.0","id":1,"error":{"code":-32603,"message":"unavailable"}})";
    const ToolResult rpc = CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button"})", nullptr, nullptr);
    CHECK(rpc.IsError());
    CHECK_TEXT(TextOf(rpc).Data(), "The document server reported: unavailable");
    fake.answer = R"({"jsonrpc":"2.0","id":1,"result":{"structuredContent":{"code":403,"message":"denied"}}})";
    const ToolResult service = CallTool(CreateDocsSearchTool(&fake), R"({"query":"Button"})", nullptr, nullptr);
    CHECK(service.IsError());
    CHECK_TEXT(TextOf(service).Data(), "The document server reported: denied");

    FakeTransport broken;
    broken.succeeds = false;
    const ToolResult brokenResult = CallTool(CreateDocsSearchTool(&broken), "{\"query\":\"TextInput\"}", nullptr, nullptr);
    CHECK(brokenResult.IsError());
    CHECK_TEXT(TextOf(brokenResult).Data(), "The server could not be reached: no connection");
}

TEST_CASE(DocsStreamKeepsBufferedConflictingReplies) {
    const String first = "data: {\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}\n\n";
    const String complete = first + "data: {\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{}}\r\n\r\n";
    size_t scanned = 0;
    size_t start = 0;
    CHECK_INTEGER(DocsReplyEnd(complete + "data: partial", scanned, start), complete.Length());
}

TEST_CASE(DocsStreamStopsAtCompleteMatchingEvent) {
    size_t scanned = 0;
    size_t start = 0;
    String stream(": heartbeat\r\n\r\ndata: {\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{}}\r\n\r\n");
    CHECK_INTEGER(DocsReplyEnd(stream, scanned, start), 0);
    stream.Append("data: {\"jsonrpc\":\"2.0\",\r\ndata: \"id\":1,\"result\":{}}\r\n");
    CHECK_INTEGER(DocsReplyEnd(stream, scanned, start), 0);
    stream.Append("\r\n: next heartbeat");
    CHECK_INTEGER(DocsReplyEnd(stream, scanned, start), stream.IndexOf(": next heartbeat"));
}

TEST_CASE(DocsRead) {
    const char* const contentText = "# Title\nintro\n## First part\nabc\n### Deep\nx\n## Second\ndef\n";
    FakeTransport fake;
    fake.answer = WrapStructured(MakeDocumentData(contentText));
    const ToolResult result = CallTool(CreateDocsReadTool(&fake), "{\"name\":\"alliance/document/cn/x/y\"}", nullptr, nullptr);
    CHECK(!result.IsError());
    const JsonValue data = DataOf(result);
    CHECK_TEXT(MemberTextOf(data, "text").Data(), contentText);
    CHECK(data.Find(String("nextOffset")) == nullptr);

    const ToolResult headingResult = CallTool(
        CreateDocsReadTool(&fake), "{\"name\":\"alliance/document/cn/x/y\",\"heading\":\"first\"}", nullptr, nullptr);
    CHECK(!headingResult.IsError());
    const JsonValue headingData = DataOf(headingResult);
    CHECK_TEXT(MemberTextOf(headingData, "text").Data(), "## First part\nabc\n### Deep\nx\n");

    const ToolResult missingResult = CallTool(
        CreateDocsReadTool(&fake), "{\"name\":\"alliance/document/cn/x/y\",\"heading\":\"zzz\"}", nullptr, nullptr);
    CHECK(missingResult.IsError());
    CHECK(TextOf(missingResult).StartsWith(String("No heading contains this text.")));

    const ToolResult bothResult = CallTool(
        CreateDocsReadTool(&fake),
        "{\"name\":\"alliance/document/cn/x/y\",\"heading\":\"First part\",\"offset\":0}", nullptr, nullptr);
    CHECK(bothResult.IsError());
    CHECK_TEXT(TextOf(bothResult).Data(), "The offset is outside the selected section.");
    const ToolResult inside = CallTool(CreateDocsReadTool(&fake),
        R"({"name":"alliance/document/cn/x/y","heading":"First part","offset":27})", nullptr, nullptr);
    REQUIRE(!inside.IsError());
    const String part = DataOf(inside).GetText("text");
    CHECK(part.Contains("Deep"));
    CHECK(!part.Contains("Second"));
}

TEST_CASE(DocsReadParts) {
    String longText("# T\n");
    for (int i = 0; i < 300; ++i) {
        longText.Append("line of text\n");
    }
    FakeTransport fake;
    fake.answer = WrapStructured(MakeDocumentData(longText));
    const ToolResult firstResult = CallTool(
        CreateDocsReadTool(&fake), "{\"name\":\"alliance/document/cn/x/y\",\"maxBytes\":1000}", nullptr, nullptr);
    CHECK(!firstResult.IsError());
    const JsonValue firstData = DataOf(firstResult);
    const String text = MemberTextOf(firstData, "text");
    CHECK(text.EndsWith(String("\n")));
    CHECK(firstData.Find(String("nextOffset")) != nullptr);
    const JsonValue* headings = firstData.Find(String("headings"));
    REQUIRE(headings != nullptr);
    CHECK_INTEGER(headings->Count(), 1);

    JsonValue arguments = JsonValue::NewObject();
    arguments.SetText(String("name"), String("alliance/document/cn/x/y"));
    arguments.SetInteger(String("offset"), firstData.GetInteger(String("nextOffset"), 0));
    arguments.SetInteger(String("maxBytes"), 1000);
    const ToolResult secondResult = CallTool(
        CreateDocsReadTool(&fake), arguments.Serialize().Data(), nullptr, nullptr);
    CHECK(!secondResult.IsError());
    CHECK(MemberTextOf(DataOf(secondResult), "text").StartsWith(String("line")));
}

TEST_CASE(DocsReadUnknown) {
    JsonValue data = JsonValue::NewObject();
    data.SetInteger(String("code"), 0);
    data.SetText(String("message"), String("ok"));
    data.Set(String("resultList"), JsonValue::NewArray());
    FakeTransport fake;
    fake.answer = WrapStructured(data);
    const ToolResult result = CallTool(
        CreateDocsReadTool(&fake), "{\"name\":\"alliance/document/cn/x/y\"}", nullptr, nullptr);
    CHECK(result.IsError());
    CHECK(TextOf(result).StartsWith(String("No document has this name: ")));
}

}  // namespace HarmonyMcp
