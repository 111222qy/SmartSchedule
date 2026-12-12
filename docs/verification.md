# 设计验证记录

最新业务实现与安装包验收见 [集成验收](integration-verification.md)；本文保留 M0 草案阶段的原始结论。

日期：2026-12-11。本文记录 M0 设计与 SQLite 草案的检查。随后完成的 M1 C++ 公共基线与真实运行证据另见 [基线验证](baseline-verification.md)，不将其与完整系统实现混淆。

## 1. 数据库草案实际验证

环境：Python 3.11.1，SQLite 3.39.4。执行：

```powershell
py -3 scripts/verify_design_schema.py --report docs/design-schema-results.txt
```

结果：14 项检查全部通过。完整原始输出见 [design-schema-results.txt](design-schema-results.txt)。检查覆盖：

- 11 张表创建、schema version、完整性与外键一致性。
- 真实临时文件数据库关闭并重新打开后的中文资料与安排持久化。
- 孤立引用拒绝、正式引用删除保护、编号唯一、同名不同编号课程并存。
- 整数类型、必填、静态数值边界、课时整除、时间区间边界。
- 学期单例、允许时段键、不可用时间级联删除。
- 候选快照不受当前资料删除影响、方案明细级联与唯一性。
- Applied 状态必须具备完整结果、执行时间和正确的非空执行版本。
- 中途约束失败后的事务回滚，重复初始化失败后原数据保留。

该脚本直接验证 SQL 行为，测试中的事务、fixture JSON 和 revision 更新是草案验证代码。它没有实现应用仓储，也没有证明跨表冲突、智能体正确性、自动 revision 更新或重复确认幂等。对应 C++ 集成测试列在架构和智能体设计中。

## 2. UML 渲染与查看

三份 puml 均以 PlantUML 1.2025.0、Java 17 成功生成 SVG；同时生成 PNG 并逐张查看，中文正常，无语法错误图，类关联和顺序分支可见。类图与顺序图较大，报告排版可按领域与用例分拆；SVG 可缩放查看。

渲染工具来源：[Maven Central PlantUML 1.2025.0](https://repo.maven.apache.org/maven2/net/sourceforge/plantuml/plantuml/1.2025.0/plantuml-1.2025.0.jar)。本次工具 SHA-256：

```text
f37f171fe61ba4522ea469ec5732b8b64defd6b2bf548b75bb94881b5001c1da
```

工具缓存于忽略目录 `tmp/design-tools/`，PNG 检查副本位于 `tmp/design-preview/`；正式设计保留可编辑 puml 和生成的 SVG。使用 Java 内置的 Smetana 布局，不要求另装 Graphviz，不向在线渲染服务上传源文件。

复现命令（从仓库根目录，先准备相同 jar）：

```powershell
java '-Djava.awt.headless=true' -jar tmp/design-tools/plantuml-1.2025.0.jar -charset UTF-8 -tsvg -failfast2 docs/uml
```

## 3. 一致性检查

- 文档统一使用单学期、多班级、单教师/单班级授课任务、固定连续节数和课程周次。
- SQL 与接口统一区分生成结果、终止原因和持久化生命周期。
- 接口与顺序图均要求事务内版本检查、领域验证、原子写入和幂等确认。
- 新文档相对链接与 SVG XML 可解析性已检查；Git whitespace 检查通过。
- 当前 Git 引用经重新 fetch 核实，本地业务源码没有因本设计任务被替换或合并。

## 4. 未验证的实现项

M0 检查时尚未配置 C++ 工具链；之后已用便携 GCC/CMake 实际构建并运行 M1 基线，详情见上面的独立记录。完整智能体、业务 UI、真实仓储和最终安装包仍未实现/验证，后续必须按 M2—M5 获取真实结果。
