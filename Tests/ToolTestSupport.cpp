#include "ToolTestSupport.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Mcp/SchemaValidator.h"

namespace HarmonyMcp {

namespace {

bool WriteSampleFile(const String& directory, const char* relative, const char* content) {
    const String path = JoinPath(directory, String(relative));
    uint32_t systemError = 0;
    return CreateDirectories(ParentOf(path), systemError) && WriteWholeFile(path, String(content), systemError);
}

}  // namespace

ToolResult CallTool(OwnedPointer<Tool> tool, const char* argumentsText, const Configuration* configuration, JobManager* jobs) {
    JsonValue parsedArguments;
    JsonParseError error;
    if (!ParseJson(String(argumentsText), parsedArguments, error)) {
        return ToolResult::Failure(String("schema: the arguments are not valid JSON"));
    }
    const ToolDescription description = tool->Describe();
    String validationProblem;
    if (!ValidateJson(description.inputSchema, parsedArguments, validationProblem)) {
        return ToolResult::Failure(String("schema: ") + validationProblem);
    }
    ToolContext context;
    context.configuration = configuration;
    context.jobs = jobs;
    return tool->Execute(parsedArguments, context);
}

JsonValue DataOf(const ToolResult& toolResult) {
    const JsonValue json = toolResult.ToJson();
    const JsonValue* data = json.Find(String("structuredContent"));
    return data == nullptr ? JsonValue() : *data;
}

String TextOf(const ToolResult& toolResult) {
    return toolResult.Content().ItemAt(0).GetText(String("text"));
}

String CallLine(const JsonValue& calls, size_t index) {
    return calls.ItemAt(index).GetText(String("line"));
}

String CreateSampleProject(FakeDeveco& fake, const char* directoryName) {
    const String directory = JoinPath(fake.Settings().projectRoots[0], String(directoryName));
    const char* const buildProfile =
        R"json({
  "app": {
    "signingConfigs": [],
    "products": [
      {
        "name": "default",
        "compatibleSdkVersion": "5.0.5(17)",
        "runtimeOS": "HarmonyOS"
      }
    ]
  },
  "modules": [
    {
      "name": "entry",
      "srcPath": "./entry",
      "targets": [
        {
          "name": "default"
        }
      ]
    }
  ]
})json";
    const char* const appProfile =
        R"json({
  "app": {
    "bundleName": "com.example.sample",
    "versionCode": 1000000,
    "versionName": "1.0.0"
  }
})json";
    const char* const hvigorConfig =
        R"json({
  "modelVersion": "5.0.5",
  "dependencies": {}
})json";
    const char* const ohPackage =
        R"json({
  "modelVersion": "5.0.5",
  "dependencies": {}
})json";
    const char* const moduleProfile =
        R"json({
  "module": {
    "name": "entry",
    "type": "entry",
    "mainElement": "EntryAbility",
    "deviceTypes": [
      "phone",
      "2in1"
    ],
    "abilities": [
      {
        "name": "EntryAbility"
      }
    ]
  }
})json";
    const char* const moduleBuildProfile =
        R"json({
  "apiType": "stageMode",
  "targets": [
    {
      "name": "default"
    }
  ]
})json";
    if (!WriteSampleFile(directory, "build-profile.json5", buildProfile)) {
        return String();
    }
    if (!WriteSampleFile(directory, "AppScope\\app.json5", appProfile)) {
        return String();
    }
    if (!WriteSampleFile(directory, "hvigor\\hvigor-config.json5", hvigorConfig)) {
        return String();
    }
    if (!WriteSampleFile(directory, "oh-package.json5", ohPackage)) {
        return String();
    }
    if (!WriteSampleFile(directory, "entry\\src\\main\\module.json5", moduleProfile)) {
        return String();
    }
    if (!WriteSampleFile(directory, "entry\\build-profile.json5", moduleBuildProfile)) {
        return String();
    }
    return directory;
}

}  // namespace HarmonyMcp
