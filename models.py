"""SmartSchedule 数据模型。

定义排课系统中最基础的三个实体：时间段、课程、教室。
本模块不包含任何排课逻辑，只负责描述数据结构。
"""


class TimeSlot:
    """一个可排课的时间段：第 day 天第 period 节课。"""

    def __init__(self, day, period):
        self.day = day
        self.period = period

    def __repr__(self):
        return "周%d 第%d节" % (self.day, self.period)

    def __eq__(self, other):
        return (self.day, self.period) == (other.day, other.period)

    def __hash__(self):
        return hash((self.day, self.period))


class Course:
    """一门待安排的课程。"""

    def __init__(self, name, teacher, students, hours):
        self.name = name
        self.teacher = teacher
        self.students = students   # 选课人数，用于匹配教室容量
        self.hours = hours         # 每周需要安排的课时数
        self.slots = []            # 已分配的时间段

    def __repr__(self):
        return "<Course %s 教师=%s 人数=%d 周课时=%d>" % (
            self.name, self.teacher, self.students, self.hours)


class Classroom:
    """一间可用于上课的教室。"""

    def __init__(self, name, capacity):
        self.name = name
        self.capacity = capacity

    def can_hold(self, course):
        """教室容量是否装得下这门课的选课人数。"""
        return self.capacity >= course.students

    def __repr__(self):
        return "<Classroom %s 容纳=%d>" % (self.name, self.capacity)


def build_time_grid(days=5, periods=4):
    """生成一周的可选时间段，默认周一至周五、每天 4 节。"""
    return [TimeSlot(d, p)
            for d in range(1, days + 1)
            for p in range(1, periods + 1)]
