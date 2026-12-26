#include "Tools/DocsTools.h"

#include "Core/Thread.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const size_t maximumSearchPartBytes = 1500;
const size_t maximumListedHeadings = 60;
const size_t maximumTinyHeadings = 80;
const size_t maximumTinyHeadingLevel = 3;
const size_t lineCutWindowBytes = 1000;

// Length of the text of at most wantedBytes that starts at startOffset; prefers a line end near wantedBytes.
size_t ResolveCutLength(const String& content, size_t startOffset, size_t wantedBytes) {
    size_t lineEnd = wantedBytes;
    const size_t limit = wantedBytes >= lineCutWindowBytes ? wantedBytes - lineCutWindowBytes : 0;
    bool foundLineEnd = false;
    while (lineEnd > limit) {
        if (content[startOffset + lineEnd - 1] == '\n') {
            foundLineEnd = true;
            break;
        }
        --lineEnd;
    }
    if (foundLineEnd) {
        return lineEnd;
    }
    size_t textLength = wantedBytes;
    while (textLength > 0 && (static_cast<unsigned char>(content[startOffset + textLength]) & 0xC0) == 0x80) {
        --textLength;
    }
    return textLength;
}

class DocsSearchTool : public Tool {
public:
    explicit DocsSearchTool(const DocsTransport* usedTransport) noexcept : transport(usedTransport) {
    }

    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "docs_search",
            "Search the documents",
            "Searches the official HarmonyOS documents of Huawei (Chinese) and returns matching parts with the name of the document for docs_read. The query is sent to a server of Huawei.",
            "{\"type\":\"object\",\"properties\":{"
            "\"query\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":500,\"description\":\"Words to search for, also Chinese ones.\"},"
            "\"count\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":20,\"description\":\"Default 5.\"}"
            "},\"required\":[\"query\"],\"additionalProperties\":false}");
        description.readOnly = true;
        description.idempotent = true;
        description.openWorld = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        const String query = arguments.GetText(String("query")).Trim();
        const int64_t count = arguments.GetInteger(String("count"), 5);
        if (query.IsEmpty()) {
            return ToolResult::Failure(String("The query must not be empty."));
        }
        if (count < 1 || count > 20) {
            return ToolResult::Failure(String("The count must be between 1 and 20."));
        }
        const DocsClient client(transport, context.cancellation);
        Array<DocsHit> hits;
        String problem;
        if (!client.Search(query, count, hits, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue results = JsonValue::NewArray();
        for (size_t i = 0; i < hits.Count() && i < static_cast<size_t>(count); ++i) {
            JsonValue hit = JsonValue::NewObject();
            hit.SetText(String("name"), hits[i].name);
            hit.SetText(String("content"), LimitText(hits[i].content, maximumSearchPartBytes));
            results.Push(Move(hit));
        }
        JsonValue data = JsonValue::NewObject();
        data.SetInteger(String("count"), static_cast<int64_t>(results.Count()));
        data.Set(String("results"), Move(results));
        if (hits.IsEmpty()) {
            data.SetText(String("hint"), String("Nothing was found. Try other words, also Chinese ones."));
        }
        return ToolResult::SuccessWithData(data);
    }
private:
    const DocsTransport* transport;
};

class DocsReadTool : public Tool {
public:
    explicit DocsReadTool(const DocsTransport* usedTransport) noexcept : transport(usedTransport) {
    }

    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "docs_read",
            "Read a document",
            "Reads an official HarmonyOS document as Markdown. Repeat the same heading with nextOffset to continue within a section. Omit heading for the entire document.",
            "{\"type\":\"object\",\"properties\":{"
            "\"name\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":500,\"description\":\"Name from docs_search or the address of the page on developer.huawei.com.\"},"
            "\"heading\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":200,\"description\":\"Read only the section whose heading contains this text, ignoring case.\"},"
            "\"offset\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":100000000,\"description\":\"Byte offset; use nextOffset of the last answer. Default 0.\"},"
            "\"maxBytes\":{\"type\":\"integer\",\"minimum\":1000,\"maximum\":60000,\"description\":\"Default 20000.\"}"
            "},\"required\":[\"name\"],\"additionalProperties\":false}");
        description.readOnly = true;
        description.idempotent = true;
        description.openWorld = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        const String nameText = arguments.GetText(String("name")).Trim();
        const bool hasHeading = arguments.Find(String("heading")) != nullptr;
        const String wantedHeading = arguments.GetText(String("heading")).Trim();
        const bool hasOffset = arguments.Find(String("offset")) != nullptr;
        const int64_t requestedOffset = arguments.GetInteger(String("offset"), 0);
        const int64_t requestedMaxBytes = arguments.GetInteger(String("maxBytes"), 20000);
        if (nameText.IsEmpty()) {
            return ToolResult::Failure(String("The name must not be empty."));
        }
        if (hasHeading && wantedHeading.IsEmpty()) {
            return ToolResult::Failure(String("The heading must not be empty."));
        }
        if (requestedOffset < 0 || requestedMaxBytes < 1000 || requestedMaxBytes > 60000) {
            return ToolResult::Failure(String("The offset or maxBytes value is out of range."));
        }
        const DocsClient client(transport, context.cancellation);
        DocsDocument document;
        String problem;
        if (!client.ReadDocument(DocumentNameOf(nameText), document, problem)) {
            return ToolResult::Failure(problem);
        }
        const String& content = document.content;
        const Array<DocsHeading> headings = FindHeadings(content);
        size_t sectionStart = 0;
        size_t sectionEnd = content.Length();
        if (hasHeading) {
            const String wantedLower = wantedHeading.ToLower();
            size_t matchedIndex = String::notFound;
            for (size_t i = 0; i < headings.Count(); ++i) {
                if (!headings[i].title.ToLower().Contains(wantedLower)) {
                    continue;
                }
                if (headings[i].title.EqualsIgnoreCase(wantedHeading)) {
                    matchedIndex = i;
                    break;
                }
                if (matchedIndex == String::notFound) {
                    matchedIndex = i;
                }
            }
            if (matchedIndex == String::notFound) {
                return ToolResult::Failure(DescribeHeadingList(headings));
            }
            const DocsHeading& matched = headings[matchedIndex];
            sectionStart = matched.offset;
            sectionEnd = content.Length();
            for (size_t i = matchedIndex + 1; i < headings.Count(); ++i) {
                if (headings[i].level <= matched.level) {
                    sectionEnd = headings[i].offset;
                    break;
                }
            }
        }
        const size_t sectionLength = sectionEnd - sectionStart;
        if (hasHeading && hasOffset && (static_cast<size_t>(requestedOffset) < sectionStart ||
            static_cast<size_t>(requestedOffset) >= sectionEnd)) {
            return ToolResult::Failure("The offset is outside the selected section.");
        }
        const size_t requestedStart = hasOffset ? static_cast<size_t>(requestedOffset) - sectionStart : 0;
        if (requestedStart > sectionLength) {
            return ToolResult::Failure(String::Format("The document has only %zu bytes.", sectionLength));
        }
        size_t start = requestedStart;
        while (start > 0 && start < sectionLength
            && (static_cast<unsigned char>(content[sectionStart + start]) & 0xC0) == 0x80) {
            --start;
        }
        const size_t startOffset = sectionStart + start;
        const size_t remaining = sectionEnd - startOffset;
        const size_t wantedBytes = static_cast<size_t>(requestedMaxBytes);
        const bool cut = remaining > wantedBytes;
        const size_t textLength = cut ? ResolveCutLength(content, startOffset, wantedBytes) : remaining;
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("name"), document.name);
        data.SetText(String("title"), document.title);
        data.SetText(String("address"), document.address);
        data.SetInteger(String("byteCount"), static_cast<int64_t>(content.Length()));
        data.SetInteger(String("offset"), static_cast<int64_t>(startOffset));
        data.SetText(String("text"), content.Substring(startOffset, textLength));
        const size_t nextOffset = startOffset + textLength;
        if (nextOffset < sectionEnd) {
            data.SetInteger(String("nextOffset"), static_cast<int64_t>(nextOffset));
        }
        if (!hasHeading && start == 0 && cut) {
            JsonValue listed = JsonValue::NewArray();
            size_t listedCount = 0;
            for (size_t i = 0; i < headings.Count() && listedCount < maximumTinyHeadings; ++i) {
                if (headings[i].level > maximumTinyHeadingLevel) {
                    continue;
                }
                listed.Push(JsonValue::FromText(headings[i].title + String::Format(" @%zu", headings[i].offset)));
                ++listedCount;
            }
            data.Set(String("headings"), Move(listed));
        }
        return ToolResult::SuccessWithData(data);
    }
private:
    const DocsTransport* transport;

    static String DescribeHeadingList(const Array<DocsHeading>& headings) {
        String text("No heading contains this text. Headings: ");
        const size_t limit = headings.Count() < maximumListedHeadings ? headings.Count() : maximumListedHeadings;
        for (size_t i = 0; i < limit; ++i) {
            if (i > 0) {
                text.Append("; ");
            }
            text.Append(headings[i].title);
        }
        return text;
    }
};

}  // namespace

OwnedPointer<Tool> CreateDocsSearchTool(const DocsTransport* transport) {
    return OwnedPointer<Tool>(new DocsSearchTool(transport));
}

OwnedPointer<Tool> CreateDocsReadTool(const DocsTransport* transport) {
    return OwnedPointer<Tool>(new DocsReadTool(transport));
}

}  // namespace HarmonyMcp
