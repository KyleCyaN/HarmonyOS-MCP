#include "Tools/LogTools.h"

#include "Adapters/AppClient.h"
#include "Adapters/DeviceLog.h"
#include "Adapters/HdcClient.h"
#include "App/Configuration.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const logReadSchemaText =
    "{\"type\":\"object\",\"properties\":{\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Bundle name. The app must be running.\"},"
    "\"processId\":{\"type\":\"integer\",\"minimum\":1},"
    "\"level\":{\"type\":\"string\",\"enum\":[\"debug\",\"info\",\"warn\",\"error\",\"fatal\"],\"description\":\"Lowest level. Default info.\"},"
    "\"tag\":{\"type\":\"string\",\"maxLength\":64},"
    "\"contains\":{\"type\":\"string\",\"maxLength\":200,\"description\":\"Only lines with this text, ignoring case.\"},"
    "\"sinceSeconds\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":86400,\"description\":\"Only lines of the last seconds.\"},"
    "\"includeSystem\":{\"type\":\"boolean\",\"description\":\"Also show lines that were written by the system. Default: false when app is given, otherwise true.\"},"
    "\"limit\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":2000,\"description\":\"Default 200.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"additionalProperties\":false}";

const char* const crashReadSchemaText =
    "{\"type\":\"object\",\"properties\":{\"app\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":128,\"description\":\"Only files of this app.\"},"
    "\"file\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":255,\"description\":\"Name of a file from the list.\"},"
    "\"latest\":{\"type\":\"boolean\",\"description\":\"Show the newest file instead of the list.\"},"
    "\"maximumBytes\":{\"type\":\"integer\",\"minimum\":500,\"maximum\":200000,\"description\":\"Only this initial part of the file is used for the content, reason, message and stack. Default 6000 bytes.\"},"
    "\"device\":{\"type\":\"string\",\"description\":\"Serial from device_list. Needed only when several devices are connected.\"}"
    "},\"additionalProperties\":false}";

const size_t maximumListedFiles = 50;

class LogReadTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "log_read",
            "Read the log",
            "Reads the newest lines of the system log (hilog) of a device, filtered by app, level, tag, text and age.",
            logReadSchemaText);
        description.readOnly = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String app = arguments.GetText(String("app"));
        const JsonValue* processIdMember = arguments.Find(String("processId"));
        if (!app.IsEmpty() && processIdMember != nullptr) {
            return ToolResult::Failure(String("Use either app or processId."));
        }
        LogQuery query;
        if (arguments.Find("app") != nullptr && !IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        if (processIdMember != nullptr) {
            // JSON Schema also accepts integral doubles. An explicit filter must never become an unfiltered read.
            const int64_t processId = processIdMember->AsInteger(0);
            if (processId <= 0) {
                return ToolResult::Failure("processId must be a positive integer.");
            }
            query.processIds.Push(processId);
        }
        query.minimumLevel = arguments.GetText(String("level"), String("info"));
        query.tag = arguments.GetText(String("tag"));
        query.containedText = arguments.GetText(String("contains"));
        query.sinceSeconds = arguments.GetInteger(String("sinceSeconds"), 0);
        query.limit = static_cast<size_t>(arguments.GetInteger(String("limit"), 200));
        query.applicationOnly = !arguments.GetBoolean(String("includeSystem"), app.IsEmpty());
        HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        if (!app.IsEmpty()) {
            AppClient appClient(client, serial);
            Array<int64_t> processIds;
            if (!appClient.FindProcesses(app, processIds, problem)) {
                return ToolResult::Failure(problem);
            }
            if (processIds.IsEmpty()) {
                return ToolResult::Failure(String("The app ") + app + " is not running. Start it with app_launch, or look for a crash with crash_read.");
            }
            for (size_t i = 0; i < processIds.Count(); ++i) {
                query.processIds.Push(processIds[i]);
            }
        }
        const DeviceLog deviceLog(client, serial);
        LogAnswer answer;
        if (!deviceLog.Read(query, answer, problem)) {
            return ToolResult::Failure(problem);
        }
        if (!app.IsEmpty() && !answer.lines.IsEmpty()) {
            Array<int64_t> after;
            if (!AppClient(client, serial).FindProcesses(app, after, problem)) {
                return ToolResult::Failure(problem);
            }
            for (int64_t pid : query.processIds) {
                bool present = false;
                for (int64_t current : after) {
                    if (current == pid) {
                        present = true;
                        break;
                    }
                }
                if (!present) {
                    return ToolResult::Failure("An app process changed during log collection. Retry with a stable app.");
                }
            }
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        if (!app.IsEmpty()) {
            JsonValue processIdValues = JsonValue::NewArray();
            for (size_t i = 0; i < query.processIds.Count(); ++i) {
                processIdValues.Push(JsonValue::FromInteger(query.processIds[i]));
            }
            data.Set(String("processIds"), Move(processIdValues));
        }
        data.SetInteger(String("matchCount"), static_cast<int64_t>(answer.matchCount));
        data.Set(String("lines"), TextArrayToJson(answer.lines));
        data.SetBoolean(String("truncated"), answer.linesCut || answer.matchCount > answer.lines.Count());
        return ToolResult::SuccessWithData(data);
    }
};

class CrashReadTool : public Tool {
public:
    ToolDescription Describe() const override {
        ToolDescription description = MakeToolDescription(
            "crash_read",
            "Read crash files",
            "Lists crash and freeze files of a device, or shows one of them with its reason and call stack.",
            crashReadSchemaText);
        description.readOnly = true;
        return description;
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const String app = arguments.GetText(String("app"));
        const String fileName = arguments.GetText(String("file"));
        const bool latest = arguments.GetBoolean(String("latest"), false);
        if (arguments.Find("file") && fileName.IsEmpty()) {
            return ToolResult::Failure("A crash file name must not be empty.");
        }
        if (!fileName.IsEmpty() && latest) {
            return ToolResult::Failure(String("Use either file or latest."));
        }
        if (arguments.Find("app") != nullptr && !IsValidBundleName(app)) {
            return ToolResult::Failure(String("The name of the app is not valid: ") + app);
        }
        const int64_t maximumBytes = arguments.GetInteger(String("maximumBytes"), 6000);
        HdcClient client(*context.configuration, context.cancellation);
        String serial;
        String problem;
        if (!client.SelectBoundDevice(arguments.GetText(String("device")), serial, problem)) {
            return ToolResult::Failure(problem);
        }
        const DeviceLog deviceLog(client, serial);
        if (fileName.IsEmpty() && !latest) {
            Array<CrashEntry> entries;
            if (!deviceLog.ListCrashes(app, entries, problem)) {
                return ToolResult::Failure(problem);
            }
            JsonValue files = JsonValue::NewArray();
            for (size_t i = 0; i < entries.Count() && i < maximumListedFiles; ++i) {
                const CrashEntry& entry = entries[i];
                JsonValue object = JsonValue::NewObject();
                object.SetText(String("file"), entry.fileName);
                object.SetText(String("kind"), entry.kind);
                object.SetText(String("process"), entry.processName);
                object.SetText(String("time"), entry.time);
                files.Push(Move(object));
            }
            JsonValue data = JsonValue::NewObject();
            data.SetText(String("device"), serial);
            data.Set(String("files"), Move(files));
            data.SetInteger(String("count"), static_cast<int64_t>(entries.Count()));
            return ToolResult::SuccessWithData(data);
        }
        String selectedName = fileName;
        if (selectedName.IsEmpty()) {
            Array<CrashEntry> entries;
            if (!deviceLog.ListCrashes(app, entries, problem)) {
                return ToolResult::Failure(problem);
            }
            if (entries.IsEmpty()) {
                if (app.IsEmpty()) {
                    return ToolResult::Failure(String("There is no crash file."));
                }
                return ToolResult::Failure(String("There is no crash file of ") + app + ".");
            }
            selectedName = entries[0].fileName;
        }
        CrashEntry entry;
        if (!ParseCrashName(selectedName, entry)) {
            return ToolResult::Failure(String("This is not the name of a crash file: ") + selectedName);
        }
        if (!CrashMatchesApp(entry, app)) {
            return ToolResult::Failure(String("The selected crash file does not belong to ") + app + ".");
        }
        CrashReport report;
        if (!deviceLog.ReadCrash(selectedName, static_cast<size_t>(maximumBytes), report, problem)) {
            return ToolResult::Failure(problem);
        }
        JsonValue data = JsonValue::NewObject();
        data.SetText(String("device"), serial);
        data.SetText(String("file"), selectedName);
        data.SetText(String("kind"), entry.kind);
        data.SetText(String("process"), entry.processName);
        data.SetText(String("time"), entry.time);
        data.SetText(String("reason"), report.reason);
        if (!report.message.IsEmpty()) {
            data.SetText(String("message"), report.message);
        }
        if (!report.stack.IsEmpty()) {
            data.Set(String("stack"), TextArrayToJson(report.stack));
        }
        data.SetText(String("content"), report.content);
        if (report.isCut) {
            data.SetBoolean(String("truncated"), true);
        }
        return ToolResult::SuccessWithData(data);
    }
};

}  // namespace

OwnedPointer<Tool> CreateLogReadTool() {
    return OwnedPointer<Tool>(new LogReadTool());
}

OwnedPointer<Tool> CreateCrashReadTool() {
    return OwnedPointer<Tool>(new CrashReadTool());
}

}  // namespace HarmonyMcp
