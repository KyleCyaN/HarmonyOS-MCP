#include "App/Application.h"
#include "Adapters/EmulatorCapture.h"

#include "App/Configuration.h"
#include "Core/WideString.h"

#include <stdio.h>
#include <wchar.h>
#include <windows.h>

int wmain(int argumentCount, wchar_t** argumentValues) {
    using namespace HarmonyMcp;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);

    Array<String> arguments;
    for (int i = 1; i < argumentCount; ++i) {
        arguments.Push(WideToUtf8(argumentValues[i], wcslen(argumentValues[i])));
    }

    if (arguments.Count() == 5 && arguments[0] == "--internal-capture-frame") {
        return EmulatorCapture::WriteFrame(arguments[1], arguments[2], arguments[3], arguments[4]);
    }
    ApplicationOptions options;
    String problem;
    if (!ParseCommandLine(arguments, options, problem)) {
        fprintf(stderr, "%s\n%s", problem.Data(), HelpText().Data());
        return 2;
    }
    if (options.showHelp) {
        const String help = HelpText();
        printf("%s", help.Data());
        return 0;
    }
    if (options.showVersion) {
        printf("harmonyos-mcp %s\n", HARMONY_MCP_VERSION);
        return 0;
    }

    SystemEnvironment environment;
    const String configurationFile = options.configurationFile.IsEmpty()
        ? environment.Variable(String("HARMONY_MCP_CONFIG"))
        : options.configurationFile;
    Configuration configuration;
    String configurationProblem;
    if (!LoadConfiguration(configurationFile, environment, configuration, configurationProblem)) {
        fprintf(stderr, "%s\n", configurationProblem.Data());
        return 2;
    }
    return RunApplication(configuration, GetStdHandle(STD_INPUT_HANDLE), GetStdHandle(STD_OUTPUT_HANDLE));
}
