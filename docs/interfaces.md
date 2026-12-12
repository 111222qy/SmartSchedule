# 模块接口契约 v1

## 1. 通用约定

语言 C++17，命名空间 `smartschedule`，UTF-8 文本，正 64 位数据库 ID，64 位 revision/惩罚/节点数。输入使用只读引用，返回值拥有数据；不跨线程共享可变领域对象或 SQLite 连接。

公共模型与接口现已落实为头文件，基础值对象已实现；课程管理、完整冲突检查、SQLite 仓储和智能体算法仍待 A/B 实现。下面的接口声明省略领域类型的完整定义，实际声明以链接的头文件为准。`domain` 不包含应用服务、仓储或 Win32 头文件。

预期头文件位置：`domain/model.h`、`domain/planning.h`、`domain/conflict_checker.h`、`agent/schedule_agent.h`、`application/ports/schedule_repository.h`、`application/services.h`。

当前头文件：[模型](../domain/model.h)、[结果](../domain/result.h)、[排课 DTO](../domain/planning.h)、[冲突检查](../domain/conflict_checker.h)、[智能体接口](../agent/schedule_agent.h)、[仓储接口](../application/ports/schedule_repository.h)、[应用服务](../application/services.h)。实体通过只读 `data()` 返回已校验的数据；Create/Update 使用对应的 Data 输入记录。

## 2. 数据类型

| 类型 | 必需内容 |
|---|---|
| `EntityId`, `PlanId`, `Revision` | `std::int64_t`；新建资料可通过专用 Create 命令省略 ID，不能以 0 伪装已有 ID |
| `WeekRule` | Every、Odd、Even；存储映射 every/odd/even |
| `WeekPattern` | weekFrom、weekTo、rule；`activeWeeks(totalWeeks)` 返回升序周号集合 |
| `TimeSlot` | weekday、startPeriod、duration；包含式结束节由公式计算 |
| `Unavailability` | TimeSlot、WeekPattern；归属于教师或教室 |
| `ScheduleEntry` | 正式 ID、courseId、classroomId、TimeSlot |
| `ProposedEntry` | entryIndex、courseId、classroomId、TimeSlot；没有正式 ID |
| `ScheduleContext` | revision、可选 SemesterSettings、teachers、groups、classrooms、courses、currentEntries；实体包含不可用时间；仅首次配置前设置可为空，此时 revision=0 |
| `PlanningRequest` | 唯一非空 targetCourseIds、preferences、budget |
| `SchedulingPreferences` | 晚课/日负荷/连续课/空档/容量富余五项 0—10 整数权重 |
| `SearchBudget` | maxNodes、可选 maxElapsedMs；默认 50000 节点、3000 ms；仅测试可关闭墙钟截止 |
| `ConstraintIssue` | 约束编号、错误类型、courseIds、entryIds/候选序号、资源 ID、相交周与时间、说明 |
| `ValidationReport` | issues 列表；`ok()` 当且仅当为空 |
| `ScoreBreakdown` | 五项 raw/weight/weighted，64 位 totalPenalty；越小越好 |
| `UnscheduledItem` | courseId、remainingWeeklyPeriods、阻塞原因统计与代表性证据 |
| `DecisionExplanation` | 选择理由、实际考察的备选、约束与评分依据、搜索限制 |
| `SchedulePlan` | 可选持久化 planId、baseContext、request、新增 entries、结果状态/统计、评分、未排项目、解释、算法/契约版本 |
| `PlanResult` | resultStatus、terminationReason、可选 SchedulePlan、inputIssues、搜索统计；Cancelled/InvalidInput 无可执行方案 |
| `CommitReceipt` | planId、新正式记录 ID 列表、appliedRevision、appliedAt、alreadyApplied |
| `MutationReceipt` | 受影响实体 ID、newRevision |

结果状态、终止原因和生命周期分别见 [智能体状态定义](agent-design.md)。持久化 ID 只能由仓储分配；不以原向量下标表示稳定的课程、教师、班级、教室身份。

## 3. 统一错误结果

公共服务使用 `Result<T>`（`std::variant<T, ServiceError>` 的封装），无值成功使用 `Unit`。可预期失败不抛异常到 UI；资源/数据库异常由服务边界转换并保留诊断信息。

```cpp
enum class ErrorCode {
    NotConfigured, InvalidInput, NotFound, DuplicateCode,
    ValidationFailed, StaleContext, NotExecutable,
    Busy, StorageError, InternalError
};
// ServiceError: code, userMessage, optional ValidationReport, diagnosticId。
// Result<T>: hasValue(), value(), error()；无值分支禁止读取 value()。
```

`AlreadyApplied` 是成功的 `CommitReceipt.alreadyApplied=true`，不是再次执行。资源无法排满属于正常 PlanResult，不当作 StorageError。数据库锁超时返回 Busy，保留预览供用户重试；版本过期返回 StaleContext，要求重生成。

## 4. 领域验证接口（A 实现，B 独立验证）

基线补充纯抽象 `IConflictChecker`，方法与下面的生产类相同；`ConflictChecker final` 实现该接口，其业务方法留待 A 编写。应用服务和 B 的算法依赖 `IConflictChecker`，便于在 A 完成前注入测试替身。替身只用于模块测试，不得当作最终业务校验。

```cpp
class ConflictChecker {
public:
    ValidationReport validateContext(const ScheduleContext& context) const;

    // 编辑时忽略一个正式 ID；context 中必须仍有全部其他安排。
    ValidationReport checkEntry(
        const ScheduleContext& context,
        const ProposedEntry& candidate,
        const std::vector<ProposedEntry>& additionalEntries,
        std::optional<EntityId> excludedEntryId = std::nullopt) const;

    ValidationReport validatePlan(
        const ScheduleContext& context,
        const std::vector<ProposedEntry>& additions,
        const std::vector<EntityId>& targetCourseIds,
        bool requireComplete) const;
};
```

`checkEntry` 验证自身并检查对正式安排及 additionalEntries 的冲突，additionalEntries 不含自身，不得通过排除任意记录来放宽规则；编辑服务必须核实 excludedEntryId 就是用户正在编辑的记录。

`validateContext` 验证现有数据全部硬约束，但允许课程尚未排满。`validatePlan` 必须检查 H01—H10、候选之间冲突、范围只含目标课程、周课时上限；requireComplete=true 时目标课程每个生效周恰好排满。输入为空且目标均已排满合法。禁止只验证 additions 内部而遗漏原课表。

## 5. 智能体接口（B 实现）

```cpp
class CancellationToken {
public:
    bool isCancellationRequested() const noexcept;
};

struct SearchProgress;  // taskId 由应用层包装；包含节点数、已排/待排课时。
using ProgressCallback = std::function<void(const SearchProgress&)>;

class IScheduleAgent {
public:
    virtual ~IScheduleAgent() = default;
    virtual Result<PlanResult> generatePlan(
        const ScheduleContext& context,
        const PlanningRequest& request,
        const CancellationToken& cancellation,
        ProgressCallback progress) const = 0;
};

// ScheduleAgent 实现上述接口，依赖 ConflictChecker、CandidateGenerator、PlanEvaluator。
```

智能体不读写数据库，不修改 context，不控制窗口；进度回调在工作线程执行，应用层必须限频后转交 UI。解释随结果一次生成，不能由 UI 根据名称拼接出虚假的决策过程。相同快照、参数和节点遍历范围遵循稳定顺序。

## 6. 仓储接口（A 实现）

```cpp
using MutationValidator = std::function<ValidationReport(
    const ScheduleContext& before, const ScheduleContext& after)>;
using PlanCommitValidator = std::function<ValidationReport(
    const ScheduleContext& current, const SchedulePlan& plan)>;

class IScheduleRepository {
public:
    virtual ~IScheduleRepository() = default;
    virtual Result<ScheduleContext> loadContext() const = 0;
    virtual Result<MutationReceipt> applyMutation(
        const CatalogOrScheduleMutation& mutation,
        Revision expectedRevision,
        const MutationValidator& validator) = 0;
    virtual Result<PlanId> storeDraft(const SchedulePlan& plan) = 0;
    virtual Result<StoredPlan> loadPlan(PlanId id) const = 0;
    virtual Result<Unit> rejectDraft(PlanId id) = 0;
    virtual Result<CommitReceipt> commitPlan(
        PlanId id, Revision expectedBaseRevision,
        const PlanCommitValidator& validator) = 0;
};
```

`CatalogOrScheduleMutation` 为强类型命令的 variant，覆盖 Create/Update/Delete Teacher、StudentGroup、Classroom、Course、Unavailability、ScheduleEntry 及 ConfigureSemester。每个命令包含完整的新值和所操作 ID；禁止接受任意 SQL 或任意回调执行写入。配置向导允许 before 未配置、expectedRevision=0，以专用初始状态验证器创建配置。

`applyMutation`：开启写事务、检查 revision、获得 before、应用命令获得 after、调用验证器，验证通过后 revision 加一并提交。新建可先在事务内插入以分配 ID，再重载验证；失败回滚，不能提前报告成功。手动编辑不会要求所有课程排满，但不得令已有课表非法。

未配置时，`loadContext()` 返回设置为空的 Context，只有 ConfigureSemester 可以使用它；其他应用服务先返回 NotConfigured。配置命令创建 id=1、revision=0 的设置行和时段集合，验证后统一增为 revision=1。不能以固定虚构日期填充 before。

`storeDraft`：原子写入全部快照、请求、结果和候选明细；只能生成 Draft，不写正式课表、不递增业务 revision。输入来源版本即使已经落后也可保存供查看，但 UI 显示过期；确认仍需强制检查。Cancelled/InvalidInput 不保存为可执行候选。

`commitPlan`：事务内检查存储的 baseRevision、调用者 expectedBaseRevision 和当前 revision。验证器同时确认当前上下文和来源快照等价、只补排且排满；仓储自身保证新增明细与快照一致、状态合法、幂等和原子性。若资源已删除、版本已变化则标记 Stale 并提交该状态，返回 StaleContext。Applied 优先返回原 receipt；不会因当前版本更高而再次插入或误判失败。

验证器仅使用传入值，不能访问仓储；避免重入和锁死。仓储不将“事务开始前应用层已验证”作为充分条件。

## 7. 应用服务与界面契约

| 服务方法 | 输入 | 输出/语义 |
|---|---|---|
| `CatalogService::execute` | 强类型资料命令、expectedRevision | MutationReceipt；全课表受影响规则验证 |
| `ScheduleService::execute` | 手动安排命令、expectedRevision | MutationReceipt；允许未排满，禁止超排/冲突 |
| `ScheduleService::loadWeek` | groupId、week | 按星期/节次排序的课程显示数据及 revision |
| `ScheduleService::exportWeek` | groupId、week、用户所选路径 | UTF-8 CSV 导出结果；按 CSV 规则引用逗号/引号/换行，不修改 revision |
| `PlanningService::generate` | PlanningRequest、取消标志、进度回调 | PlanPreview，含可选 planId；重载快照→生成→二次验证→存草稿 |
| `PlanningService::loadPreview` | planId | 原快照下的预览，附当前版本是否过期 |
| `PlanningService::confirm` | planId、预览的 baseRevision | CommitReceipt 或结构化错误；仅响应用户确认操作 |
| `PlanningService::reject` | planId | 将 Draft 置 Rejected，正式课表不变 |

生成接口同步运行在调用它的工作线程；UI 控制器负责线程、taskId、取消和结果投递。SQLite 仓储实例与连接归属该工作线程，确认也由单次后台用例完成；不能把 UI 线程的仓储连接传给工作线程。

集成实现：`application/planning_service.cpp` 复核完整冻结快照、请求、候选编号/范围、共享硬约束，并重算已有评分。`confirm` 通过仓储写事务内回调执行同样的复核。`PlanPreview` 新增只读展示字段 `lifecycle` 和可选 `receipt`，不改变已存 JSON；`stale` 只将未执行草稿与当前 revision 比较，Applied 不因自己执行后的版本变化被误标过期。

`app/planning_task.*` 在工作线程创建仓储，用互斥保护的值传递结果；UI 定时轮询。一轮结果取出前不能启动下一任务。关闭时取消生成、join 并拒绝本次打开/生成的未确认候选；已执行方案不被清理。偏好权重与智能体一致，范围为 0—10。界面时间预算为 1—60000ms；服务还支持无时间预算（null），但始终需要正节点预算，并拒绝会溢出单调时钟的时限。

## 8. A/B 对接样例（设计数据）

学期 18 周；允许周一至周五第 1—10 节；教师 T01；班级 G01，40 人；教室 R01，general，50 座；课程 C01，每周 4 节、每次 2 节、第 1—18 周 every。

已存在 C01 周一第 1—2 节；请求 targetCourseIds=[C01]。智能体输出应只新增一条 2 节合法安排，保持原安排。预览确认后，课程在每个生效周共 4 节，正式表增加一行，revision 加一；重复确认仍返回同一正式记录 ID。

如果预览后将班级人数改为 45（原课表仍合法），修改事务使 revision 加一；旧方案确认返回 StaleContext，即使它看起来仍可行也必须重新生成。若改为 60 会使原有的 50 座教室安排非法，应直接拒绝该资料修改。此例是接口验收场景，尚不是运行结果。
