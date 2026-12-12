# 智能排课智能体实现说明与决策结果（组员 B）

日期：2026-12-11<br>
分支：`feature/schedule-agent`<br>
契约基线：[设计入口](README.md)、[智能体设计 v1](agent-design.md)、[模块接口契约 v1](interfaces.md)、[组员接手指南](team-onboarding.md)

## 1. 目标、环境与“感知—决策—验证—执行”闭环

### 1.1 智能体目标与任务环境

- **任务目标**：在一个学期的多行政班级、多教师、多教室排课环境中，**严格保留全部已有正式安排**，为请求集合 `targetCourseIds` 中的课程补排剩余周课时；优先满足全部硬约束 `H01–H10`，在可行范围内最小化可解释的整数软惩罚总分。
- **环境特征**：
  - **可观察性与确定性**：单次调用接收只读的一致性快照 `ScheduleContext`（含 `revision`、`SemesterSettings`、教师/班级/教室实体及其不可用时段、课程需求、已有正式安排 `currentEntries`），结合 `PlanningRequest`（目标课程、5 项 `0..10` 偏好权重、`SearchBudget`）与跨线程 `CancellationToken`。
  - **纯本地自主决策**：不依赖云端大模型或外部求解服务；通过 `IConflictChecker` 对接领域硬约束，自身不读写 SQLite、不修改输入快照、不控制 Win32 界面窗口。
  - **执行边界**：智能体仅返回候选 `PlanResult` 供应用层预览与持久化；只有 `Complete` 方案在用户显式确认后，由 `PlanningService` 与 `IScheduleRepository`（组员 A 负责）在事务内重校验并落库。

### 1.2 闭环流程

```mermaid
flowchart TD
    S["开始: PlanningRequest + ScheduleContext"] --> P["感知阶段: CandidateGenerator::prepare（含统一 deadline 预算检查）"]
    P --> C1{"是否已请求取消?"}
    C1 -- "是" --> R1["返回 Cancelled / UserCancelled (plan=null)"]
    C1 -- "否" --> C2{"输入或已有课表是否存在错误?"}
    C2 -- "是" --> R2["返回 InvalidInput / Precheck (含 inputIssues)"]
    C2 -- "否" --> CT{"准备阶段是否触发墙钟超时?"}
    CT -- "是" --> RT["返回 BudgetExceeded / TimeLimit (nodes=0)"]
    CT -- "否" --> C3{"剩余需排课时 == 0?"}
    C3 -- "是" --> V0["IConflictChecker::validatePlan([], complete=true)"]
    V0 --> R3["返回 0 增量 Complete + 评分"]
    C3 -- "否" --> PRE{"所有目标课程均无可用候选?"}
    PRE -- "是" --> R4["返回 Infeasible / Precheck + 阻塞原因"]
    PRE -- "否" --> PH1{"各课不同合法时段数 >= 剩余单元数?"}
    PH1 -- "是" --> S1["阶段1: 有限回溯 + MRV 搜索完整方案"]
    PH1 -- "否" --> PH2["阶段2: 上界剪枝部分最大化搜索"]
    S1 --> D1{"是否已找到完整方案或预算耗尽?"}
    D1 -- "未找到且未超预算" --> PH2
    D1 -- "已找到完整方案或已停止" --> STAT["确定状态: Complete / Partial / BudgetExceeded / Infeasible / Cancelled"]
    PH2 --> STAT
    STAT --> V2{"状态为 Complete 或 Partial?"}
    V2 -- "是" --> CHK["二次验证: IConflictChecker::validatePlan"]
    CHK -- "不通过" --> ERR["返回 ServiceError::InternalError"]
    CHK -- "通过" --> EXP["生成 ScoreBreakdown、UnscheduledItem 与 DecisionExplanation"]
    V2 -- "否" --> EXP
    EXP --> OUT["输出 PlanResult（供预览；Complete 经用户确认后由 A 端落库）"]
```

## 2. 核心类与模块交互

### 2.1 核心类说明（`agent/`）

| 类名 | 文件位置 | 职责 |
|---|---|---|
| `IScheduleAgent` | [schedule_agent.h](../agent/schedule_agent.h) | 公共智能体端口，定义 `generatePlan(context, request, cancellation, progress)` |
| `ScheduleAgent` | [schedule_agent.h](../agent/schedule_agent.h)、[schedule_agent.cpp](../agent/schedule_agent.cpp) | 实现感知、两阶段有限回溯决策、预算/取消响应、二次验证、状态机判定与结构化解释装配 |
| `CandidateGenerator` | [candidate_generator.h](../agent/candidate_generator.h)、[candidate_generator.cpp](../agent/candidate_generator.cpp) | 校验学期配置/偏好/预算/ID 引用/周次边界/`validateContext`；枚举 `(weekday, startPeriod, classroomId)` 并统计 `BlockingReason` |
| `PlanEvaluator` | [plan_evaluator.h](../agent/plan_evaluator.h)、[plan_evaluator.cpp](../agent/plan_evaluator.cpp) | 计算 5 项软目标惩罚及 64 位 `totalPenalty`，提供基于周/日位掩码的精确 $O(\text{weeks})$ 增量惩罚 `deltaPenalty` |

### 2.2 决策策略与软目标评分

1. **感知与静态预检查**：
   - 验证 `SemesterSettings` 已配置、目标课程非空且无重复、权重在 `0..10`、`maxNodes > 0`、`maxElapsedMs > 0`（若设置）、实体 ID 无重复、课程教师/班级引用与 `WeekPattern` 不越界、已有安排不超时段/容量/类型/不可用及周课时上限，并调用 `checker_.validateContext(context)`。
   - 静态候选生成按 `(weekday, startPeriod, classroom.code, classroom.id)` 固定顺序枚举，记录 `NoAllowedSlot`、`NoCapacityMatch`、`NoRoomTypeMatch`、`TeacherUnavailable`、`RoomUnavailable`、`TeacherOverlap`、`GroupOverlap`、`RoomOverlap`、`CourseOverlap` 阻塞统计与代表性 `ConstraintIssue`，同时调用 `checker_.checkEntry(context, candidate, {})`。
2. **两阶段搜索与有序枚举**：
   - **MRV 变量选择**：每层递归优先选择剩余合法候选最少的待排课程（平局按课程 `code`、`id` 升序）。
   - **增量惩罚排序与防重复**：合法候选按 `(deltaPenalty, weekday, startPeriod, classroomCode, classroomId)` 排序；同一课程的多个剩余单元强制要求静态候选序号 `staticIndex > lastStaticIdx[course]`，避免排列重复的同时保留全部合法组合。
   - **两阶段调度**：若预检查不排除完整性，阶段 1 专注搜索并缓存最低惩罚的 `Complete` 方案（同时沿途缓存最优 `Partial`）；若无解且预算允许，阶段 2 启用上界剪枝搜索最大化已排周课时的 `Partial` 方案。
   - **预算与取消**：在 `ScheduleAgent::generatePlan` 入口计算统一 `deadline` 并传入 `CandidateGenerator::prepare`，使实体校验、`validateContext` 边界、`(weekday, startPeriod, classroom)` 候选枚举循环、以及阶段 1/阶段 2 搜索共享同一时间截止点；同时支持 `maxNodes` 与 `CancellationToken`，并在内层检查循环中周期性检查时间与取消标志；通过 `ProgressCallback` 上报进度。
   - **联调性能观察（R2 审查备注）**：当教室数量较大（如 200 教室 × 7×14 时段）时，`CandidateGenerator::prepare` 会对通过静态检查的候选调用 `IConflictChecker::checkEntry`；加入 `deadline` 可保证墙钟预算严格受控，后续若发现单次 `checkEntry` 耗时偏高，可在联调阶段结合组员 A 的 `ConflictChecker` 内部索引做协同优化。
3. **5 项整数软目标（权重范围 0–10，越小越好）**：
   - `latePeriods`（默认权重 3）：目标班级生效周内第 11–14 节占用节数（按班级去重）。
   - `dailyLoad`（默认权重 2）：目标班级生效周每天超过 6 节部分取平方求和。
   - `consecutiveTeaching`（默认权重 2）：目标教师生效周每天连续授课超过 4 节部分取平方求和。
   - `groupGaps`（默认权重 1）：目标班级每天首末节之间未排课且在 `allowedSlots` 内的节数。
   - `spareCapacity`（默认权重 1）：范围内每条安排每个生效周的 `(capacity - studentCount) * duration`。

### 2.3 智能排课执行顺序图（对应当前实现与待对接位）

```mermaid
sequenceDiagram
    participant Caller as "PlanningService / 测试用例"
    participant Agent as "ScheduleAgent"
    participant Gen as "CandidateGenerator"
    participant Eval as "PlanEvaluator"
    participant Checker as "IConflictChecker"

    Caller->>Agent: generatePlan(context, request, cancellation, progress)
    Agent->>Gen: prepare(context, request, checker, cancellation)
    Gen->>Checker: validateContext(context)
    Checker-->>Gen: ValidationReport
    loop 静态候选检查
        Gen->>Checker: checkEntry(context, candidate, {})
        Checker-->>Gen: ValidationReport
    end
    Gen-->>Agent: PreparedProblem（含候选与静态阻塞统计）
    Agent->>Eval: createState(context, targets, {}, preferences)
    loop 有限回溯（受 maxNodes / maxElapsedMs / cancellation 控制）
        Agent->>Checker: checkEntry(context, candidate, placedAdditions)
        Checker-->>Agent: ValidationReport
        Agent->>Eval: deltaPenalty(...) / pushEntry(...) / popEntry(...)
        Agent-->>Caller: progress(SearchProgress)
    end
    Agent->>Checker: validatePlan(context, finalEntries, targets, isComplete)
    Checker-->>Agent: ValidationReport
    Agent-->>Caller: Result<PlanResult>（含状态、方案、评分、未排项、DecisionExplanation）
```

## 3. 典型场景实测决策结果（摘自真实运行日志）

以下结果来自 Release 模式实测日志 [agent-tests-release.log](evidence/agent-tests-release.log)（全部 16 项测试均通过）：

| 场景类别 | 用例编号 | 输入特征 | 实测状态与终止原因 | 实测关键输出与核验结论 |
|---|---|---|---|---|
| 正常与穷举最优 | `AG01_SmallFeasibleAndExhaustiveOracle` | 2 门课（共 3 单元）、2 间教室、8 个可用时段 | `Complete` / `Exhausted` | 新增 3 条安排，`totalPenalty=540`，`nodes=163`，与独立穷举求解器全局最优解一致，独立周次展开通过 `H01–H10` |
| 冲突定位 | `AG02_ConflictsAndLocalizedBlockers` | 仅 1 个已被 `C01` 占用的时段，待排 `C02`（同教师）、`C03`（同班级）、`C04`（同教室） | `Infeasible` / `Precheck` | 分别精确定位 `TeacherOverlap`、`GroupOverlap`、`RoomOverlap` 阻塞原因及代表性冲突记录 |
| 单双周共存与冲突 | `AG03_WeekParityCoexistence` | 同一时段同教室，`C01` 为 1–18 单周；分别测试 `C02`（双周）与 `C03`（3–17 单周） | `Complete` 与 `Infeasible` | `C02` 成功共存排满；`C03` 正确识别单周交集并拒绝 |
| 资源不足 | `AG04_CapacityAndTypeInfeasible` | 60 人班级选 `Lab` 课；仅提供 `General(40)` 与 `Lab(50)` 教室 | `Infeasible` / `Precheck` | 无虚假写入，输出 `remainingWeeklyPeriods=2`，同时给出 `NoCapacityMatch` 与 `NoRoomTypeMatch` 证据 |
| 耦合回溯与部分证明 | `AG05_MRVBacktrackingAndPartialExhausted` | 同教师两门课容量受限耦合；3 门课抢 2 个时段 | `Complete` 与 `Partial` / `Exhausted` | 2 门耦合课通过回溯排满；3 抢 2 场景输出 2 条最优部分安排并置 `completeSearch=true` |
| 极小预算不误报无解 | `AG06_TinyNodeBudgetNoFalseInfeasible` | 大空间设置 `maxNodes=3` 与 `maxNodes=1` | `Partial`/`BudgetExceeded` + `NodeLimit` | `maxNodes=3` 得 `Partial`，`maxNodes=1` 得 `BudgetExceeded`，均保持 `completeSearch=false` |
| 偏好优化与评分复核 | `AG11_SoftScoringWeightsAndDelta` | 切换 `latePeriods` 与 `spareCapacity` 权重 + 5 项全指标手算验证 | `Complete` / `Exhausted` | 权重调整驱动选课切换，增量 `deltaPenalty` 与 5 项原始/加权分数与独立暴力计分器完全一致 |
| 增量补排与零增量 | `AG08_IncrementalCompletionAndZeroRemaining` | 4 节周课时已排 2 节 + 基线 `exampleContext()` | `Complete` / `Exhausted` | 仅补排 1 条 2 节新记录并原样保留旧记录；已满课程返回 0 增量 `Complete` |
| 线程取消 | `AG12_MultithreadedCancellation` | 工作线程回调触发 `source.cancel()` 与预取消令牌 | `Cancelled` / `UserCancelled` | `plan` 为空，无崩溃且不触发二次误报 |
| 准备阶段墙钟约束（R2） | `R2_PrepareWallClockBudget` | 200 教室 × 7×14 时段（`maxElapsedMs=15`）及慢 `validateContext`（`maxElapsedMs=10`） | `BudgetExceeded` / `TimeLimit` | 200 教室准备在 `15ms`（75 次 `checkEntry`）即中止，`nodesVisited=0`，附 `SearchLimit` 阻塞说明 |

## 4. 与组员 A 的待对接边界

组员 B 仅在独立模块边界内完成 `ss_agent` 与测试替身验证；以下接口位保持契约冻结，等待组员 A 完成实现后联调：

1. **生产规则校验器**：将测试替身 `ConflictCheckerDouble` 替换为组员 A 实现的 `ConflictChecker`（`domain/conflict_checker.cpp`）。
2. **应用层服务集成**：在 `application/services.h` 声明的 `PlanningService` 中组合 `IScheduleRepository`、`IScheduleAgent` 与 `IConflictChecker`，打通快照读取、草稿落库（`storeDraft`）、版本校验提交（`commitPlan`）与 `rejectDraft`。
3. **尚待 A+B 联调实测的验收项**：`AG09`（预览后修改资料触发 `StaleContext`）、`AG10`（事务失败回滚与重复确认幂等 `AlreadyApplied`）、Win32 界面取消与 SQLite 持久化重启测试。
