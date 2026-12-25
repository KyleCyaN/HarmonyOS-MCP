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

TEST_CASE(DocsServerProblem) {
    FakeTransport fake;
    fake.answer = "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"bad\"}],\"isError\":true}}";
    const ToolResult result = CallTool(CreateDocsSearchTool(&fake), "{\"query\":\"TextInput\"}", nullptr, nullptr);
    CHECK(result.IsError());
    CHECK_TEXT(TextOf(result).Data(), "The document server reported: bad");

    FakeTransport broken;
    broken.succeeds = false;
    const ToolResult brokenResult = CallTool(CreateDocsSearchTool(&broken), "{\"query\":\"TextInput\"}", nullptr, nullptr);
    CHECK(brokenResult.IsError());
    CHECK_TEXT(TextOf(brokenResult).Data(), "The server could not be reached: no connection");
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
    CHECK_TEXT(TextOf(bothResult).Data(), "Use either heading or offset.");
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
