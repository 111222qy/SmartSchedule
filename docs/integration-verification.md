# SmartSchedule 0.2.0 集成验收

本轮本地验证日期：2026-12-13。A：`origin/feature/ui-database` 的 `a89599a`；B：`origin/memberB` 的 `4ea91de`。保留两人的提交历史，解决 CMake 合并冲突后，补充应用层与桌面端集成。交付对应包含本文的 Git 提交。

补充验收：用户按示例库流程完成手动操作并反馈通过。独立干净 Windows 机器的验证仍待执行。搜索型智能体的复杂度证明与 20 次业务性能观测见 [复杂度与性能评估](agent-complexity-and-benchmark.md)。

## 实现范围

- A：资料管理、不可用时间、手动排课、共享硬约束校验、SQLite 仓储、班级周视图与 CSV。
- B：MRV 有限回溯、候选准备与搜索共用时间预算、五项软目标评分、解释、未排原因及独立验算测试。
- 组长集成：`PlanningService` 冻结输入、复核输出、重算评分、存候选；确认时在仓储写事务内重新比较快照与版本并验证完整性，只新增安排。
- `PlanningTask` 单工作线程、线程内独立 SQLite 连接、值结果与递增任务号、取消与关闭清理；确认开始后关闭仍等待原子事务完成。
- 桌面“智能补排”：当前班级/所有班级/单课程范围、节点/时间预算、0—10 权重；已有/新增安排、评分、解释与未排原因预览。只有 Draft + Complete + 未过期允许确认；支持按编号重新查看方案。
- 当前用户 NSIS 安装包与 CPack 免安装 ZIP，含静态 SQLite、智能体和资源；卸载保留数据。

## 实际结果

环境：本机 Windows x64，GCC 16.2.0、CMake 4.5.1、SQLite 3.51.1，工具位于 `E:\SmartScheduleTools`。

| 验证项 | 结果 | 原始证据 |
|---|---|---|
| Debug 全部 CTest | 7/7 通过 | [构建](evidence/integration-debug-build.log)、[详细用例](evidence/integration-debug-ctest.log) |
| Release 全部 CTest | 7/7 通过 | [构建](evidence/integration-release-build.log)、[详细用例](evidence/integration-release-ctest.log) |
| 真实 checker + agent + SQLite + 后台线程 | 11/11 集成检查通过，两种配置均执行 | 同上 `planning_tests` |
| 智能体独立验算与白盒检查 | 16/16 通过，两种配置均执行 | 同上 `agent_tests` |
| Debug / Release 桌面程序 | 生成、预览、确认、重载及导航/导出通过 | [Debug](evidence/integration-desktop-debug.log)、[Release](evidence/integration-desktop-release.log) |
| 解压实际发布 ZIP 后运行 | 系统 PATH 下自动冒烟通过 | [免安装包](evidence/integration-portable-test.log) |
| 实际 NSIS 安装与卸载 | 隔离安装→安装后程序自动排课→卸载→测试数据库散列不变 | [构建](evidence/integration-installer-build.log)、[验收](evidence/integration-installer-test.log) |

7 个 CTest 目标中，6 个为 C++，另一个是独立保留的旧 C 回归。B 原测试输出中的“集成待完成”是该模块独立测试的历史提示，当前业务集成结果以新增 `planning_tests` 和桌面日志为准。

11 项集成检查覆盖：生成不改正式表与 revision、只补缺失课时、原 ID/时段保留、重开库后候选与 receipt 持久化、重复确认幂等；合法资料更新后旧方案 Stale；第二条新增时注入 SQL 失败的全量回滚与重试；不完整方案不可执行及重复放弃；取消/无效输入/无时限 null；伪造快照、评分、候选或请求被拒；存储明细不一致拒绝，以及结构一致但伪造快照的事务内复核；后台连接、任务互斥与递增编号；完成发布后的取消与未消费结果关闭；后台异常与重复关闭；生成中关闭和确认中关闭。

桌面自动冒烟从临时库的 5 条正式安排开始，当前班级显示 4 条；生成候选保持原表不变，确认新增 1 条，revision 从 15 增至 16。结果中 `planningPreviewPopulated`、`generationPreservedSchedule`、`confirmationSaved` 均为 true。真实数据库 `schemaVersion=1`，诊断格式独立使用 `smokeFormatVersion=3`。

## 复现与交付

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1 -BuildDirectory build/integrated-debug
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1 -Configuration Release -BuildDirectory build/integrated-release -Package
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_desktop_baseline.ps1 -BuildDirectory build/integrated-debug
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_desktop_baseline.ps1 -BuildDirectory build/integrated-release
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package_installer.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_installer.ps1
py -3 scripts/package_baseline.py
```

`dist/SmartSchedule-0.2.0-setup.exe` 为安装包；`dist/SmartSchedule-0.2.0-win64.zip` 为免安装包；`dist/SmartSchedule-source.zip` 为源码/设计/测试包，附逐文件 manifest 与 SHA-256。`tools/dbdump.cpp` 已纳入源码包，避免独立源码包缺失 CMake 目标源码。运行包不携带开发工具、用户数据库或测试缓存。

正常启动为空库，不自动导入示例。安装默认 `%LOCALAPPDATA%\Programs\SmartSchedule`，数据独立位于 `%LOCALAPPDATA%\SmartSchedule\schedule.db`。自动安装使用 `/TESTMODE` 隔离快捷方式和卸载注册；数据保留验收针对临时测试库。

## 验证边界与后续材料

- 桌面检查为隐藏启动的真实 exe 和程序内事件/控件检查，包含真实数据库与后台任务；未进行人工鼠标操作、截图验收或独立干净 Windows 虚拟机安装。因此不宣称视觉排版、快捷方式/系统卸载入口或所有 Windows 版本均已验收。
- Release 首次全量编译曾出现上游 SQLite 的 `-Wstringop-overread` 和原智能体测试内联 vector 的 `-Wnonnull` 告警；构建和测试成功，不宣称全工程零告警。最终日志为增量构建，不一定重现这些告警。
- 解释与部分领域错误沿用组员的英文文本；预览为模态操作。搜索受预算限制，仅确有证明时显示已证明最优。
- 非正常终止可能留下 Draft；数据库故障也可能使关闭清理失败。候选不会自动执行，仍须显式确认并通过事务校验。
- 本轮完成软件集成、自动化验收与运行交付包。报告/PPT/视频/贡献表及人工演示材料仍按团队分工准备。
- 初次集成在本地 main 完成。验收所用代码见 `75309fd`，后续发布提交包含 README 和性能证据。
