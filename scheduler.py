"""SmartSchedule 排课核心。

提供冲突检测与贪心排课算法，并负责把结果渲染成文本课表。

排课策略：按选课人数从多到少依次处理，每门课优先占用靠前的时段；
同时限制同一门课同一天最多安排一节，让课表在一周内分布得更均匀。
"""

from models import build_time_grid


def display_width(text):
    """计算字符串在终端里的显示宽度：中文按 2 列算。"""
    return sum(2 if ord(ch) > 0x2E80 else 1 for ch in text)


def pad(text, width):
    """按显示宽度在右侧补空格，保证中文列对齐。"""
    return text + " " * max(1, width - display_width(text))


class Scheduler:
    """把一组课程安排进一周的教室与时间段中。"""

    def __init__(self, courses, classrooms):
        self.courses = courses
        self.classrooms = classrooms
        self.assignments = []      # 每项形如 {"slot":…, "course":…, "classroom":…}

    def find_conflict(self, slot, course, classroom):
        """检查把 course 排到 slot + classroom 是否冲突。

        返回冲突原因字符串；无冲突时返回 None。
        """
        for record in self.assignments:
            if record["slot"] != slot:
                continue
            if record["classroom"] is classroom:
                return "教室 %s 该时段已被占用" % classroom.name
            if record["course"].teacher == course.teacher:
                return "教师 %s 该时段已有课" % course.teacher
        return None

    def already_on_day(self, course, day):
        """同一门课同一天是否已经排过。"""
        return any(slot.day == day for slot in course.slots)

    def place(self, course, slot, classroom):
        """登记一条排课记录。"""
        self.assignments.append({
            "slot": slot,
            "course": course,
            "classroom": classroom,
        })
        course.slots.append(slot)

    def schedule(self):
        """贪心排课，返回课时未排满的课程列表。"""
        grid = build_time_grid()
        ordered = sorted(self.courses, key=lambda c: (c.students, c.hours), reverse=True)
        rooms = sorted(self.classrooms, key=lambda r: r.capacity)
        unscheduled = []

        for course in ordered:
            placed = 0
            for slot in grid:
                if placed >= course.hours:
                    break
                if self.already_on_day(course, slot.day):
                    continue
                for room in rooms:
                    if not room.can_hold(course):
                        continue
                    if self.find_conflict(slot, course, room) is None:
                        self.place(course, slot, room)
                        placed += 1
                        break
            if placed < course.hours:
                unscheduled.append(course)
        return unscheduled

    def stats(self):
        """返回已排课时数与实际占用的教室数量。"""
        rooms = {record["classroom"].name for record in self.assignments}
        return len(self.assignments), len(rooms)

    def teacher_load(self):
        """统计每位教师已排的课时数，便于检查工作量是否均衡。"""
        load = {}
        for record in self.assignments:
            teacher = record["course"].teacher
            load[teacher] = load.get(teacher, 0) + 1
        return load

    def render(self):
        """把排课结果渲染成一张对齐的文本课表。

        同一个时段可能有多门课在不同教室并行，因此单元格支持多行。
        """
        grid = build_time_grid()
        days = sorted({slot.day for slot in grid})
        periods = sorted({slot.period for slot in grid})

        cells = {}
        for record in self.assignments:
            key = (record["slot"].day, record["slot"].period)
            cells.setdefault(key, []).append(
                "%s@%s" % (record["course"].name, record["classroom"].name))
        for key in cells:
            cells[key].sort()

        cells_list = [text for group in cells.values() for text in group]
        col = max([18] + [display_width(text) + 3 for text in cells_list])
        header = " " * 7 + "".join(pad("第%d节" % p, col) for p in periods)
        lines = ["课程表", "=" * display_width(header), header]

        for day in days:
            columns = [cells.get((day, period), ["-"]) for period in periods]
            height = max(len(column) for column in columns)
            for i in range(height):
                label = pad("周%d" % day, 7) if i == 0 else " " * 7
                line = label + "".join(
                    pad(column[i] if i < len(column) else "", col)
                    for column in columns)
                lines.append(line.rstrip())
        return "\n".join(lines)
