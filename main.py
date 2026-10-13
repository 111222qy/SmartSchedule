"""SmartSchedule 程序入口。

构造一份样例课程与教室数据，调用排课器，打印课表与统计信息。

运行方式：
    python main.py
"""

from models import Course, Classroom
from scheduler import Scheduler


def load_sample_data():
    """构造用于演示的课程与教室数据。"""
    courses = [
        Course("数据结构", "张伟", 120, 3),
        Course("操作系统", "李娜", 90, 3),
        Course("计算机网络", "王强", 60, 2),
        Course("软件工程", "赵敏", 60, 2),
        Course("数据库原理", "陈杰", 45, 2),
    ]
    classrooms = [
        Classroom("A101", 130),
        Classroom("A102", 100),
        Classroom("B201", 70),
        Classroom("B202", 50),
    ]
    return courses, classrooms


def main():
    courses, classrooms = load_sample_data()
    scheduler = Scheduler(courses, classrooms)
    unscheduled = scheduler.schedule()

    print(scheduler.render())
    print()

    total, used_rooms = scheduler.stats()
    print("已排课时：%d 节，占用教室：%d 间" % (total, used_rooms))

    if unscheduled:
        names = "、".join(course.name for course in unscheduled)
        print("以下课程课时未排满：%s" % names)
    else:
        print("全部课程排课完成。")


if __name__ == "__main__":
    main()
