#include "scheduler.h"

#include <algorithm>
#include <map>
#include <set>

namespace {

// 判断码位是否属于需要按双列宽度显示的区域（与原 Python 版阈值一致）。
bool is_wide_codepoint(unsigned int cp) {
    return cp > 0x2E80;
}

// 去掉行尾多余空格。
std::string rstrip(const std::string& text) {
    std::size_t end = text.find_last_not_of(' ');
    return end == std::string::npos ? std::string() : text.substr(0, end + 1);
}

}  // namespace

Scheduler::Scheduler(std::vector<Course>& courses, std::vector<Classroom>& classrooms)
    : courses_(courses), classrooms_(classrooms) {
    assignments_.reserve(courses_.size());
}

int Scheduler::display_width(const std::string& text) {
    int width = 0;
    for (std::size_t i = 0; i < text.size();) {
        unsigned char lead = static_cast<unsigned char>(text[i]);
        unsigned int cp = 0;
        std::size_t len = 1;

        if (lead < 0x80) {
            cp = lead;
            len = 1;
        } else if ((lead >> 5) == 0x06) {
            cp = lead & 0x1Fu;
            len = 2;
        } else if ((lead >> 4) == 0x0E) {
            cp = lead & 0x0Fu;
            len = 3;
        } else if ((lead >> 3) == 0x1E) {
            cp = lead & 0x07u;
            len = 4;
        } else {
            // 非法起始字节，按单列处理，避免死循环。
            ++i;
            width += 1;
            continue;
        }

        for (std::size_t k = 1; k < len && i + k < text.size(); ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
        }
        i += len;
        width += is_wide_codepoint(cp) ? 2 : 1;
    }
    return width;
}

std::string Scheduler::pad(const std::string& text, int width) {
    int blanks = width - display_width(text);
    if (blanks < 1) {
        blanks = 1;
    }
    return text + std::string(static_cast<std::size_t>(blanks), ' ');
}

std::string Scheduler::find_conflict(const TimeSlot& slot, const Course& course,
                                     const Classroom& classroom) const {
    for (const Assignment& record : assignments_) {
        if (!(record.slot == slot)) {
            continue;
        }
        if (record.classroom == &classroom) {
            return "教室 " + classroom.name + " 该时段已被占用";
        }
        if (record.course->teacher == course.teacher) {
            return "教师 " + course.teacher + " 该时段已有课";
        }
    }
    return std::string();
}

bool Scheduler::already_on_day(const Course& course, int day) const {
    for (const TimeSlot& slot : course.slots) {
        if (slot.day == day) {
            return true;
        }
    }
    return false;
}

void Scheduler::place(Course& course, const TimeSlot& slot, Classroom& classroom) {
    assignments_.push_back(Assignment{slot, &course, &classroom});
    course.slots.push_back(slot);
}

std::vector<Course*> Scheduler::schedule() {
    std::vector<TimeSlot> grid = build_time_grid();

    std::vector<Course*> ordered;
    ordered.reserve(courses_.size());
    for (Course& course : courses_) {
        ordered.push_back(&course);
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](const Course* lhs, const Course* rhs) {
                         return lhs->students > rhs->students;
                     });

    std::vector<Classroom*> rooms;
    rooms.reserve(classrooms_.size());
    for (Classroom& room : classrooms_) {
        rooms.push_back(&room);
    }
    std::stable_sort(rooms.begin(), rooms.end(),
                     [](const Classroom* lhs, const Classroom* rhs) {
                         return lhs->capacity < rhs->capacity;
                     });

    std::vector<Course*> unscheduled;

    for (Course* course : ordered) {
        int placed = 0;
        for (const TimeSlot& slot : grid) {
            if (placed >= course->hours) {
                break;
            }
            if (already_on_day(*course, slot.day)) {
                continue;
            }
            for (Classroom* room : rooms) {
                if (!room->can_hold(*course)) {
                    continue;
                }
                if (find_conflict(slot, *course, *room).empty()) {
                    place(*course, slot, *room);
                    ++placed;
                    break;
                }
            }
        }
        if (placed < course->hours) {
            unscheduled.push_back(course);
        }
    }

    return unscheduled;
}

std::pair<int, int> Scheduler::stats() const {
    std::set<std::string> used;
    for (const Assignment& record : assignments_) {
        used.insert(record.classroom->name);
    }
    return std::make_pair(static_cast<int>(assignments_.size()),
                          static_cast<int>(used.size()));
}

std::string Scheduler::render() const {
    std::vector<TimeSlot> grid = build_time_grid();

    std::set<int> day_set;
    std::set<int> period_set;
    for (const TimeSlot& slot : grid) {
        day_set.insert(slot.day);
        period_set.insert(slot.period);
    }

    std::map<std::pair<int, int>, std::vector<std::string>> cells;
    for (const Assignment& record : assignments_) {
        std::pair<int, int> key(record.slot.day, record.slot.period);
        cells[key].push_back(record.course->name + "@" + record.classroom->name);
    }
    for (auto& entry : cells) {
        std::sort(entry.second.begin(), entry.second.end());
    }

    const int col = 18;
    std::string header(7, ' ');
    for (int period : period_set) {
        header += pad("第" + std::to_string(period) + "节", col);
    }

    std::vector<std::string> lines;
    lines.push_back("课程表");
    lines.push_back(std::string(static_cast<std::size_t>(display_width(header)), '='));
    lines.push_back(header);

    for (int day : day_set) {
        std::vector<std::vector<std::string>> columns;
        std::size_t height = 1;
        for (int period : period_set) {
            auto it = cells.find(std::make_pair(day, period));
            if (it == cells.end()) {
                columns.emplace_back(1, "-");
            } else {
                columns.push_back(it->second);
            }
            height = std::max(height, columns.back().size());
        }

        for (std::size_t i = 0; i < height; ++i) {
            std::string label = (i == 0) ? pad("周" + std::to_string(day), 7)
                                         : std::string(7, ' ');
            std::string line = label;
            for (const std::vector<std::string>& column : columns) {
                line += pad(i < column.size() ? column[i] : std::string(), col);
            }
            lines.push_back(rstrip(line));
        }
    }

    std::string text;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i != 0) {
            text += "\n";
        }
        text += lines[i];
    }
    return text;
}
