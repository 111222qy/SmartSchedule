#include "schedule.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static course make_course(
    const char *name,
    int weekday,
    int start_period,
    int end_period,
    const char *room
) {
    course item;
    assert(course_init(
        &item,
        name,
        weekday,
        start_period,
        end_period,
        room
    ) == SCHEDULE_OK);
    return item;
}

static void test_course_validation(void) {
    course item;
    assert(course_init(&item, "Math", 0, 1, 2, "A-101") == SCHEDULE_INVALID_ARGUMENT);
    assert(course_init(&item, "Math", 8, 1, 2, "A-101") == SCHEDULE_INVALID_ARGUMENT);
    assert(course_init(&item, "Math", 1, 0, 2, "A-101") == SCHEDULE_INVALID_ARGUMENT);
    assert(course_init(&item, "Math", 1, 3, 2, "A-101") == SCHEDULE_INVALID_ARGUMENT);
    assert(course_init(&item, "", 1, 1, 2, "A-101") == SCHEDULE_INVALID_ARGUMENT);
}

static void test_add_and_conflict_detection(void) {
    smart_schedule schedule;
    schedule_init(&schedule);

    course first = make_course("Data Structures", 1, 3, 4, "A-301");
    course conflict = make_course("Algorithms", 1, 4, 5, "A-302");
    course other_day = make_course("Networks", 2, 4, 5, "B-201");

    assert(schedule_add_course(&schedule, &first) == SCHEDULE_OK);
    assert(schedule_has_conflict(&schedule, &conflict));
    assert(schedule_add_course(&schedule, &conflict) == SCHEDULE_CONFLICT);
    assert(!schedule_has_conflict(&schedule, &other_day));
    assert(schedule_add_course(&schedule, &other_day) == SCHEDULE_OK);
    assert(schedule.count == 2);
}

static void test_daily_courses_are_sorted(void) {
    smart_schedule schedule;
    schedule_init(&schedule);

    course afternoon = make_course("Afternoon", 3, 5, 6, "C-201");
    course morning = make_course("Morning", 3, 1, 2, "C-101");
    course other_day = make_course("Other Day", 4, 1, 2, "D-101");
    assert(schedule_add_course(&schedule, &afternoon) == SCHEDULE_OK);
    assert(schedule_add_course(&schedule, &morning) == SCHEDULE_OK);
    assert(schedule_add_course(&schedule, &other_day) == SCHEDULE_OK);

    course results[4];
    size_t count = schedule_courses_for_day(&schedule, 3, results, 4);
    assert(count == 2);
    assert(strcmp(results[0].name, "Morning") == 0);
    assert(strcmp(results[1].name, "Afternoon") == 0);
}

static void test_search_by_name_or_room(void) {
    smart_schedule schedule;
    schedule_init(&schedule);

    course software = make_course("Software Engineering", 1, 1, 2, "B-205");
    course data = make_course("Data Structures", 2, 3, 4, "LAB-A");
    course networks = make_course("Computer Networks", 3, 5, 6, "C-402");
    assert(schedule_add_course(&schedule, &software) == SCHEDULE_OK);
    assert(schedule_add_course(&schedule, &data) == SCHEDULE_OK);
    assert(schedule_add_course(&schedule, &networks) == SCHEDULE_OK);

    course results[4];
    size_t count = schedule_search_courses(&schedule, "engineering", results, 4);
    assert(count == 1);
    assert(strcmp(results[0].name, "Software Engineering") == 0);

    count = schedule_search_courses(&schedule, "lab-a", results, 4);
    assert(count == 1);
    assert(strcmp(results[0].name, "Data Structures") == 0);

    assert(schedule_search_courses(&schedule, "", results, 4) == 0);
    assert(schedule_search_courses(&schedule, "missing", results, 4) == 0);
}

static void test_remove_course(void) {
    smart_schedule schedule;
    schedule_init(&schedule);

    course software = make_course("Software Engineering", 1, 1, 2, "B-205");
    course data = make_course("Data Structures", 1, 3, 4, "A-301");
    course networks = make_course("Computer Networks", 3, 5, 6, "C-402");
    assert(schedule_add_course(&schedule, &software) == SCHEDULE_OK);
    assert(schedule_add_course(&schedule, &data) == SCHEDULE_OK);
    assert(schedule_add_course(&schedule, &networks) == SCHEDULE_OK);
    assert(schedule.count == 3);

    /* A successful removal keeps the array compact. */
    assert(schedule_remove_course(&schedule, "data structures") == SCHEDULE_OK);
    assert(schedule.count == 2);
    assert(strcmp(schedule.courses[0].name, "Software Engineering") == 0);
    assert(strcmp(schedule.courses[1].name, "Computer Networks") == 0);

    /* The remaining courses keep their weekday and period ordering. */
    course results[4];
    size_t count = schedule_search_courses(&schedule, "networks", results, 4);
    assert(count == 1);
    assert(results[0].weekday == 3);

    /* Removing twice, empty names and null pointers take the error paths. */
    assert(schedule_remove_course(&schedule, "Data Structures") == SCHEDULE_NOT_FOUND);
    assert(schedule_remove_course(&schedule, "") == SCHEDULE_INVALID_ARGUMENT);
    assert(schedule_remove_course(&schedule, NULL) == SCHEDULE_INVALID_ARGUMENT);
    assert(schedule_remove_course(NULL, "Data Structures") == SCHEDULE_INVALID_ARGUMENT);

    /* Drain the schedule, then removing again still reports not found. */
    assert(schedule_remove_course(&schedule, "Software Engineering") == SCHEDULE_OK);
    assert(schedule_remove_course(&schedule, "Computer Networks") == SCHEDULE_OK);
    assert(schedule.count == 0);
    assert(schedule_remove_course(&schedule, "Software Engineering") == SCHEDULE_NOT_FOUND);
}

int main(void) {
    test_course_validation();
    test_add_and_conflict_detection();
    test_daily_courses_are_sorted();
    test_search_by_name_or_room();
    test_remove_course();
    puts("all SmartSchedule C tests passed");
    return 0;
}
