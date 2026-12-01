#include "timetable.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>

namespace {

const PeriodInfo kPeriods[kPeriodCount] = {
    {"08:30", "09:10"}, {"09:15", "09:55"}, {"10:15", "10:55"}, {"11:00", "11:40"},
    {"11:45", "12:25"}, {"14:00", "14:40"}, {"14:45", "15:25"}, {"15:45", "16:25"},
    {"16:30", "17:10"}, {"17:15", "17:55"}, {"18:00", "18:40"}, {"19:00", "19:40"},
    {"19:40", "20:20"}, {"20:30", "21:10"},
};

std::vector<std::string> Split(const std::string& line, char sep) {
    std::vector<std::string> parts;
    std::string current;
    for (char ch : line) {
        if (ch == sep) {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    parts.push_back(current);
    return parts;
}

int ToInt(const std::string& text, int fallback) {
    if (text.empty()) {
        return fallback;
    }
    return std::atoi(text.c_str());
}

}  // namespace

const PeriodInfo* PeriodTable() {
    return kPeriods;
}

const wchar_t* WeekRuleLabel(int rule) {
    switch (rule) {
        case WEEK_ODD:
            return L"单周";
        case WEEK_EVEN:
            return L"双周";
        case WEEK_RANGE:
            return L"指定周次";
        default:
            return L"每周";
    }
}

bool CourseItem::ActiveOn(int week) const {
    if (week < 1 || week > 30) {
        return false;
    }
    if (week < weekFrom || week > weekTo) {
        return false;
    }
    if (rule == WEEK_ODD) {
        return (week % 2) == 1;
    }
    if (rule == WEEK_EVEN) {
        return (week % 2) == 0;
    }
    return true;
}

void Timetable::RecomputeCurrentWeek() {
    SYSTEMTIME now = {};
    GetLocalTime(&now);

    std::tm start = {};
    start.tm_year = startYear - 1900;
    start.tm_mon = startMonth - 1;
    start.tm_mday = startDay;
    start.tm_hour = 0;
    start.tm_min = 0;
    start.tm_isdst = -1;

    std::tm today = {};
    today.tm_year = static_cast<int>(now.wYear) - 1900;
    today.tm_mon = static_cast<int>(now.wMonth) - 1;
    today.tm_mday = static_cast<int>(now.wDay);
    today.tm_hour = 0;
    today.tm_min = 0;
    today.tm_isdst = -1;

    const std::time_t startTime = std::mktime(&start);
    const std::time_t todayTime = std::mktime(&today);
    if (startTime == static_cast<std::time_t>(-1) || todayTime == static_cast<std::time_t>(-1)) {
        currentWeek = 1;
        return;
    }

    const long long seconds = static_cast<long long>(todayTime) - static_cast<long long>(startTime);
    long long days = seconds / 86400;
    if (seconds < 0 && (seconds % 86400) != 0) {
        --days;
    }

    int week = static_cast<int>(days / 7) + 1;
    if (week < 1) {
        week = 1;
    }
    if (week > totalWeeks) {
        week = totalWeeks;
    }
    currentWeek = week;
}

void Timetable::SeedSample() {
    items.clear();

    auto add = [this](const char* name, const char* teacher, const char* room, int day,
                      int period, int span, int rule, int from, int to, int color) {
        CourseItem item;
        item.name = name;
        item.teacher = teacher;
        item.room = room;
        item.day = day;
        item.period = period;
        item.span = span;
        item.rule = rule;
        item.weekFrom = from;
        item.weekTo = to;
        item.color = color;
        items.push_back(item);
    };

    add("离散数学", "周敏", "C-5-237", 1, 1, 2, WEEK_ALL, 1, 18, 0);
    add("大学英语", "李静", "B-3-108", 1, 3, 2, WEEK_ALL, 1, 18, 1);
    add("概率论与数理统计", "王海涛", "C-5-201", 2, 3, 2, WEEK_ALL, 1, 18, 2);
    add("数据结构", "张伟", "A-2-305", 2, 6, 2, WEEK_ODD, 1, 17, 3);
    add("体育", "陈刚", "体育馆", 3, 5, 2, WEEK_ALL, 1, 18, 4);
    add("毛泽东思想和中国特色社会主义理论体系概论", "刘建军", "C-5-108", 4, 8, 2, WEEK_ALL, 1, 18, 5);
    add("生成式人工智能导论", "赵敏", "C-5-316", 5, 11, 2, WEEK_RANGE, 6, 14, 1);
    add("计算机网络", "王强", "A-2-201", 5, 1, 2, WEEK_EVEN, 1, 18, 2);
    add("创新创业实践", "孙丽", "创客空间", 6, 3, 3, WEEK_RANGE, 3, 12, 0);
}

void Timetable::Load(const std::wstring& path) {
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || file == nullptr) {
        return;
    }

    std::string content;
    char buffer[512] = {};
    while (std::fgets(buffer, sizeof(buffer), file) != nullptr) {
        content += buffer;
    }
    std::fclose(file);

    std::vector<CourseItem> loaded;
    std::istringstream stream(content);
    std::string line;
    int year = startYear;
    int month = startMonth;
    int day = startDay;
    int weeks = totalWeeks;

    while (std::getline(stream, line)) {
        if (line.empty()) {
            continue;
        }
        if (line.rfind("#semester", 0) == 0) {
            std::istringstream header(line.substr(9));
            header >> year >> month >> day >> weeks;
            continue;
        }
        const std::vector<std::string> parts = Split(line, '|');
        if (parts.size() < 10) {
            continue;
        }
        CourseItem item;
        item.name = parts[0];
        item.teacher = parts[1];
        item.room = parts[2];
        item.day = ToInt(parts[3], 1);
        item.period = ToInt(parts[4], 1);
        item.span = ToInt(parts[5], 2);
        item.rule = ToInt(parts[6], WEEK_ALL);
        item.weekFrom = ToInt(parts[7], 1);
        item.weekTo = ToInt(parts[8], weeks);
        item.color = ToInt(parts[9], 0);
        loaded.push_back(item);
    }

    if (!loaded.empty()) {
        items = loaded;
    }
    startYear = year;
    startMonth = month;
    startDay = day;
    totalWeeks = weeks;
}

void Timetable::Save(const std::wstring& path) const {
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"wb") != 0 || file == nullptr) {
        return;
    }

    std::fprintf(file, "#semester %d %d %d %d\n", startYear, startMonth, startDay, totalWeeks);
    for (const CourseItem& item : items) {
        std::fprintf(file, "%s|%s|%s|%d|%d|%d|%d|%d|%d|%d\n", item.name.c_str(),
                     item.teacher.c_str(), item.room.c_str(), item.day, item.period, item.span,
                     item.rule, item.weekFrom, item.weekTo, item.color);
    }
    std::fclose(file);
}
