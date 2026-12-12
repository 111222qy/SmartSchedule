# 审查意见回复（A / 桌面端与数据库）

对应文档：组长审查报告 2026-12-12（A 固定审查提交 `80b12b0`）
本轮提交：`fix: 修复审查报告 R1/R3/R4`
分支：`feature/ui-database`，基线 `main/fa69a96`

结论：A 组负责的 R1、R3、R4 三条已全部修复并补回归测试，Debug/Release 构建与全部测试通过。R2 属 B 组（智能体预算），本轮未触碰。`PlanningService` 实现与 `CMakeLists.txt` 的 `ss_agent` 目标冲突按审查建议留待集成阶段处理。

---

## R1 / P1 / A　正式课表未校验单次连续节数

**原问题**：`validateContext` 只检查已存安排的允许时段、资源冲突、容量与类型、不可用时间、总周课时，没有重复检查 `duration == Course.sessionPeriods`。`checkCandidate` 有这条检查，所以候选路径能拦住，手动写入路径能绕过——真实 `ScheduleService` 保存 `TimeSlot(1,1,3)` 成功，重读后 `validateContext` 仍返回 ok。

**根因**：单次长度规则只写在候选检查里，上下文校验漏了同一条。两条写入路径（手动安排、资料修改）都只经过 `validateContext`，因此规则缺口直接变成可绕过的缺陷。

**修改**：`domain/conflict_checker.cpp` 的 `validateContext` 在 H02 段内，对每条已存安排比对 `entry.data().slot.duration()` 与所属课程的 `sessionPeriods`，不符即报：

```cpp
ConstraintIssue length = makeIssue("H02", "InvalidDuration",
    "Stored entry length does not match the course session length");
length.entryIds.push_back(entry.id());
length.courseIds.push_back(entry.data().courseId);
length.overlap = entry.data().slot;
```

编号沿用候选路径的 `H02 / InvalidDuration`，便于两条路径共用同一套提示与测试断言；同时带上 `entryIds`，报告能指出具体是哪一条安排。

**回归测试**（覆盖审查建议的三类场景）：

| 用例 | 场景 | 断言 |
|---|---|---|
| `stored_entry_duration_must_match_course`（domain） | 上下文里放一条 3 节安排，课程声明 2 节 | 报 H02，且 `type == InvalidDuration`、`entryIds` 指明该条 |
| `schedule_service_enforces_session_length`（service，新增 3 节） | 真实 `ScheduleService` 保存 `TimeSlot(1,1,3)` | `ValidationFailed`，`currentEntries` 仍为空 |
| 同上（改成 3 节） | 已有 2 节安排，改为 3 节 | `ValidationFailed`，安排仍为 2 节 |
| 同上（改课程单次长度） | 课程 `sessionPeriods` 由 2 改 3 | `ValidationFailed`，课程与安排均未变 |

后三次拒绝后统一断言：`currentEntries.size()`、`slot.duration()`、`sessionPeriods`、`revision` 四个值均未变化，确认是事务回滚而非半提交。

**对 B 的接口影响**：`ConstraintIssue` 结构未变，只是校验覆盖了更多情况。B 的生产智能体若把候选 3 节方案交给 `validatePlan`，行为不变；`commitPlan` 现在会对库中已存在的 3 节安排拒绝提交——这正是 R1 期望的效果。

---

## R3 / P2 / A　JSON 的 null 时间限制恢复为 3000 ms

**原问题**：`parseRequest` 对 `budget.maxElapsedMs` 的写法是 `if (!elapsed.isNull()) ... = asNumber()`，遇到 null 时整句跳过，字段保留 `PlanningRequest` 的默认值 3000。于是"关闭墙钟截止"的请求序列化再解析后变成"3000 ms 上限"，基于节点预算的确定性复现换库即失效。

**修改**：`infrastructure/sqlite/snapshot_json.cpp` 改为对 null 显式赋 `std::nullopt`，不再依赖默认值：

```cpp
request.budget.maxElapsedMs =
    elapsed.isNull() ? std::nullopt : std::optional<std::int64_t>(elapsed.asNumber());
```

**回归测试**：`request_time_limit_round_trip`（仓储测试）——`serializeRequest → parseRequest` 两个方向各跑一次：null 往返后仍无值（`!has_value()`），2500 往返后仍为 2500，顺带断言 `maxNodes` 不受影响。

---

## R4 / P2 / A　读取草稿丢失算法版本

**原问题**：`storeDraft` 把 `algorithmVersion` 写入 `algorithm_version` 列，但 `loadPlanRow` 的 `SELECT` 没有取这一列，恢复出的 `SchedulePlan.algorithmVersion` 为空，破坏按版本复现与决策追溯。

**修改**：`infrastructure/sqlite/sqlite_schedule_repository.cpp` 的 `loadPlanRow`：

1. `SELECT` 在 `termination_reason` 之后补上 `algorithm_version`，后续各列索引整体顺移（`context_json` 从 5 变 6 … `applied_revision` 从 14 变 15）；
2. 读出后赋值 `plan.algorithmVersion = algorithmVersion;`；
3. 增加一致性保护：安排非空而版本为空时抛 `StorageError("候选方案缺少算法版本")`，不再静默返回空串。

**回归测试**：

- `draft_snapshot_round_trip` 增加断言 `read.plan.algorithmVersion == plan.algorithmVersion && !empty()`，不再只比安排与评分；
- `blank_algorithm_version_is_rejected` → `storeDraft_requires_algorithm_version`：确认空版本在入参校验阶段就按 `InvalidInput` 拒绝。

**一处实现说明**：原打算用"把库里的版本篡改成空串再读"来复现，但 `schedule_plans.algorithm_version` 上有 `CHECK (length(trim(algorithm_version)) > 0)`，该值写不进去。也就是说数据库层本来就不会产生空版本，缺陷只在读取路径。因此该用例改为验证写入侧校验，读取侧的还原由往返测试覆盖。

---

## 验证

| 验证 | 结果 |
|---|---|
| Debug 构建 | 通过（含桌面程序与 dbdump） |
| Release 构建 | 通过 |
| CTest | 5/5 |
| domain 用例 | 15（原 14 + 1） |
| 仓储用例 | 15（原 13 + 2） |
| 服务用例 | 8（原 7 + 1） |
| 桌面冒烟（system-only PATH） | PASS：`loadedEntries=4, weekNavigationPassed, scrollPassed, exportPassed, groupSwitchPassed, groups=2, revision=15` |

复核命令：

```powershell
cd C:\Users\suuii\Desktop\SmartSchedule-main
$env:PATH = "E:\SmartScheduleTools\w64devkit\bin;E:\SmartScheduleTools\cmake-4.5.1-windows-x86_64\bin;" + $env:PATH
cmake --build build/mingw-debug -j 4
ctest --test-dir build/mingw-debug --output-on-failure
.\scripts\test_desktop_baseline.ps1
```

---

## 未处理项（按审查建议留待集成）

| 项目 | 说明 |
|---|---|
| R2（B 组） | 候选准备阶段不受墙钟预算约束，属 B 的 `agent/schedule_agent.cpp`，本轮未触碰 |
| `PlanningService` | 双方提交中仍只有声明、无方法定义。A 侧要等 B 的 `IScheduleAgent` 与预览确认流程确定后再实现，避免接口返工 |
| `CMakeLists.txt` 的 `ss_agent` 冲突 | A 保留 `ss_agent INTERFACE`，B 改为 `STATIC` 并新增智能体测试。合并时需同时保留 A 的规则/仓储/服务/UI 目标与 B 的算法源文件/测试，不能整份选边 |
| 桌面端人工验收 | 目前只有程序内自动冒烟；鼠标、键盘与截图可用性验收由人工完成，结果见验收记录文档 |

## 已知展示层问题（不影响数据正确性）

1. 冲突弹窗正文为英文（`H09 Course C02 exceeds its weekly periods`），需按 `ConstraintIssue.type` 做中文化，编号保留。
2. 课表卡片第三行教室名在两节连排时被卡片下缘裁切（`app/preview/timetable_view.cpp`，教室文本框仅 18 DIP、距底边 4 DIP、字号 11，`kColW = 84` 下"教学楼 A101"会折行溢出）。

两项均未在本轮改动范围内，需要时单独提交。
