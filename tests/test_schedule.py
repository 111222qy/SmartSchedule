"""Tests for the core timetable module."""

import unittest

from src.schedule import Course, SmartSchedule


class SmartScheduleTests(unittest.TestCase):
    def test_add_and_query_course(self) -> None:
        schedule = SmartSchedule()
        course = Course("Data Structures", 1, 1, 2, "A101")

        schedule.add_course(course)

        self.assertEqual(schedule.courses_for_day(1), [course])
        self.assertEqual(schedule.courses_for_day(2), [])

    def test_rejects_invalid_weekday(self) -> None:
        with self.assertRaises(ValueError):
            Course("Invalid Course", 8, 1, 2)


if __name__ == "__main__":
    unittest.main()
