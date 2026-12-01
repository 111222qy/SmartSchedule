// 课程编辑对话框：自绘界面 + 系统原生输入控件。
#pragma once

#include <windows.h>

#include "timetable.h"

// 弹出编辑框。返回 true 表示用户点了「确定」，此时 out 为新内容；
// deleted 表示用户选择了删除。
bool ShowCourseEditor(HWND owner, const CourseItem& initial, bool isNew, CourseItem& out,
                      bool& deleted);
