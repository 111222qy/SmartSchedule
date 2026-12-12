# 智能排课智能体白盒、黑盒与自动化测试报告（组员 B）

日期：2026-12-11<br>
分支：`feature/schedule-agent`<br>
测试源码：[agent_tests.cpp](../tests/agent/agent_tests.cpp)、[independent_oracle.cpp](../tests/agent/independent_oracle.cpp)、[conflict_checker_double.h](../tests/agent/conflict_checker_double.h)<br>
实测日志：[agent-tests-release.log](evidence/agent-tests-release.log)

> [!NOTE]
> 本文严格区分“已在本基线实测通过的智能体与领域测试”与“需等待组员 A 完成数据库仓储与业务 UI 后才能联调实测的集成测试”。**未使用测试替身冒充数据库或界面集成通过。**

---

## 1. 自动化测试汇总与通过率

在 Windows x64（TDM-GCC 10.3.0 / CMake 4.1.0-rc1）下，Debug 与 Release 均以 `-Wall -Wextra -Wpedantic` 零警告构建通过，CTest 全部通过（3/3 测试套件，含智能体专项套件 `agent_tests` 16/16 项用例）：

| 编号 | 测试分类 | 输入摘要 | 预期结果 | 实际结果 | 状态 |
|---|---|---|---|---|---|
| `BB_01_Perception_InvalidInput` | 感知与输入校验 | 未配置学期、空 `targetCourseIds`、重复/缺失目标 ID | 返回 `InvalidInput` + `Precheck`，`plan=null` | 均准确返回 `InvalidInput` 且携带 `inputIssues` | PASS |
| `BB_02_Boundary_SlotsWeightsWeeks` | 黑盒边界值 | 合法边界（`cap==count=45`、周日 13–14 节、权重 0/10）；非法边界（权重 -1/11、`maxNodes=0`、`weekTo>totalWeeks`） | 合法边界 `Complete` 且独立验算通过；非法边界 `InvalidInput` | 全部边界表现符合预期 | PASS |
| `BB_03_ExistingOverQuota` | 已有课表超排 | 周课时 2 的课程已存在 2 条 2 节记录（在放行替身下测试） | 智能体自身拦截为 `InvalidInput`（H09） | 返回 `InvalidInput` | PASS |
| `CHK_01_CheckerDoublePropagation` | 契约与异常传播 | 替身注入 `validateContext` 失败、`checkEntry` 拒绝、非零/零增量 `validatePlan` 失败、`checkEntry` 抛异常 | 分别返回 `InvalidInput`、避让时段、`InternalError` | 全部按契约传播或收敛为结构化错误 | PASS |
| `AG01_SmallFeasibleAndExhaustiveOracle` | 小规模最优性 | 2 门课 3 单元、2 教室、8 时段，对比独立穷举求解器 | `Complete`，`optimalityProven=true`，惩罚等于穷举全局最小 | `totalPenalty=540 == exhaustiveOptimum=540`，`nodes=163` | PASS |
| `AG02_ConflictsAndLocalizedBlockers` | 冲突定位 | 1 个已被 `C01` 占用时段；待排同师、同班、同室 3 门课 | `Infeasible`，分别给出 `TeacherOverlap`/`GroupOverlap`/`RoomOverlap` | 三类冲突均精确定位并附带冲突实例 | PASS |
| `AG03_WeekParityCoexistence` | 绝对周次奇偶 | 同槽位同教室下，`C01` 单周与 `C02` 双周 vs `C03` 单周 | `C02` 共存 `Complete`；`C03` 冲突 `Infeasible` | 共存与冲突判定均通过独立周次展开验算 | PASS |
| `AG04_CapacityAndTypeInfeasible` | 容量与类型不足 | 60 人 `Lab` 课；教室仅 `General(40)` 与 `Lab(50)` | `Infeasible` + `Precheck`，含 `NoCapacityMatch` 与 `NoRoomTypeMatch` | 两类阻塞证据同时输出 | PASS |
| `AG05_MRVBacktrackingAndPartialExhausted` | 回溯与穷尽部分解 | 2 门耦合课程回溯；3 门课抢 2 时段 | 耦合场景 `Complete`；3 抢 2 返回 `Partial` + `Exhausted`（`completeSearch=true`） | 耦合回溯排满；3 抢 2 排入 2 门并匹配穷举最大课时 4 | PASS |
| `AG06_TinyNodeBudgetNoFalseInfeasible` | 预算耗尽不误报 | 大搜索空间设置 `maxNodes=3` 与 `maxNodes=1` | `maxNodes=3` 得 `Partial+NodeLimit`；`maxNodes=1` 得 `BudgetExceeded+NodeLimit` | `completeSearch=false`，未误报 `Infeasible` | PASS |
| `AG07_RepeatedRunDeterminism` | 结果稳定性 | 相同上下文与 `maxNodes=200`（关闭墙钟截止）连续运行两次 | 节点数、安排序列、评分与解释完全一致 | 两次输出逐字段一致 | PASS |
| `AG08_IncrementalCompletionAndZeroRemaining` | 增量补排与零需求 | 需 4 节已排 2 节；及已满的 `exampleContext()` | 仅补排 1 条记录且保留旧记录；已满返回 0 增量 `Complete` | 均符合预期且通过独立验算 | PASS |
| `AG11_SoftScoringWeightsAndDelta` | 软目标权重与计分 | 切换晚课/余量权重；5 项指标及增量 `deltaPenalty` 对照独立暴力计分器 | 权重驱动优选切换；5 项分值与增量 100% 一致 | 全部一致 | PASS |
| `AG12_MultithreadedCancellation` | 多线程取消 | 后台线程通过回调触发 `cancel()` 及预取消令牌 | 返回 `Cancelled` + `UserCancelled`，`plan=null` | 安全终止无崩溃 | PASS |
| `WB_01_WhiteBoxPathsAndTimeLimit` | 白盒路径补充 | `maxElapsedMs=1` 触发 `TimeLimit`；多故障 `prepare()`；1 时段排 2 单元触发阶段 2 `Partial` | 准确命中对应终止原因并累计全部感知缺陷 | 全部命中 | PASS |
| `R2_PrepareWallClockBudget` | R2 墙钟预算回归 | 200 教室 × 7×14 时段（`maxElapsedMs=15`）与慢 `validateContext`（`maxElapsedMs=10`） | 及时返回 `BudgetExceeded + TimeLimit`（`nodesVisited=0`），携带 `SearchLimit` | 15ms（75 次 `checkEntry`）即中止并返回预期结果 | PASS |

- **本轮实测通过率**：智能体模块测试 `16/16 (100%)`；全仓库 CTest（`baseline_tests`、`agent_tests`、`legacy_c_tests`）`3/3 (100%)`。
- **当前待集成测试（未计入本轮通过率）**：`AG09`（版本过期 `StaleContext`）、`AG10`（SQLite 事务回滚与重复确认幂等）、数据库持久化增删改查重启测试、Win32 界面联调测试（依赖组员 A 的 `ConflictChecker` 与 `SQLiteScheduleRepository` 实现）。

---

## 2. 白盒测试材料（核心函数：`ScheduleAgent::generatePlan`）

选择 [agent/schedule_agent.cpp](../agent/schedule_agent.cpp) 第 202–959 行的核心控制流函数 `ScheduleAgent::generatePlan`（决策状态机与两阶段调度主控流程，将内部静态子过程 `prepare()`、`searchComplete()`、`searchPartial()` 与 `validatePlan()` 视为调用节点）进行白盒测试分析。

### 2.1 程序流程图

```mermaid
flowchart TD
    A["入口: generatePlan"] --> B["计算统一 deadline 并调用 CandidateGenerator::prepare"]
    B --> C{"problem.cancelled?"}
    C -- "是" --> C1["返回 Cancelled / UserCancelled"]
    C -- "否" --> D{"!problem.inputIssues.ok()?"}
    D -- "是" --> D1["返回 InvalidInput / Precheck"]
    D -- "否" --> DT{"problem.timedOut?"}
    DT -- "是" --> DT1["返回 BudgetExceeded / TimeLimit (nodes=0)"]
    DT -- "否" --> E{"totalRemainingSessions == 0?"}
    E -- "是" --> F["调用 validatePlan([], true)"]
    F --> G{"!verifyReport.ok()?"}
    G -- "是" --> G1["返回 InternalError"]
    G -- "否" --> G2["计算零增量评分并返回 Complete"]
    E -- "否" --> H{"maxPlaceableUpperBound == 0?"}
    H -- "是" --> H1["返回 Infeasible / Precheck"]
    H -- "否" --> I{"completePossibleByPrecheck?"}
    I -- "是" --> I1["执行阶段 1: searchComplete()"]
    I -- "否" --> J{"!stopped && !bestComplete?"}
    I1 --> J
    J -- "是" --> J1["执行阶段 2: searchPartial()"]
    J -- "否" --> K{"stopped && UserCancelled?"}
    J1 --> K
    K -- "是" --> K1["返回 Cancelled / UserCancelled"]
    K -- "否" --> L{"bestComplete.has_value()?"}
    L -- "是" --> L1["finalStatus = Complete"]
    L -- "否" --> M{"bestPartial 非空?"}
    M -- "是" --> M1["finalStatus = Partial"]
    M -- "否" --> N{"stopped?"}
    N -- "是" --> N1["finalStatus = BudgetExceeded"]
    N -- "否" --> N2["finalStatus = Infeasible"]
    L1 --> O{"Complete 或 Partial?"}
    M1 --> O
    N1 --> O
    N2 --> O
    O -- "是" --> P["二次验证 validatePlan(...)"]
    P --> Q{"!verifyReport.ok()?"}
    Q -- "是" --> Q1["返回 InternalError"]
    Q -- "否" --> R["组装评分、解释、未排项并返回 Result::success"]
    O -- "否" --> R
```

### 2.2 控制流图（CFG）与环形复杂度计算

将所有早退出口归并至统一退出节点 `N28`，形成单入口（`N1`）单出口（`N28`）控制流图：

- `N1`：入口、计算 `deadline` 与调用 `CandidateGenerator::prepare()`（L206–220）
- `N2`：判定 `problem.cancelled`（L222）
- `N3`：构造并返回预取消 `Cancelled`（L223–227）
- `N4`：判定 `!problem.inputIssues.ok()`（L230）
- `N5`：构造并返回 `InvalidInput`（L231–236）
- `N4b`：判定 `problem.timedOut`（L239）
- `N5b`：构造并返回准备阶段超时 `BudgetExceeded / TimeLimit`（L240–309）
- `N6`：判定 `problem.totalRemainingSessions == 0`（L313）
- `N7`：零增量 `validatePlan` 与判定 `!verifyReport.ok()`（L314–315）
- `N8`：返回零增量 `InternalError`（L316–320）
- `N9`：零增量评分并返回 `Complete`（L323–350）
- `N10`：预检查界与判定 `maxPlaceableUpperBound == 0`（L354–366）
- `N11`：构造并返回 `Infeasible / Precheck`（L367–397）
- `N12`：判定 `completePossibleByPrecheck`（L669）
- `N13`：调用 `searchComplete()`（L670）
- `N14`：判定 `!stopped && !bestComplete.has_value()`（L674）
- `N15`：调用 `searchPartial()`（L752）
- `N16`：判定 `stopped && stopReason == UserCancelled`（L756）
- `N17`：返回搜后 `Cancelled`（L757–761）
- `N18`：判定 `bestComplete.has_value()`（L770）
- `N19`：置 `finalStatus = Complete`（L771–773）
- `N20`：判定 `bestPartial.has_value() && !bestPartial->records.empty()`（L774）
- `N21`：置 `finalStatus = Partial`（L775–776）
- `N22`：判定 `stopped`（L777）
- `N23a`：置 `finalStatus = BudgetExceeded`（L778）
- `N23b`：置 `finalStatus = Infeasible`（L780）
- `N24`：规范化排序与判定 `finalStatus == Complete || finalStatus == Partial`（L784–805）
- `N25`：二次验证 `validatePlan` 与判定 `!verifyReport.ok()`（L806–808）
- `N26`：返回二次验证 `InternalError`（L809–813）
- `N27`：构建未排项、评分、解释并返回 `Result::success`（L818–950）
- `N28`：统一出口

```mermaid
flowchart TD
    N1 --> N2
    N2 -- "T" --> N3 --> N28
    N2 -- "F" --> N4
    N4 -- "T" --> N5 --> N28
    N4 -- "F" --> N4b
    N4b -- "T" --> N5b --> N28
    N4b -- "F" --> N6
    N6 -- "T" --> N7
    N7 -- "T" --> N8 --> N28
    N7 -- "F" --> N9 --> N28
    N6 -- "F" --> N10
    N10 -- "T" --> N11 --> N28
    N10 -- "F" --> N12
    N12 -- "T" --> N13 --> N14
    N12 -- "F" --> N14
    N14 -- "T" --> N15 --> N16
    N14 -- "F" --> N16
    N16 -- "T" --> N17 --> N28
    N16 -- "F" --> N18
    N18 -- "T" --> N19 --> N24
    N18 -- "F" --> N20
    N20 -- "T" --> N21 --> N24
    N20 -- "F" --> N22
    N22 -- "T" --> N23a --> N24
    N22 -- "F" --> N23b --> N24
    N24 -- "T" --> N25
    N25 -- "T" --> N26 --> N28
    N25 -- "F" --> N27 --> N28
    N24 -- "F" --> N27
```

- **节点数 $N = 31$**
- **边数 $E = 44$**
- **判定节点数 $P = 14$**（`N2, N4, N4b, N6, N7, N10, N12, N14, N16, N18, N20, N22, N24, N25`）
- **环形复杂度**：
  $$V(G) = E - N + 2 = 44 - 31 + 2 = 15 = P + 1$$

### 2.3 独立基本路径与对应测试用例

| 路径编号 | 独立路径节点序列 | 覆盖语义 | 实测用例映射 |
|---|---|---|---|
| `P1` | `N1-N2-N3-N28` | 准备阶段即响应用户取消 | `AG12_MultithreadedCancellation`（预取消） |
| `P2` | `N1-N2-N4-N5-N28` | 输入或现有课表校验失败 | `BB_01`、`BB_02`、`BB_03`、`CHK_01` |
| `P3` | `N1-N2-N4-N6-N7-N8-N28` | 零增量路径二次验证失败返回 `InternalError` | `CHK_01_CheckerDoublePropagation` |
| `P4` | `N1-N2-N4-N6-N7-N9-N28` | 所有目标已排满，0 增量 `Complete` | `AG08_IncrementalCompletionAndZeroRemaining` |
| `P5` | `N1-N2-N4-N6-N10-N11-N28` | 静态预检查无任何候选，证明 `Infeasible` | `AG02`、`AG04` |
| `P6` | `N1-N2-N4-N6-N10-N12-N13-N14-N16-N18-N19-N24-N25-N27-N28` | 阶段 1 找到 `Complete` 且二次验证通过 | `AG01`、`AG03`、`AG05-A`、`AG08-A`、`AG11` |
| `P7` | `N1-N2-N4-N6-N10-N12-N13-N14-N16-N17-N28` | 搜索过程中工作线程取消 | `AG12_MultithreadedCancellation` |
| `P8` | `N1-N2-N4-N6-N10-N12-N14-N15-N16-N18-N20-N21-N24-N25-N27-N28` | 预检查即知无法排满，跳过阶段 1，阶段 2 求得最优 `Partial` | `WB_01_WhiteBoxPathsAndTimeLimit` |
| `P9` | `N1-N2-N4-N6-N10-N12-N13-N14-N15-N16-N18-N20-N21-N24-N25-N27-N28` | 阶段 1 穷尽无完整解，阶段 2 求得 `Partial + Exhausted` | `AG05_MRVBacktrackingAndPartialExhausted` |
| `P10` | `N1-N2-N4-N6-N10-N12-N13-N14-N16-N18-N20-N21-N24-N25-N27-N28`（`stopped=true`） | 节点预算耗尽但已有部分解，输出 `Partial + NodeLimit` | `AG06_TinyNodeBudgetNoFalseInfeasible`（`maxNodes=3`） |
| `P11` | `N1-N2-N4-N6-N10-N12-N13-N14-N16-N18-N20-N22-N23a-N24-N27-N28` | 节点/时间耗尽且 0 放置，输出 `BudgetExceeded` | `AG06`（`maxNodes=1`）、`WB_01`（`TimeLimit`） |
| `P12` | `N1-N2-N4-N6-N10-N12-N13-N14-N15-N16-N18-N20-N22-N23b-N24-N27-N28` | 动态候选全部冲突穷尽且 0 放置，输出 `Infeasible + Exhausted` | 结构可覆盖（依赖运行时 `checkEntry` 动态否决全部首层分支） |
| `P13` | `N1-N2-N4-N6-N10-N12-N13-N14-N16-N18-N19-N24-N25-N26-N28` | 方案二次验证失败返回 `InternalError` | `CHK_01_CheckerDoublePropagation` |
| `P14` | `catch (const std::exception&)` 异常边界路径 | 注入的 `IConflictChecker` 抛出异常被捕获并转为 `InternalError` | `CHK_01_CheckerDoublePropagation` |
| `P15` | `N1-N2-N4-N4b-N5b-N28` | 候选准备阶段触及墙钟预算并返回 `BudgetExceeded / TimeLimit` | `R2_PrepareWallClockBudget` |

### 2.4 语句、分支与条件覆盖分析

- **语句覆盖**：主控分支中除 `N23b`（`Infeasible + Exhausted` 需静态可行但搜索首层动态全部被外部校验器拒绝）外，其余 30/31 节点均在 `agent_tests` 中实际执行。
- **分支 / 条件覆盖**：
  - `N14 (!stopped && !bestComplete)`：覆盖 `(T,T)->T`（进入阶段 2）、`(F,*)->F`（`AG06`/`AG12` 中断跳过阶段 2）、`(T,F)->F`（`AG01` 找到完整解跳过阶段 2）。
  - `N16 (stopped && stopReason == UserCancelled)`：覆盖 `(T,T)->T`（`AG12`）、`(T,F)->F`（`AG06`/`WB_01` 超预算非取消）、`(F,*)->F`（`AG01` 正常穷尽）。
  - `N20 (bestPartial.has_value() && !bestPartial->records.empty())`：覆盖 `(T,T)->T`（`AG05-B`/`AG06 maxNodes=3`）与 `(F,*)->F`（`AG06 maxNodes=1`）。
  - `N24 (finalStatus == Complete || finalStatus == Partial)`：覆盖 `(T,*)->T`（`Complete`）、`(F,T)->T`（`Partial`）、`(F,F)->F`（`BudgetExceeded`/`Infeasible`）。

---

## 3. 黑盒测试材料

### 3.1 等价类划分（课程与排课请求输入）

| 测试维度 | 有效等价类 | 无效等价类 | 实测用例 |
|---|---|---|---|
| 学期配置 | 已配置有效 `SemesterSettings`（周一开学，1–30 周，1–14 节） | `semester == std::nullopt`（未配置） | `BB_01`、基线测试 |
| `targetCourseIds` | 非空、无重复、全部存在于 `context.courses` | 空集合、含重复 ID、含不存在 ID | `BB_01` |
| `preferences` 权重 | 5 项均在 `[0, 10]` | 任一项 `< 0` 或 `> 10` | `BB_02` |
| `SearchBudget` | `maxNodes > 0`，`maxElapsedMs` 为正或 `nullopt` | `maxNodes <= 0` 或 `maxElapsedMs <= 0` | `BB_02`、`WB_01` |
| 课程周次范围 | `1 <= weekFrom <= weekTo <= totalWeeks` 且有效周非空 | `weekTo > totalWeeks` 或单双周区间无有效周 | `BB_02`、基线测试 |
| 已有课表配额 | `existingSessions <= weeklyPeriods / sessionPeriods` | `existingSessions > sessionsPerWeek`（超排） | `BB_03`、`AG08` |

### 3.2 边界值分析

| 参数 | 合法边界值（已实测） | 非法边界值（已实测） | 对应测试 |
|---|---|---|---|
| 星期 `weekday` | `1`（周一）、`7`（周日） | `0`、`8`（构造函数抛 `std::invalid_argument`） | `BB_02`、`baseline_tests` |
| 节次 `startPeriod` / `endPeriod` | `1`、`13..14`（共 14 节） | `0`、`start=14, duration=2`（越界至 15） | `BB_02`、`baseline_tests` |
| 周次 `totalWeeks` / `weekFrom..weekTo` | `1`、`30`（最大 30 周）、`weekTo == totalWeeks` | `31`、`weekTo > totalWeeks`、`WeekPattern(2,2,Odd)` | `BB_02`、`baseline_tests` |
| 班级人数与教室容量 | `studentCount == capacity`（如 `45 == 45`） | `studentCount = 0`、`capacity = 0`、`capacity = studentCount - 1` | `BB_02`、`AG04`、`baseline_tests` |
| 软惩罚权重 | `0`、`10` | `-1`、`11` | `BB_02` |
| 搜索节点预算 | `maxNodes = 1`（最小正预算） | `maxNodes = 0`、`-5` | `BB_02`、`AG06`、`WB_01` |

### 3.3 业务场景与持久化操作黑盒矩阵

| 场景类别 | 预期结果 | 当前状态与说明 |
|---|---|---|
| 正常补排、无冲突、单双周共存、零增量补排 | 输出 `Complete` 且不修改已有安排，满足 `H01–H10` | **已实测通过**（`AG01`、`AG03`、`AG08`） |
| 教师/班级/教室冲突、容量/类型不足 | 输出 `Infeasible` 或避让，定位具体 `BlockingReason` | **已实测通过**（`AG02`、`AG04`、`AG05`） |
| 极小节点/时间预算、工作线程取消 | 输出 `Partial`/`BudgetExceeded`/`Cancelled`，不误报无解 | **已实测通过**（`AG06`、`AG12`、`WB_01`） |
| 候选/正式课表保存、重新加载、删除、回滚与幂等确认 | Draft 保存不改 `revision`；确认成功 `revision+1`；`StaleContext` 拒绝过期确认；依赖删除拦截 | **待与组员 A 集成后实测**（当前基线仅包含 `DatabaseConnection` 建表/回滚/重开 4 项基础设施验证） |
