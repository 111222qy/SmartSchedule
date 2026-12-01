#include "schedule.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool periods_overlap(const course *left, const course *right) {
    return left->weekday == right->weekday
        && left->start_period <= right->end_period
        && right->start_period <= left->end_period;
}

static void sort_by_start_period(course *courses, size_t count) {
    for (size_t index = 1; index < count; ++index) {
        course current = courses[index];
        size_t position = index;

        while (position > 0
            && courses[position - 1].start_period > current.start_period) {
            courses[position] = courses[position - 1];
            --position;
        }
        courses[position] = current;
    }
}

static bool contains_case_insensitive(const char *text, const char *keyword) {
    if (text == NULL || keyword == NULL || keyword[0] == '\0') {
        return false;
    }

    for (const char *start = text; *start != '\0'; ++start) {
        const char *text_cursor = start;
        const char *keyword_cursor = keyword;

        while (*text_cursor != '\0' && *keyword_cursor != '\0'
            && tolower((unsigned char)*text_cursor)
                == tolower((unsigned char)*keyword_cursor)) {
            ++text_cursor;
            ++keyword_cursor;
        }
        if (*keyword_cursor == '\0') {
            return true;
        }
    }
    return false;
}

static bool equals_case_insensitive(const char *left, const char *right) {
    if (left == NULL || right == NULL) {
        return false;
    }

    while (*left != '\0' && *right != '\0') {
        if (tolower((unsigned char)*left) != tolower((unsigned char)*right)) {
            return false;
        }
        ++left;
        ++right;
    }
    return *left == *right;
}

static void sort_by_weekday_and_period(course *courses, size_t count) {
    for (size_t index = 1; index < count; ++index) {
        course current = courses[index];
        size_t position = index;

        while (position > 0) {
            const course *previous = &courses[position - 1];
            bool should_move = previous->weekday > current.weekday
                || (previous->weekday == current.weekday
                    && previous->start_period > current.start_period);
            if (!should_move) {
                break;
            }
            courses[position] = courses[position - 1];
            --position;
        }
        courses[position] = current;
    }
}

void schedule_init(smart_schedule *schedule) {
    if (schedule != NULL) {
        schedule->count = 0;
    }
}

schedule_status course_init(
    course *item,
    const char *name,
    int weekday,
    int start_period,
    int end_period,
    const char *room
) {
    if (item == NULL || name == NULL || room == NULL || name[0] == '\0') {
        return SCHEDULE_INVALID_ARGUMENT;
    }
    if (weekday < 1 || weekday > 7 || start_period < 1 || end_period < start_period) {
        return SCHEDULE_INVALID_ARGUMENT;
    }
    if (strlen(name) >= COURSE_NAME_CAPACITY || strlen(room) >= COURSE_ROOM_CAPACITY) {
        return SCHEDULE_INVALID_ARGUMENT;
    }

    snprintf(item->name, sizeof(item->name), "%s", name);
    item->weekday = weekday;
    item->start_period = start_period;
    item->end_period = end_period;
    snprintf(item->room, sizeof(item->room), "%s", room);
    return SCHEDULE_OK;
}

bool schedule_has_conflict(const smart_schedule *schedule, const course *candidate) {
    if (schedule == NULL || candidate == NULL) {
        return false;
    }

    for (size_t index = 0; index < schedule->count; ++index) {
        if (periods_overlap(&schedule->courses[index], candidate)) {
            return true;
        }
    }
    return false;
}

schedule_status schedule_add_course(smart_schedule *schedule, const course *item) {
    if (schedule == NULL || item == NULL) {
        return SCHEDULE_INVALID_ARGUMENT;
    }
    if (schedule->count >= SCHEDULE_MAX_COURSES) {
        return SCHEDULE_FULL;
    }
    if (schedule_has_conflict(schedule, item)) {
        return SCHEDULE_CONFLICT;
    }

    schedule->courses[schedule->count] = *item;
    ++schedule->count;
    return SCHEDULE_OK;
}

schedule_status schedule_remove_course(smart_schedule *schedule, const char *name) {
    if (schedule == NULL || name == NULL || name[0] == '\0') {
        return SCHEDULE_INVALID_ARGUMENT;
    }

    for (size_t index = 0; index < schedule->count; ++index) {
        if (!equals_case_insensitive(schedule->courses[index].name, name)) {
            continue;
        }
        /*
         * Shift the remaining courses one slot forward so the array stays
         * compact. memmove is used because the two ranges overlap.
         */
        size_t tail = schedule->count - index - 1;
        if (tail > 0) {
            memmove(
                &schedule->courses[index],
                &schedule->courses[index + 1],
                tail * sizeof(course)
            );
        }
        --schedule->count;
        memset(&schedule->courses[schedule->count], 0, sizeof(course));
        return SCHEDULE_OK;
    }

    return SCHEDULE_NOT_FOUND;
}

size_t schedule_courses_for_day(
    const smart_schedule *schedule,
    int weekday,
    course *output,
    size_t output_capacity
) {
    if (schedule == NULL || output == NULL || output_capacity == 0
        || weekday < 1 || weekday > 7) {
        return 0;
    }

    size_t count = 0;
    for (size_t index = 0; index < schedule->count && count < output_capacity; ++index) {
        if (schedule->courses[index].weekday == weekday) {
            output[count] = schedule->courses[index];
            ++count;
        }
    }
    sort_by_start_period(output, count);
    return count;
}

size_t schedule_search_courses(
    const smart_schedule *schedule,
    const char *keyword,
    course *output,
    size_t output_capacity
) {
    if (schedule == NULL || keyword == NULL || output == NULL
        || output_capacity == 0 || keyword[0] == '\0') {
        return 0;
    }

    size_t count = 0;
    for (size_t index = 0; index < schedule->count && count < output_capacity; ++index) {
        const course *item = &schedule->courses[index];
        if (contains_case_insensitive(item->name, keyword)
            || contains_case_insensitive(item->room, keyword)) {
            output[count] = *item;
            ++count;
        }
    }
    sort_by_weekday_and_period(output, count);
    return count;
}

const char *schedule_status_message(schedule_status status) {
    switch (status) {
        case SCHEDULE_OK:
            return "operation completed";
        case SCHEDULE_INVALID_ARGUMENT:
            return "invalid course data";
        case SCHEDULE_CONFLICT:
            return "course time conflict";
        case SCHEDULE_FULL:
            return "schedule capacity reached";
        case SCHEDULE_NOT_FOUND:
            return "course not found";
        default:
            return "unknown schedule status";
    }
}
