"""Core timetable models and operations."""

from dataclasses import dataclass


class ScheduleConflictError(ValueError):
    """Raised when a course overlaps an existing course."""


@dataclass(frozen=True)
class Course:
    """A course arranged in one continuous range of class periods."""

    name: str
    weekday: int
    start_period: int
    end_period: int
    room: str = ""

    def __post_init__(self) -> None:
        if not 1 <= self.weekday <= 7:
            raise ValueError("weekday must be between 1 and 7")
        if self.start_period < 1 or self.end_period < self.start_period:
            raise ValueError("invalid class period range")


class SmartSchedule:
    """Store and query courses in a weekly timetable."""

    def __init__(self) -> None:
        self._courses: list[Course] = []

    def add_course(self, course: Course) -> None:
        conflicts = self.find_conflicts(course)
        if conflicts:
            names = ", ".join(item.name for item in conflicts)
            raise ScheduleConflictError(
                f"{course.name} conflicts with existing course(s): {names}"
            )
        self._courses.append(course)

    def find_conflicts(self, course: Course) -> list[Course]:
        """Return courses on the same day with overlapping periods."""
        return [
            existing
            for existing in self._courses
            if existing.weekday == course.weekday
            and course.start_period <= existing.end_period
            and existing.start_period <= course.end_period
        ]

    def courses_for_day(self, weekday: int) -> list[Course]:
        """Return one day's courses ordered by their starting period."""
        courses = [
            course for course in self._courses if course.weekday == weekday
        ]
        return sorted(courses, key=lambda course: course.start_period)

    def all_courses(self) -> list[Course]:
        """Return the full timetable ordered by weekday and starting period."""
        return sorted(
            self._courses,
            key=lambda course: (course.weekday, course.start_period),
        )

    def search_courses(self, keyword: str) -> list[Course]:
        """Search course names and rooms without case sensitivity."""
        query = keyword.strip().casefold()
        if not query:
            return []

        return [
            course
            for course in self.all_courses()
            if query in course.name.casefold() or query in course.room.casefold()
        ]
