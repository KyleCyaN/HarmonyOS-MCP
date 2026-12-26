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
#include "Tools/WindowTools.h"
#include "Tools/ToolSupport.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

struct InputLoop {
    Server& server;
    void* handle;

    static void Run(void* context) {
        auto& loop = *static_cast<InputLoop*>(context);
        LineReader reader(loop.handle);
        while (!loop.server.OutputFailed()) {
            String line;
            const LineStatus status = reader.ReadLine(line);
            if (status == LineStatus::Failed) {
                loop.server.AbortOutput();
                return;
            }
            if (status == LineStatus::End || loop.server.OutputFailed()) {
                return;
            }
            if (status == LineStatus::TooLong) {
                loop.server.ReportOversizedMessage();
            } else {
                loop.server.ProcessMessage(line);
            }
        }
    }
};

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
        && registry.Add(WithBackgroundWait(CreateEmulatorListTool))
        && registry.Add(WithBackgroundWait(CreateEmulatorCreateTool))
        && registry.Add(CreateEmulatorStartTool())
        && registry.Add(WithBackgroundWait(CreateEmulatorStopTool))
        && registry.Add(WithBackgroundWait(CreateEmulatorDeleteTool))
        && registry.Add(CreateEmulatorImageInstallTool())
        && registry.Add(WithBackgroundWait(CreateEmulatorSimulateTool))
        && registry.Add(WithBackgroundWait(CreateDeviceListTool))
        && registry.Add(WithBackgroundWait(CreateDeviceConnectTool))
        && registry.Add(WithBackgroundWait(CreateDeviceInfoTool))
        && registry.Add(WithBackgroundWait(CreateDeviceFileTool))
        && registry.Add(CreateDeviceForwardTool())
        && registry.Add(WithBackgroundWait(CreateDeviceShellTool))
        && registry.Add(CreateProjectCreateTool())
        && registry.Add(CreateProjectInfoTool())
        && registry.Add(CreateProjectDependenciesTool())
        && registry.Add(CreateProjectBuildTool())
        && registry.Add(CreateProjectCleanTool())
        && registry.Add(CreateProjectLintTool())
        && registry.Add(CreateAppRunTool())
        && registry.Add(WithBackgroundWait(CreateAppInstallTool))
        && registry.Add(WithBackgroundWait(CreateAppUninstallTool))
        && registry.Add(WithBackgroundWait(CreateAppLaunchTool))
        && registry.Add(WithBackgroundWait(CreateAppStopTool))
        && registry.Add(WithBackgroundWait(CreateAppInfoTool))
        && registry.Add(CreateUiTreeTool())
        && registry.Add(CreateUiScreenshotTool())
        && registry.Add(WithBackgroundWait(CreateUiActionTool))
        && registry.Add(CreateUiWaitTool())
        && RegisterWindowTools(registry)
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
    InputLoop loop{server, inputHandle};
    Thread input;
    if (!input.Start(InputLoop::Run, &loop)) {
        return 1;
    }
    while (!input.Wait(100)) {
        if (server.OutputFailed()) {
            server.AbortOutput();
            CancelSynchronousIo(input.Handle());
        }
    }

    const uint64_t shutdown = GetTickCount64();
    if (!DrainSession(server, jobs, shutdown)) {
        // A tool hangs and the destructors would wait for it forever.
        TerminateProcess(GetCurrentProcess(), 1);
        return 1;
    }
    const uint64_t deadline = shutdown + shutdownBudgetMilliseconds;
    const uint64_t releaseLimit = GetTickCount64() + 2000;
    registry.EndSession(configuration, releaseLimit < deadline ? releaseLimit : deadline);
    return server.OutputFailed() ? 1 : 0;
}

bool DrainSession(Server& server, JobManager& jobs, uint64_t start) {
    if (server.OutputFailed()) {
        server.CancelAll();
    } else {
        server.EndInput();
    }
    jobs.CancelAll();
    // Workers and jobs clean up concurrently. Share one deadline and keep
    // draining replies which were already ready when stdin reached EOF.
    bool finished = false;
    while (!(finished = server.WaitForIdle(50))) {
        const uint64_t elapsed = GetTickCount64() - start;
        if (server.OutputFailed() || (elapsed >= 1500 && server.OutputStalled(1500)) || elapsed >= shutdownBudgetMilliseconds) {
            server.AbortOutput();
        }
        if (elapsed >= shutdownBudgetMilliseconds) {
            break;
        }
    }
    const uint64_t elapsed = GetTickCount64() - start;
    const uint32_t remaining = elapsed >= shutdownBudgetMilliseconds ? 0 :
        static_cast<uint32_t>(shutdownBudgetMilliseconds - elapsed);
    return WaitForJobs(jobs, remaining) && finished;
}

}  // namespace HarmonyMcp
