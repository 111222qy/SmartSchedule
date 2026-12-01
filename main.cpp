// SmartSchedule 程序入口。
//
// 构造一份样例课程与教室数据，调用排课器，打印课表与统计信息。
//
// 运行方式：
//     SmartSchedule.exe        （Windows，先执行 build.bat 编译）
//     ./SmartSchedule           （Linux / macOS / MinGW）

#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "models.h"
#include "scheduler.h"

namespace {

// 构造用于演示的课程数据。
std::vector<Course> load_sample_courses() {
    return {
        Course("数据结构", "张伟", 120, 3),
        Course("操作系统", "李娜", 90, 3),
        Course("计算机网络", "王强", 60, 2),
        Course("软件工程", "赵敏", 60, 2),
        Course("数据库原理", "陈杰", 45, 2),
    };
}

// 构造用于演示的教室数据。
std::vector<Classroom> load_sample_classrooms() {
    return {
        Classroom("A101", 130),
        Classroom("A102", 100),
        Classroom("B201", 70),
        Classroom("B202", 50),
    };
}

}  // namespace

int main() {
#ifdef _WIN32
    // 源码与字面量均为 UTF-8，让控制台按 UTF-8 解释，避免中文显示为乱码。
    SetConsoleOutputCP(CP_UTF8);
#endif

    std::vector<Course> courses = load_sample_courses();
    std::vector<Classroom> classrooms = load_sample_classrooms();

    Scheduler scheduler(courses, classrooms);
    std::vector<Course*> unscheduled = scheduler.schedule();

    std::cout << scheduler.render() << "\n\n";

    std::pair<int, int> summary = scheduler.stats();
    std::cout << "已排课时：" << summary.first
              << " 节，占用教室：" << summary.second << " 间\n";

    if (!unscheduled.empty()) {
        std::string names;
        for (std::size_t i = 0; i < unscheduled.size(); ++i) {
            if (i != 0) {
                names += "、";
            }
            names += unscheduled[i]->name;
        }
        std::cout << "以下课程课时未排满：" << names << "\n";
    } else {
        std::cout << "全部课程排课完成。\n";
    }

    return 0;
}
