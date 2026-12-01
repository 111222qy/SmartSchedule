// SmartSchedule 数据模型。
//
// 定义排课系统中最基础的三个实体：时间段、课程、教室。
// 本模块不包含任何排课逻辑，只负责描述数据结构。

#pragma once

#include <string>
#include <vector>

// 一个可排课的时间段：第 day 天第 period 节课。
struct TimeSlot {
    int day;
    int period;

    TimeSlot(int d, int p) : day(d), period(p) {}

    bool operator==(const TimeSlot& other) const {
        return day == other.day && period == other.period;
    }
};

// 一门待安排的课程。
struct Course {
    std::string name;              // 课程名
    std::string teacher;           // 任课教师
    int students;                  // 选课人数，用于匹配教室容量
    int hours;                     // 每周需要安排的课时数
    std::vector<TimeSlot> slots;   // 已分配的时间段

    Course(std::string course_name, std::string course_teacher,
           int course_students, int course_hours)
        : name(std::move(course_name)),
          teacher(std::move(course_teacher)),
          students(course_students),
          hours(course_hours) {}
};

// 一间可用于上课的教室。
struct Classroom {
    std::string name;
    int capacity;

    Classroom(std::string room_name, int room_capacity)
        : name(std::move(room_name)), capacity(room_capacity) {}

    // 教室容量是否装得下这门课的选课人数。
    bool can_hold(const Course& course) const {
        return capacity >= course.students;
    }
};

// 生成一周的可选时间段，默认周一至周五、每天 4 节。
std::vector<TimeSlot> build_time_grid(int days = 5, int periods = 4);
