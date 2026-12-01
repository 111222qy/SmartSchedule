# SmartSchedule（C++ 版）

排课系统，把一组课程安排进一周的教室与时间段中，并输出对齐的文本课表。
本项目是 `SmartSchedule` Python 版的 C++ 重写，逻辑与输出完全一致。

## 目录结构

```
SmartSchedule-cpp/
├── main.cpp        程序入口：构造样例数据、调用排课器、打印结果
├── models.h        数据模型声明：时间段、课程、教室
├── models.cpp      数据模型实现：生成一周的时间段网格
├── scheduler.h     排课器声明
├── scheduler.cpp   排课器实现：冲突检测、贪心排课、文本渲染
├── build.bat       MSVC 一键编译脚本
├── Makefile        g++ / clang++ 编译规则
└── .gitignore      忽略编译产物
```

## 编译

Windows（Visual Studio，MSVC）：

```bat
build.bat
```

Linux / macOS / MinGW（g++）：

```bash
make
```

## 运行

```bash
SmartSchedule.exe      # Windows
./SmartSchedule        # Linux / macOS / MinGW
```

## 输出示例

```
课程表
===============================================================================
       第1节             第2节             第3节             第4节
周1    操作系统@A102     软件工程@B201     -                 -
       数据库原理@B202
       数据结构@A101
       计算机网络@B201
...
已排课时：12 节，占用教室：4 间
全部课程排课完成。
```

## 排课规则

1. 按选课人数从多到少依次处理课程，人数多的课优先占用靠前时段；
2. 同一门课同一天最多安排一节，让课表在一周内分布均匀；
3. 教室按容量从小到大尝试，优先用刚好装得下的教室；
4. 同一时段内，同一教室或同一教师不能冲突。
