#include "app/main_window.h"
#include "application/baseline_preview.h"
#include "infrastructure/sqlite/database_connection.h"
#include <shellapi.h>
#include <shlobj.h>
#include <fstream>
#include <stdexcept>

namespace {
class ComRuntime {
public:
    ComRuntime() {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
            throw std::runtime_error("COM initialization failed");
    }
    ~ComRuntime() { CoUninitialize(); }
};
std::filesystem::path defaultDatabasePath() {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder)))
        throw std::runtime_error("Cannot locate LocalAppData");
    const std::filesystem::path directory = std::filesystem::path(folder) / L"SmartSchedule";
    CoTaskMemFree(folder);
    std::filesystem::create_directories(directory);
    return directory / L"schedule.db";
}
std::wstring wide(const std::string& text) {
    const int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), count);
    return result;
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    bool smoke = false;
    std::filesystem::path databasePath, resultPath;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    for (int i = 1; i < argc; ++i) {
        const std::wstring argument(argv[i]);
        if (argument == L"--smoke-test") smoke = true;
        else if (argument == L"--database" && i + 1 < argc) databasePath = argv[++i];
        else if (argument == L"--result" && i + 1 < argc) resultPath = argv[++i];
        else { LocalFree(argv); return 2; }
    }
    LocalFree(argv);
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        ComRuntime com;
        if (databasePath.empty()) databasePath = defaultDatabasePath();
        smartschedule::DatabaseConnection database(databasePath);
        database.initialize();
        smartschedule::BaselinePreviewService preview;
        smartschedule::desktop::MainWindow window(preview.exampleContext(), smoke, resultPath);
        return window.run(instance, showCommand);
    } catch (const std::exception& error) {
        if (smoke) {
            if (!resultPath.empty()) { std::ofstream output(resultPath); output << "Startup failed: " << error.what(); }
        } else {
            MessageBoxW(nullptr, wide(error.what()).c_str(), L"SmartSchedule 启动失败", MB_OK | MB_ICONERROR);
        }
        return 1;
    }
}
