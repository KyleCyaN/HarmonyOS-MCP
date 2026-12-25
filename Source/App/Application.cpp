#include "App/Application.h"

#include "App/JobManager.h"
#include "Mcp/LineStream.h"
#include "Mcp/Server.h"
#include "Tools/AppRunTool.h"
#include "Tools/AppTools.h"
#include "Tools/DeviceTools.h"
#include "Tools/DeviceTransferTools.h"
#include "Tools/DocsTools.h"
#include "Tools/EmulatorManageTools.h"
#include "Tools/EmulatorRunTools.h"
#include "Tools/EnvironmentDoctorTool.h"
#include "Tools/LanguageScreenshotTool.h"
#include "Tools/JobStatusTool.h"
#include "Tools/LogTools.h"
#include "Tools/PerformanceTool.h"
#include "Tools/ProjectBuildTool.h"
#include "Tools/ProjectCreateTool.h"
#include "Tools/ProjectTools.h"
#include "Tools/TestRunTool.h"
#include "Tools/TranslationTools.h"
#include "Tools/UiActionTool.h"
#include "Tools/UiTools.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr uint32_t shutdownMilliseconds = 5000;

const char* const instructionsText =
    "Tools for HarmonyOS app development on this computer: environment, emulators, devices, builds, apps, UI automation and logs. "
    "Run env_doctor first when something does not work. Long operations return a jobId; read it with job_status.";

bool WaitForJobs(JobManager& manager, uint32_t timeoutMilliseconds) {
    const ULONGLONG startTime = GetTickCount64();
    const Array<JobSnapshot> snapshots = manager.List();
    for (size_t i = 0; i < snapshots.Count(); ++i) {
        const JobSnapshot& snapshot = snapshots[i];
        if (snapshot.state != JobState::Running) {
            continue;
        }
        const ULONGLONG elapsed = GetTickCount64() - startTime;
        const uint32_t remaining = elapsed >= static_cast<ULONGLONG>(timeoutMilliseconds)
            ? 0
            : static_cast<uint32_t>(static_cast<ULONGLONG>(timeoutMilliseconds) - elapsed);
        if (!manager.WaitForFinish(snapshot.identifier, remaining, nullptr)) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool ParseCommandLine(const Array<String>& arguments, ApplicationOptions& options, String& problem) {
    options = ApplicationOptions();
    problem.Clear();
    for (size_t i = 0; i < arguments.Count(); ++i) {
        const String& argument = arguments[i];
        if (argument == "--version") {
            options.showVersion = true;
        } else if (argument == "--help") {
            options.showHelp = true;
        } else if (argument == "--config") {
            if (i + 1 >= arguments.Count() || arguments[i + 1].IsEmpty()) {
                problem = "--config needs a file name";
                return false;
            }
            ++i;
            options.configurationFile = arguments[i];
        } else {
            problem = String("Unknown argument: ") + argument;
            return false;
        }
    }
    return true;
}

String HelpText() {
    return String(
        "usage: harmonyos-mcp [--config FILE] [--version] [--help]\n"
        "\n"
        "Serves the Model Context Protocol on stdin and stdout.\n"
        "\n"
        "  --config FILE   JSON configuration file (default: the variable HARMONY_MCP_CONFIG)\n"
        "  --version       print the version\n"
        "  --help          print this text\n");
}

bool RegisterTools(ToolRegistry& registry) {
    return registry.Add(CreateEnvironmentDoctorTool())
        && registry.Add(CreateJobStatusTool())
        && registry.Add(CreateEmulatorListTool())
        && registry.Add(CreateEmulatorCreateTool())
        && registry.Add(CreateEmulatorStartTool())
        && registry.Add(CreateEmulatorStopTool())
        && registry.Add(CreateEmulatorDeleteTool())
        && registry.Add(CreateEmulatorImageInstallTool())
        && registry.Add(CreateEmulatorSimulateTool())
        && registry.Add(CreateDeviceListTool())
        && registry.Add(CreateDeviceConnectTool())
        && registry.Add(CreateDeviceInfoTool())
        && registry.Add(CreateDeviceFileTool())
        && registry.Add(CreateDeviceForwardTool())
        && registry.Add(CreateDeviceShellTool())
        && registry.Add(CreateProjectCreateTool())
        && registry.Add(CreateProjectInfoTool())
        && registry.Add(CreateProjectDependenciesTool())
        && registry.Add(CreateProjectBuildTool())
        && registry.Add(CreateProjectCleanTool())
        && registry.Add(CreateProjectLintTool())
        && registry.Add(CreateAppRunTool())
        && registry.Add(CreateAppInstallTool())
        && registry.Add(CreateAppUninstallTool())
        && registry.Add(CreateAppLaunchTool())
        && registry.Add(CreateAppStopTool())
        && registry.Add(CreateAppInfoTool())
        && registry.Add(CreateUiTreeTool())
        && registry.Add(CreateUiScreenshotTool())
        && registry.Add(CreateUiActionTool())
        && registry.Add(CreateUiWaitTool())
        && registry.Add(CreateLogReadTool())
        && registry.Add(CreateCrashReadTool())
        && registry.Add(CreatePerfSnapshotTool())
        && registry.Add(CreateTestRunTool())
        && registry.Add(CreateDocsSearchTool())
        && registry.Add(CreateDocsReadTool())
        && registry.Add(CreateI18nCheckTool())
        && registry.Add(CreateI18nScreenshotsTool());
}

int RunApplication(const Configuration& configuration, void* inputHandle, void* outputHandle) {
    // Destruction order matters: the server and the jobs go before the writer and the registry.
    ToolRegistry registry;
    if (!RegisterTools(registry)) {
        return 1;
    }
    JobManager jobs;
    LineWriter writer(outputHandle);
    ToolContext context;
    context.configuration = &configuration;
    context.jobs = &jobs;
    ServerOptions serverOptions;
    serverOptions.name = "harmonyos-mcp";
    serverOptions.title = "HarmonyOS MCP";
    serverOptions.version = HARMONY_MCP_VERSION;
    serverOptions.instructions = instructionsText;
    Server server(serverOptions, registry, context, writer);
    LineReader reader(inputHandle);

    for (;;) {
        String line;
        const LineStatus status = reader.ReadLine(line);
        if (status == LineStatus::End) {
            break;
        }
        if (status == LineStatus::TooLong) {
            server.ReportOversizedMessage();
        } else {
            server.ProcessMessage(line);
        }
        if (writer.HasFailed()) {
            break;
        }
    }

    server.CancelAll();
    bool finished = server.WaitForIdle(shutdownMilliseconds);
    jobs.CancelAll();
    finished = WaitForJobs(jobs, shutdownMilliseconds) && finished;
    if (!finished) {
        // A tool hangs and the destructors would wait for it forever.
        TerminateProcess(GetCurrentProcess(), 0);
    }
    return 0;
}

}  // namespace HarmonyMcp
