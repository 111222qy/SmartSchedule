#include "schedule.h"

#include <stdio.h>

static void add_sample_course(
    smart_schedule *schedule,
    const char *name,
    int weekday,
    int start_period,
    int end_period,
    const char *room
) {
    course item;
    schedule_status status = course_init(
        &item,
        name,
        weekday,
        start_period,
        end_period,
        room
    );
    if (status == SCHEDULE_OK) {
        status = schedule_add_course(schedule, &item);
    }

    printf("Add %-22s: %s\n", name, schedule_status_message(status));
}

int main(void) {
    smart_schedule schedule;
    schedule_init(&schedule);

    puts("SmartSchedule C demo");
    puts("--------------------");

    add_sample_course(&schedule, "Data Structures", 1, 3, 4, "A-301");
    add_sample_course(&schedule, "Software Engineering", 1, 1, 2, "B-205");
    add_sample_course(&schedule, "Computer Networks", 3, 5, 6, "C-402");
    add_sample_course(&schedule, "Conflicting Course", 1, 2, 3, "D-101");

    course monday[SCHEDULE_MAX_COURSES];
    size_t count = schedule_courses_for_day(
        &schedule,
        1,
        monday,
        SCHEDULE_MAX_COURSES
    );

    puts("\nMonday courses:");
    for (size_t index = 0; index < count; ++index) {
        printf(
            "%d-%d  %-22s  %s\n",
            monday[index].start_period,
            monday[index].end_period,
            monday[index].name,
            monday[index].room
        );
    }

    course search_results[SCHEDULE_MAX_COURSES];
    size_t search_count = schedule_search_courses(
        &schedule,
        "engineering",
        search_results,
        SCHEDULE_MAX_COURSES
    );

    puts("\nSearch results for 'engineering':");
    for (size_t index = 0; index < search_count; ++index) {
        printf(
            "weekday %d, periods %d-%d, %s, %s\n",
            search_results[index].weekday,
            search_results[index].start_period,
            search_results[index].end_period,
            search_results[index].name,
            search_results[index].room
        );
    }
    return 0;
}
