#ifndef SMART_SCHEDULE_H
#define SMART_SCHEDULE_H

#include <stdbool.h>
#include <stddef.h>

#define SCHEDULE_MAX_COURSES 64
#define COURSE_NAME_CAPACITY 64
#define COURSE_ROOM_CAPACITY 32

typedef enum {
    SCHEDULE_OK = 0,
    SCHEDULE_INVALID_ARGUMENT = 1,
    SCHEDULE_CONFLICT = 2,
    SCHEDULE_FULL = 3,
    SCHEDULE_NOT_FOUND = 4
} schedule_status;

typedef struct {
    char name[COURSE_NAME_CAPACITY];
    int weekday;
    int start_period;
    int end_period;
    char room[COURSE_ROOM_CAPACITY];
} course;

typedef struct {
    course courses[SCHEDULE_MAX_COURSES];
    size_t count;
} smart_schedule;

void schedule_init(smart_schedule *schedule);

schedule_status course_init(
    course *item,
    const char *name,
    int weekday,
    int start_period,
    int end_period,
    const char *room
);

bool schedule_has_conflict(const smart_schedule *schedule, const course *candidate);
schedule_status schedule_add_course(smart_schedule *schedule, const course *item);

/*
 * Remove one course by name. The comparison is case-insensitive and the
 * first match is removed. Returns SCHEDULE_OK on success, or
 * SCHEDULE_NOT_FOUND when no course carries that name.
 */
schedule_status schedule_remove_course(smart_schedule *schedule, const char *name);

size_t schedule_courses_for_day(
    const smart_schedule *schedule,
    int weekday,
    course *output,
    size_t output_capacity
);

size_t schedule_search_courses(
    const smart_schedule *schedule,
    const char *keyword,
    course *output,
    size_t output_capacity
);

const char *schedule_status_message(schedule_status status);

#endif
