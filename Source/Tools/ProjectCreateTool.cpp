#include "Tools/ProjectCreateTool.h"

#include "App/Configuration.h"
#include "Core/Array.h"
#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/Process.h"
#include "Tools/ToolSupport.h"

namespace HarmonyMcp {

namespace {

const char* const inputSchemaText =
    "{\"type\":\"object\",\"properties\":{"
    "\"directory\":{\"type\":\"string\",\"minLength\":1,\"description\":\"Absolute path of the new project directory. It must not exist or must be empty.\"},"
    "\"name\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":30,\"description\":\"Name shown to the user.\"},"
    "\"bundleName\":{\"type\":\"string\",\"minLength\":7,\"maxLength\":128,\"description\":\"Unique identifier, for example com.example.myapp.\"},"
    "\"template\":{\"type\":\"string\",\"enum\":[\"arkts\",\"native\"],\"description\":\"native adds a C++ library. Default arkts.\"},"
    "\"deviceTypes\":{\"type\":\"array\",\"minItems\":1,\"maxItems\":3,\"items\":{\"type\":\"string\",\"enum\":[\"phone\",\"tablet\",\"2in1\"]},\"description\":\"Default: phone and 2in1.\"},"
    "\"compatibleSdkVersion\":{\"type\":\"string\",\"minLength\":1,\"maxLength\":32,\"description\":\"Lowest supported system version. Default 5.0.5(17).\"}"
    "},\"required\":[\"directory\",\"name\",\"bundleName\"],\"additionalProperties\":false}";

const uint32_t iconSize = 216;
const uint32_t iconSquareStart = 72;
const uint32_t iconSquareEnd = 144;

uint32_t ChecksumOf(const String& bytes) {
    uint32_t value = 0xFFFFFFFFu;
    for (size_t i = 0; i < bytes.Length(); ++i) {
        value ^= static_cast<uint32_t>(static_cast<unsigned char>(bytes[i]));
        for (int j = 0; j < 8; ++j) {
            if ((value & 1u) != 0) {
                value = (value >> 1) ^ 0xEDB88320u;
            } else {
                value >>= 1;
            }
        }
    }
    return value ^ 0xFFFFFFFFu;
}

void AppendBigEndian(String& target, uint32_t value) {
    target.AppendCharacter(static_cast<char>((value >> 24) & 0xFFu));
    target.AppendCharacter(static_cast<char>((value >> 16) & 0xFFu));
    target.AppendCharacter(static_cast<char>((value >> 8) & 0xFFu));
    target.AppendCharacter(static_cast<char>(value & 0xFFu));
}

void AppendChunk(String& target, const char* type, const String& data) {
    AppendBigEndian(target, static_cast<uint32_t>(data.Length()));
    String body(type);
    body.Append(data);
    target.Append(body);
    AppendBigEndian(target, ChecksumOf(body));
}

uint32_t AdlerOf(const String& bytes) {
    uint32_t low = 1;
    uint32_t high = 0;
    for (size_t i = 0; i < bytes.Length(); ++i) {
        low = (low + static_cast<uint32_t>(static_cast<unsigned char>(bytes[i]))) % 65521u;
        high = (high + low) % 65521u;
    }
    return (high << 16) | low;
}

uint32_t PixelOf(int x, int y) {
    const bool inSquare = static_cast<uint32_t>(x) >= iconSquareStart && static_cast<uint32_t>(x) < iconSquareEnd &&
                          static_cast<uint32_t>(y) >= iconSquareStart && static_cast<uint32_t>(y) < iconSquareEnd;
    return inSquare ? 1u : 0u;
}

String MakePixelData() {
    const size_t rowByteCount = iconSize / 8;
    String pixels;
    pixels.Reserve(iconSize * (rowByteCount + 1));
    for (uint32_t y = 0; y < iconSize; ++y) {
        pixels.AppendCharacter(static_cast<char>(0));
        for (size_t i = 0; i < rowByteCount; ++i) {
            unsigned char packed = 0;
            for (uint32_t bit = 0; bit < 8; ++bit) {
                if (PixelOf(static_cast<int>(i * 8 + bit), static_cast<int>(y)) != 0) {
                    packed |= static_cast<unsigned char>(1u << (7 - bit));
                }
            }
            pixels.AppendCharacter(static_cast<char>(packed));
        }
    }
    return pixels;
}

String MakeCompressedPixels(const String& pixels) {
    const uint32_t length = static_cast<uint32_t>(pixels.Length());
    String stream;
    stream.Reserve(pixels.Length() + 16);
    stream.AppendCharacter(static_cast<char>(0x78));
    stream.AppendCharacter(static_cast<char>(0x01));
    stream.AppendCharacter(static_cast<char>(1));
    stream.AppendCharacter(static_cast<char>(length & 0xFFu));
    stream.AppendCharacter(static_cast<char>((length >> 8) & 0xFFu));
    const uint32_t complement = ~length;
    stream.AppendCharacter(static_cast<char>(complement & 0xFFu));
    stream.AppendCharacter(static_cast<char>((complement >> 8) & 0xFFu));
    stream.Append(pixels);
    AppendBigEndian(stream, AdlerOf(pixels));
    return stream;
}

void AppendColor(String& palette, uint32_t value) {
    palette.AppendCharacter(static_cast<char>((value >> 16) & 0xFFu));
    palette.AppendCharacter(static_cast<char>((value >> 8) & 0xFFu));
    palette.AppendCharacter(static_cast<char>(value & 0xFFu));
}

struct TemplateFile {
    const char* path;
    const char* content;
};

const TemplateFile bothFiles[] = {
    {"AppScope/app.json5", R"file({
  "app": {
    "bundleName": "@BUNDLE@",
    "vendor": "example",
    "versionCode": 1000000,
    "versionName": "1.0.0",
    "icon": "$media:app_icon",
    "label": "$string:app_name"
  }
}
)file"},
    {"AppScope/resources/base/element/string.json", R"file({
  "string": [
    { "name": "app_name", "value": "@NAME@" }
  ]
}
)file"},
    {"build-profile.json5", R"file({
  "app": {
    "signingConfigs": [],
    "products": [
      {
        "name": "default",
        "compatibleSdkVersion": "@SDK@",
        "runtimeOS": "HarmonyOS",
        "buildOption": {
          "strictMode": {
            "caseSensitiveCheck": true,
            "useNormalizedOHMUrl": true
          }
        }
      }
    ],
    "buildModeSet": [
      { "name": "debug" },
      { "name": "release" }
    ]
  },
  "modules": [
    {
      "name": "entry",
      "srcPath": "./entry",
      "targets": [
        { "name": "default", "applyToProducts": ["default"] }
      ]
    }
  ]
}
)file"},
    {"hvigor/hvigor-config.json5", R"file({
  "modelVersion": "@MODEL@",
  "dependencies": {}
}
)file"},
    {"hvigorfile.ts", R"file(import { appTasks } from '@ohos/hvigor-ohos-plugin';

export default {
  system: appTasks,
  plugins: []
}
)file"},
    {"oh-package.json5", R"file({
  "modelVersion": "@MODEL@",
  "description": "",
  "dependencies": {},
  "devDependencies": {}
}
)file"},
    {"code-linter.json5", R"file({
  "files": ["**/*.ets"],
  "ignore": ["**/oh_modules/**", "**/build/**", "**/.hvigor/**"],
  "ruleSet": ["plugin:@performance/recommended", "plugin:@typescript-eslint/recommended"]
}
)file"},
    {".gitignore", R"file(/node_modules
/oh_modules
/.hvigor
/.idea
**/build
/local.properties
**/.cxx
**/oh-package-lock.json5
)file"},
    {"entry/hvigorfile.ts", R"file(import { hapTasks } from '@ohos/hvigor-ohos-plugin';

export default {
  system: hapTasks,
  plugins: []
}
)file"},
    {"entry/src/main/module.json5", R"file({
  "module": {
    "name": "entry",
    "type": "entry",
    "description": "$string:module_desc",
    "mainElement": "EntryAbility",
    "deviceTypes": [@DEVICES@],
    "deliveryWithInstall": true,
    "installationFree": false,
    "pages": "$profile:main_pages",
    "abilities": [
      {
        "name": "EntryAbility",
        "srcEntry": "./ets/entryability/EntryAbility.ets",
        "description": "$string:ability_desc",
        "icon": "$media:app_icon",
        "label": "$string:ability_label",
        "startWindowIcon": "$media:app_icon",
        "startWindowBackground": "$color:start_window_background",
        "exported": true,
        "skills": [
          {
            "entities": ["entity.system.home"],
            "actions": ["action.system.home"]
          }
        ]
      }
    ]
  }
}
)file"},
    {"entry/src/main/ets/entryability/EntryAbility.ets", R"file(import { UIAbility } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { window } from '@kit.ArkUI';

export default class EntryAbility extends UIAbility {
  onWindowStageCreate(windowStage: window.WindowStage): void {
    windowStage.loadContent('pages/Index', (error) => {
      if (error.code) {
        hilog.error(0x0000, 'EntryAbility', 'The page could not be loaded: %{public}s', JSON.stringify(error));
      }
    });
  }
}
)file"},
    {"entry/src/main/resources/base/element/color.json", R"file({
  "color": [
    { "name": "start_window_background", "value": "#FFFFFF" }
  ]
}
)file"},
    {"entry/src/main/resources/base/element/string.json", R"file({
  "string": [
    { "name": "module_desc", "value": "Main module" },
    { "name": "ability_desc", "value": "Main window" },
    { "name": "ability_label", "value": "@NAME@" }
  ]
}
)file"},
    {"entry/src/main/resources/base/profile/main_pages.json", R"file({
  "src": [
    "pages/Index"
  ]
}
)file"},
};

const TemplateFile arktsFiles[] = {
    {"entry/build-profile.json5", R"file({
  "apiType": "stageMode",
  "buildOption": {},
  "targets": [
    { "name": "default" }
  ]
}
)file"},
    {"entry/oh-package.json5", R"file({
  "name": "entry",
  "version": "1.0.0",
  "description": "",
  "main": "",
  "author": "",
  "license": "",
  "dependencies": {}
}
)file"},
    {"entry/src/main/ets/pages/Index.ets", R"file(@Entry
@Component
struct Index {
  @State count: number = 0;

  build() {
    Column({ space: 16 }) {
      Text('@NAME@').id('title').fontSize(32)
      Text(`Count: ${this.count}`).id('count').fontSize(20)
      Button('Add').id('add').onClick(() => {
        this.count += 1;
      })
    }
    .width('100%')
    .height('100%')
    .justifyContent(FlexAlign.Center)
  }
}
)file"},
};

const TemplateFile nativeFiles[] = {
    {"entry/build-profile.json5", R"file({
  "apiType": "stageMode",
  "buildOption": {
    "externalNativeOptions": {
      "path": "./src/main/cpp/CMakeLists.txt",
      "arguments": "",
      "cppFlags": "",
      "abiFilters": ["arm64-v8a", "x86_64"]
    }
  },
  "targets": [
    { "name": "default" }
  ]
}
)file"},
    {"entry/oh-package.json5", R"file({
  "name": "entry",
  "version": "1.0.0",
  "description": "",
  "main": "",
  "author": "",
  "license": "",
  "dependencies": {
    "libentry.so": "file:./src/main/cpp/types/libentry"
  }
}
)file"},
    {"entry/src/main/cpp/CMakeLists.txt", R"file(cmake_minimum_required(VERSION 3.5.0)
project(entry)

add_library(entry SHARED NativeEntry.cpp)
target_link_libraries(entry PUBLIC libace_napi.z.so)
)file"},
    {"entry/src/main/cpp/NativeEntry.cpp", R"file(#include "napi/native_api.h"

static napi_value Add(napi_env env, napi_callback_info info) {
    size_t argumentCount = 2;
    napi_value arguments[2] = {nullptr, nullptr};
    napi_get_cb_info(env, info, &argumentCount, arguments, nullptr, nullptr);
    double left = 0;
    double right = 0;
    napi_get_value_double(env, arguments[0], &left);
    napi_get_value_double(env, arguments[1], &right);
    napi_value sum = nullptr;
    napi_create_double(env, left + right, &sum);
    return sum;
}

static napi_value RegisterFunctions(napi_env env, napi_value exports) {
    napi_property_descriptor functions[] = {
        {"add", nullptr, Add, nullptr, nullptr, nullptr, napi_default, nullptr}
    };
    napi_define_properties(env, exports, sizeof(functions) / sizeof(functions[0]), functions);
    return exports;
}

static napi_module entryModule = {
    .nm_version = 1,
    .nm_flags = 0,
    .nm_filename = nullptr,
    .nm_register_func = RegisterFunctions,
    .nm_modname = "entry",
    .nm_priv = nullptr,
    .reserved = {nullptr},
};

extern "C" __attribute__((constructor)) void RegisterEntryModule() {
    napi_module_register(&entryModule);
}
)file"},
    {"entry/src/main/cpp/types/libentry/Index.d.ts", R"file(export const add: (left: number, right: number) => number;
)file"},
    {"entry/src/main/cpp/types/libentry/oh-package.json5", R"file({
  "name": "libentry.so",
  "types": "./Index.d.ts",
  "version": "1.0.0",
  "description": "Native library"
}
)file"},
    {"entry/src/main/ets/pages/Index.ets", R"file(import native from 'libentry.so';

@Entry
@Component
struct Index {
  @State count: number = 0;

  build() {
    Column({ space: 16 }) {
      Text('@NAME@').id('title').fontSize(32)
      Text(`Count: ${this.count}`).id('count').fontSize(20)
      Button('Add').id('add').onClick(() => {
        this.count = native.add(this.count, 1);
      })
    }
    .width('100%')
    .height('100%')
    .justifyContent(FlexAlign.Center)
  }
}
)file"},
};

bool IsLetter(char character) {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

bool IsDigit(char character) {
    return character >= '0' && character <= '9';
}

bool IsValidBundlePart(const String& part) {
    if (part.IsEmpty() || !IsLetter(part[0])) {
        return false;
    }
    for (size_t i = 1; i < part.Length(); ++i) {
        const char character = part[i];
        if (!IsLetter(character) && !IsDigit(character) && character != '_') {
            return false;
        }
    }
    return true;
}

bool IsValidBundleName(const String& bundleName) {
    const Array<String> parts = bundleName.Split('.');
    if (parts.Count() < 3) {
        return false;
    }
    for (size_t i = 0; i < parts.Count(); ++i) {
        if (!IsValidBundlePart(parts[i])) {
            return false;
        }
    }
    return true;
}

bool IsValidProjectName(const String& name) {
    for (size_t i = 0; i < name.Length(); ++i) {
        const unsigned char character = static_cast<unsigned char>(name[i]);
        if (character < 0x20 || character == '"' || character == '\\' || character == '$') {
            return false;
        }
    }
    return true;
}

bool IsValidSdkVersion(const String& version) {
    for (size_t i = 0; i < version.Length(); ++i) {
        const char character = version[i];
        if (!IsDigit(character) && character != '.' && character != '(' && character != ')') {
            return false;
        }
    }
    return true;
}

struct ProjectFields {
    String name;
    String etsName;
    String bundleName;
    String sdkVersion;
    String modelVersion;
    String devicesText;
};

String EscapeForEts(const String& name) {
    return name.Replace(String("'"), String("\\'"));
}

String RenderContent(const String& content, const ProjectFields& fields, bool etsText) {
    String rendered = content.Replace(String("@NAME@"), etsText ? fields.etsName : fields.name);
    rendered = rendered.Replace(String("@BUNDLE@"), fields.bundleName);
    rendered = rendered.Replace(String("@SDK@"), fields.sdkVersion);
    rendered = rendered.Replace(String("@MODEL@"), fields.modelVersion);
    rendered = rendered.Replace(String("@DEVICES@"), fields.devicesText);
    return rendered;
}

bool WriteProjectFile(const String& projectDirectory, const String& relativePath, const String& content, String& problem) {
    const String fullPath = JoinPath(projectDirectory, relativePath);
    uint32_t systemError = 0;
    if (!CreateDirectories(ParentOf(fullPath), systemError) || !WriteWholeFile(fullPath, content, systemError)) {
        problem = String::Format("The file %s could not be written: %s", fullPath.Data(), DescribeSystemError(systemError).Data());
        return false;
    }
    return true;
}

bool WriteTemplateFiles(const String& projectDirectory, const TemplateFile* files, size_t fileCount, const ProjectFields& fields,
                        JsonValue& fileList, String& problem) {
    for (size_t i = 0; i < fileCount; ++i) {
        const String relativePath(files[i].path);
        const bool etsText = relativePath.EndsWith(String(".ets"));
        const String rendered = RenderContent(String(files[i].content), fields, etsText);
        if (!WriteProjectFile(projectDirectory, relativePath, rendered, problem)) {
            return false;
        }
        fileList.Push(JsonValue::FromText(relativePath));
    }
    return true;
}

class ProjectCreateTool : public Tool {
public:
    ToolDescription Describe() const override {
        return MakeToolDescription("project_create", "Create a project",
                                   "Creates a HarmonyOS project in ArkTS, optionally with C++ code (NDK), for phones, tablets and computers (2in1). Build it with project_build.",
                                   inputSchemaText);
    }

    ToolResult Execute(const JsonValue& arguments, const ToolContext& context) override {
        if (context.configuration == nullptr) {
            return ToolResult::Failure(String("The configuration is not available."));
        }
        const Configuration& configuration = *context.configuration;

        const String bundleName = arguments.GetText(String("bundleName"));
        if (!IsValidBundleName(bundleName)) {
            return ToolResult::Failure(String(
                "bundleName must have at least three parts of letters, digits and underscores, for example com.example.myapp."));
        }
        const String name = arguments.GetText(String("name"));
        if (!IsValidProjectName(name)) {
            return ToolResult::Failure(String("The name contains a character that is not allowed."));
        }
        String sdkVersion = arguments.GetText(String("compatibleSdkVersion"));
        if (sdkVersion.IsEmpty()) {
            sdkVersion = String("5.0.5(17)");
        }
        if (!IsValidSdkVersion(sdkVersion)) {
            return ToolResult::Failure(String("compatibleSdkVersion must look like 5.0.5(17)."));
        }

        const String directory = arguments.GetText(String("directory"));
        String resolvedPath;
        String problem;
        if (!configuration.CheckWritePath(directory, resolvedPath, problem)) {
            return ToolResult::Failure(problem);
        }
        if (FileExists(resolvedPath)) {
            return ToolResult::Failure(String("The path is a file: ") + resolvedPath);
        }
        if (DirectoryExists(resolvedPath)) {
            Array<DirectoryEntry> entries;
            uint32_t directoryError = 0;
            if (!ListDirectory(resolvedPath, entries, directoryError) || !entries.IsEmpty()) {
                return ToolResult::Failure(String("The directory is not empty: ") + resolvedPath);
            }
        }

        String modelVersion = sdkVersion;
        const size_t parenthesisIndex = sdkVersion.IndexOf(String("("));
        if (parenthesisIndex != String::notFound) {
            modelVersion = sdkVersion.Substring(0, parenthesisIndex);
        }
        String templateName = arguments.GetText(String("template"));
        if (templateName.IsEmpty()) {
            templateName = String("arkts");
        }
        const bool useNative = templateName == String("native");

        Array<String> deviceTypes;
        const JsonValue* deviceMember = arguments.Find(String("deviceTypes"));
        if (deviceMember != nullptr && deviceMember->IsArray()) {
            for (size_t i = 0; i < deviceMember->Count(); ++i) {
                const String deviceType = deviceMember->ItemAt(i).AsText();
                if (deviceType != String("phone") && deviceType != String("tablet") && deviceType != String("2in1")) {
                    continue;
                }
                bool known = false;
                for (size_t j = 0; j < deviceTypes.Count(); ++j) {
                    if (deviceTypes[j] == deviceType) {
                        known = true;
                        break;
                    }
                }
                if (!known) {
                    deviceTypes.Push(deviceType);
                }
            }
        }
        if (deviceTypes.IsEmpty()) {
            deviceTypes.Push(String("phone"));
            deviceTypes.Push(String("2in1"));
        }

        String devicesText;
        for (size_t i = 0; i < deviceTypes.Count(); ++i) {
            if (i > 0) {
                devicesText.Append(String(", "));
            }
            devicesText.Append(String("\""));
            devicesText.Append(deviceTypes[i]);
            devicesText.Append(String("\""));
        }

        ProjectFields fields;
        fields.name = name;
        fields.etsName = EscapeForEts(name);
        fields.bundleName = bundleName;
        fields.sdkVersion = sdkVersion;
        fields.modelVersion = modelVersion;
        fields.devicesText = devicesText;

        JsonValue fileList = JsonValue::NewArray();
        if (!WriteTemplateFiles(resolvedPath, bothFiles, sizeof(bothFiles) / sizeof(bothFiles[0]), fields, fileList, problem)) {
            return ToolResult::Failure(problem);
        }
        if (useNative) {
            if (!WriteTemplateFiles(resolvedPath, nativeFiles, sizeof(nativeFiles) / sizeof(nativeFiles[0]), fields, fileList, problem)) {
                return ToolResult::Failure(problem);
            }
        } else {
            if (!WriteTemplateFiles(resolvedPath, arktsFiles, sizeof(arktsFiles) / sizeof(arktsFiles[0]), fields, fileList, problem)) {
                return ToolResult::Failure(problem);
            }
        }

        const String icon = MakeIconImage();
        const char* const iconPaths[] = {"AppScope/resources/base/media/app_icon.png", "entry/src/main/resources/base/media/app_icon.png"};
        for (const char* iconPath : iconPaths) {
            if (!WriteProjectFile(resolvedPath, String(iconPath), icon, problem)) {
                return ToolResult::Failure(problem);
            }
            fileList.Push(JsonValue::FromText(String(iconPath)));
        }

        JsonValue deviceList = JsonValue::NewArray();
        for (size_t i = 0; i < deviceTypes.Count(); ++i) {
            deviceList.Push(JsonValue::FromText(deviceTypes[i]));
        }
        JsonValue result = JsonValue::NewObject();
        result.SetText(String("project"), resolvedPath);
        result.SetText(String("template"), templateName);
        result.SetText(String("bundleName"), bundleName);
        result.Set(String("deviceTypes"), Move(deviceList));
        result.Set(String("files"), Move(fileList));
        result.SetText(String("next"), String("Build it with project_build."));
        return ToolResult::SuccessWithData(result);
    }
};

}  // namespace

String MakeIconImage() {
    String image;
    image.Reserve(6134);
    image.Append(String("\x89PNG\r\n\x1A\n", 8));

    String header;
    AppendBigEndian(header, iconSize);
    AppendBigEndian(header, iconSize);
    header.AppendCharacter(static_cast<char>(1));
    header.AppendCharacter(static_cast<char>(3));
    header.AppendCharacter(static_cast<char>(0));
    header.AppendCharacter(static_cast<char>(0));
    header.AppendCharacter(static_cast<char>(0));
    AppendChunk(image, "IHDR", header);

    String palette;
    AppendColor(palette, 0x0A59F7u);
    AppendColor(palette, 0xFFFFFFu);
    AppendChunk(image, "PLTE", palette);

    AppendChunk(image, "IDAT", MakeCompressedPixels(MakePixelData()));
    AppendChunk(image, "IEND", String());
    return image;
}

OwnedPointer<Tool> CreateProjectCreateTool() {
    return OwnedPointer<Tool>(new ProjectCreateTool());
}

}  // namespace HarmonyMcp
