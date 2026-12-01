// SmartSchedule 排课核心。
//
// 提供冲突检测与贪心排课算法，并负责把结果渲染成文本课表。
//
// 排课策略：按选课人数从多到少依次处理，每门课优先占用靠前的时段；
// 同时限制同一门课同一天最多安排一节，让课表在一周内分布得更均匀。

#pragma once

#include <string>
#include <utility>
#include <vector>

#include "models.h"

// 一条排课结果：某门课在某个时段占用某间教室。
struct Assignment {
    TimeSlot slot;
    Course* course;
    Classroom* classroom;
};

class Scheduler {
public:
    Scheduler(std::vector<Course>& courses, std::vector<Classroom>& classrooms);

    // 检查把 course 排到 slot + classroom 是否冲突。
    // 返回冲突原因字符串；无冲突时返回空串。
    std::string find_conflict(const TimeSlot& slot, const Course& course,
                              const Classroom& classroom) const;

    // 同一门课同一天是否已经排过。
    bool already_on_day(const Course& course, int day) const;

    // 登记一条排课记录。
    void place(Course& course, const TimeSlot& slot, Classroom& classroom);

    // 贪心排课，返回课时未排满的课程指针列表。
    std::vector<Course*> schedule();

    // 返回已排课时数与实际占用的教室数量。
    std::pair<int, int> stats() const;

    // 把排课结果渲染成一张对齐的文本课表。
    std::string render() const;

    // 排课结果，供界面层读取。
    const std::vector<Assignment>& assignments() const { return assignments_; }

    // 计算字符串在终端里的显示宽度：中文按 2 列算。
    static int display_width(const std::string& text);

    // 按显示宽度在右侧补空格，保证中文列对齐。
    static std::string pad(const std::string& text, int width);

private:
    std::vector<Course>& courses_;
    std::vector<Classroom>& classrooms_;
    std::vector<Assignment> assignments_;
};
