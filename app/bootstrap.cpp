#include "app/main_window.h"
#include "app/session.h"
#include "app/text.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <fstream>
#include <stdexcept>
#include <string>

namespace {

using smartschedule::EntityId;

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

// Development fixture used by the automated smoke test and demos. It writes
// through the same services as the interface, never by direct SQL.
EntityId teacherByCode(const smartschedule::ScheduleContext& context, const char* code) {
    for (const auto& teacher : context.teachers)
        if (teacher.data().code == code) return teacher.id();
    return 0;
}

EntityId groupByCode(const smartschedule::ScheduleContext& context, const char* code) {
    for (const auto& group : context.groups)
        if (group.data().code == code) return group.id();
    return 0;
}

EntityId classroomByCode(const smartschedule::ScheduleContext& context, const char* code) {
    for (const auto& room : context.classrooms)
        if (room.data().code == code) return room.id();
    return 0;
}

EntityId courseByCode(const smartschedule::ScheduleContext& context, const char* code) {
    for (const auto& course : context.courses)
        if (course.data().code == code) return course.id();
    return 0;
}

void seedDemoData(smartschedule::desktop::Session& session) {
    using namespace smartschedule;
    if (!session.configured()) {
        SemesterSettings::AllowedSlots slots;
        for (int weekday = 1; weekday <= 5; ++weekday)
            for (int period = 1; period <= 10; ++period) slots.emplace(weekday, period);
        session.apply(CatalogMutation{
            ConfigureSemester{SemesterSettings(LocalDate(2026, 8, 31), 18, 10, std::move(slots))}});
    }
    if (session.context().teachers.empty()) {
        session.apply(CatalogMutation{Create<TeacherData>{{"T01", "王老师", {}}}});
        session.apply(CatalogMutation{Create<TeacherData>{{"T02", "李老师", {}}}});
    }
    if (session.context().groups.empty()) {
        session.apply(CatalogMutation{Create<StudentGroupData>{{"G01", "软件一班", 40}}});
        session.apply(CatalogMutation{Create<StudentGroupData>{{"G02", "软件二班", 36}}});
    }
    if (session.context().classrooms.empty()) {
        session.apply(
            CatalogMutation{Create<ClassroomData>{{"R01", "教学楼 A101", 50, RoomType::General, {}}}});
        session.apply(CatalogMutation{Create<ClassroomData>{{"R02", "实验楼 B201", 40, RoomType::Lab, {}}}});
    }
    if (session.context().courses.empty()) {
        const EntityId t01 = teacherByCode(session.context(), "T01");
        const EntityId t02 = teacherByCode(session.context(), "T02");
        const EntityId g01 = groupByCode(session.context(), "G01");
        const EntityId g02 = groupByCode(session.context(), "G02");
        session.apply(CatalogMutation{Create<CourseData>{
            CourseData{"C01", "数据结构", t01, g01, 4, 2, RoomType::General, WeekPattern(1, 18)}}});
        session.apply(CatalogMutation{Create<CourseData>{
            CourseData{"C02", "操作系统", t02, g01, 4, 2, RoomType::General, WeekPattern(1, 18)}}});
        session.apply(CatalogMutation{Create<CourseData>{
            CourseData{"C03", "数据库原理", t01, g02, 4, 2, RoomType::General, WeekPattern(1, 18)}}});
    }
    if (session.context().currentEntries.empty()) {
        const EntityId room = classroomByCode(session.context(), "R01");
        const std::pair<const char*, std::pair<int, int>> placements[] = {
            {"C01", {1, 1}}, {"C01", {3, 1}}, {"C02", {2, 3}}, {"C02", {4, 3}}, {"C03", {5, 5}}};
        for (const auto& [code, slot] : placements) {
            const EntityId course = courseByCode(session.context(), code);
            session.apply(ManualScheduleMutation{Create<ScheduleEntryData>{
                ScheduleEntryData{course, room, TimeSlot(slot.first, slot.second, 2)}}});
        }
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    bool smoke = false, seedDemo = false;
    std::filesystem::path databasePath, resultPath;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    for (int i = 1; i < argc; ++i) {
        const std::wstring argument(argv[i]);
        if (argument == L"--smoke-test") smoke = true;
        else if (argument == L"--seed-demo") seedDemo = true;
        else if (argument == L"--database" && i + 1 < argc) databasePath = argv[++i];
        else if (argument == L"--result" && i + 1 < argc) resultPath = argv[++i];
        else {
            LocalFree(argv);
            return 2;
        }
    }
    LocalFree(argv);
    // This test confirms a plan; never default to the user's normal database.
    if (smoke && (databasePath.empty() || resultPath.empty() || !seedDemo)) return 2;
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        ComRuntime com;
        INITCOMMONCONTROLSEX controls{};
        controls.dwSize = sizeof(controls);
        controls.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
        InitCommonControlsEx(&controls);
        if (databasePath.empty()) databasePath = defaultDatabasePath();
        smartschedule::desktop::Session session(databasePath);
        if (seedDemo) seedDemoData(session);
        smartschedule::desktop::MainWindow window(session, smoke, resultPath);
        return window.run(instance, showCommand);
    } catch (const std::exception& error) {
        if (smoke) {
            if (!resultPath.empty()) {
                std::ofstream output(resultPath);
                output << "Startup failed: " << error.what();
            }
        } else {
            MessageBoxW(nullptr, smartschedule::desktop::toWide(error.what()).c_str(),
                        L"SmartSchedule 启动失败", MB_OK | MB_ICONERROR);
        }
        return 1;
    }
}
