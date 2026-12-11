# 快照序列化契约 v1

本文件规定 A 实现候选持久化时的 JSON 形状；当前基线没有实现 JSON 序列化或仓储 CRUD。所有数值 ID、revision、惩罚、计数按有符号 64 位整数读取，不能先转换为浮点数。文本 UTF-8，所有必需字段不可省略，未知契约版本拒绝执行。

## 1. 通用映射

字段名采用公共头文件的 camelCase。实体序列化为平面对象 `{id, ...data字段}`，不包一层 data；按 ID 升序保存实体数组。集合按升序，正式安排按 ID，候选按 entryIndex，目标课程去重后按 ID 排序。排序只定义稳定存储格式，不改变智能体优先级策略。

- RoomType：General→`general`，Lab→`lab`，Sports→`sports`。
- WeekRule：Every→`every`，Odd→`odd`，Even→`even`。
- WeekPattern：`{weekFrom, weekTo, rule}`；TimeSlot：`{weekday, startPeriod, duration}`。
- LocalDate：`YYYY-MM-DD` 字符串；SemesterSettings：`{startDate,totalWeeks,periodsPerDay,allowedSlots:[{weekday,period}]}`。
- Unavailability：`{slot, weeks}`，不额外携带数据库的不可用时间行 ID。
- 正式安排：`{id,courseId,classroomId,slot}`；候选安排：`{entryIndex,courseId,classroomId,slot}`。

所有对象通过领域构造函数恢复，再做完整 Context/Plan 校验。不能因为 JSON 可解析就跳过资源引用、业务规则和版本检查。

## 2. context_json

根对象包含 `contractVersion:1`、`revision`、`semester`、`teachers`、`groups`、`classrooms`、`courses`、`currentEntries`。semester 在首次配置前可以为 null；可生成候选的快照必须已经配置。

教师：id/code/name/unavailability；班级：id/code/name/studentCount；教室：id/code/name/capacity/roomType/unavailability；课程：id/code/name/teacherId/groupId/weeklyPeriods/sessionPeriods/requiredRoomType/weeks。

context_json 的 revision 必须等于 schedule_plans.base_revision。所有安排的周次只从课程 weeks 获取，不另外存储重复周次。

## 3. request_json

根对象包含 `contractVersion:1`、`targetCourseIds`、`preferences`、`budget`。preferences 字段为 latePeriods/dailyLoad/consecutiveTeaching/groupGaps/spareCapacity；budget 为 maxNodes/maxElapsedMs，测试关闭墙钟截止时后者为 null。

目标列表、参数边界和默认值以 `domain/planning.h` 和智能体设计为准。

## 4. result_json

根对象包含 `contractVersion:1`、`resultStatus`、`terminationReason`、`statistics`、`score`、`unscheduled`、`explanation`、`entries` 和 `receipt`。

- resultStatus 使用 SQL 的 complete/partial/infeasible/budget_exceeded/cancelled/invalid_input。
- terminationReason 使用 exhausted/node_limit/time_limit/user_cancelled/precheck。
- statistics 对应 SearchStatistics；score 对应 ScoreBreakdown，可为 null；每分项为 raw/weight/weighted。
- unscheduled 对应 UnscheduledItem，blockers 为 BlockingReason；explanation 对应 DecisionExplanation。
- ConstraintIssue 对应公共字段，overlap 为 TimeSlot 或 null；资源 ID 的含义由 constraintCode/type 确定。
- entries 必须与 schedule_plan_entries 按 entryIndex 一一对应。
- receipt 在执行前为 null；执行成功后为 `{planId,insertedEntryIds,appliedRevision,appliedAt,alreadyApplied:false}`。重复确认时只改变返回对象 alreadyApplied，不重写原执行事实。

SQL 中 penalty、统计列、结果状态等冗余查询字段必须与 JSON 一致。恢复不一致的候选返回 StorageError；确认不能自动修正后执行。创建/确认方案的 JSON 与明细、状态和正式记录写入均按同一事务提交。
