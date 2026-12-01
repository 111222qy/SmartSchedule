// 课表数据模型：课程条目、周次规则、学期配置与本地存档。

#pragma once

#include <string>
#include <vector>

// 每天的上课时段（与教务处作息一致）。
struct PeriodInfo {
    const char* begin;
    const char* end;
};

const int kPeriodCount = 14;
const PeriodInfo* PeriodTable();

// 周次规则。
enum WeekRule {
    WEEK_ALL = 0,    // 每周
    WEEK_ODD = 1,    // 单周
    WEEK_EVEN = 2,   // 双周
    WEEK_RANGE = 3,  // 指定连续周次
};

const wchar_t* WeekRuleLabel(int rule);

// 一条课程安排。
struct CourseItem {
    std::string name;
    std::string teacher;
    std::string room;

    int day = 1;         // 1=周一 … 7=周日
    int period = 1;      // 起始节次
    int span = 2;        // 连续节数

    int rule = WEEK_ALL;
    int weekFrom = 1;
    int weekTo = 20;

    int color = 0;       // 配色下标

    // 该课程在第 week 周是否有课。
    bool ActiveOn(int week) const;
};

// 整张课表 + 学期设置。
struct Timetable {
    std::vector<CourseItem> items;

    int startYear = 2026;
    int startMonth = 9;
    int startDay = 1;
    int totalWeeks = 20;

    int currentWeek = 1;  // 由系统时钟推算

    // 按系统时钟重新推算当前周。
    void RecomputeCurrentWeek();

    // 读取 / 保存本地存档。
    void Load(const std::wstring& path);
    void Save(const std::wstring& path) const;

    // 内置示例数据。
    void SeedSample();
};
