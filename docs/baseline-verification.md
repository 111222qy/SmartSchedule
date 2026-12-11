# 组长 C++ 基线交付与验证

日期：2026-12-11。用户明确选择本轮范围为组长的设计、环境、公共模型、接口与可运行基线；A/B 继续完成业务、数据库仓储、智能体和系统测试。

## 1. 已交付的基础

- `domain/model.h/.cpp`：私有字段领域实体、日期/星期、绝对周号单双周、时段、学期允许集合和基础参数校验。
- `domain/result.h`、`domain/planning.h`：错误、验证结果、请求、候选、评分、解释、状态、回执与跨线程取消。
- `IConflictChecker` / `ConflictChecker` 声明、IScheduleAgent、IScheduleRepository、强类型 Mutation、应用服务声明；真实业务方法留给 A/B。
- `DatabaseConnection`：固定 SQLite 3.51.1 静态库、11 张 STRICT 表初始化、外键、版本/完整性检查与已有数据保护。
- BaselinePreviewService→领域 Context→只读视图适配→对象化 MainWindow/Direct2D 绘制链路。背景和网格源于 `origin/szm` 的 `6c21b7e`，没有复制其文本存档和全局编辑器。
- CMake、便携工具检查、Debug/Release 构建、桌面冒烟脚本、开发运行 ZIP、源码基线打包脚本和组员接手说明。

## 2. 环境

Windows x64，GCC 16.2.0 / w64devkit 2.12.0，CMake 4.5.1，MinGW Makefiles。开发工具及缓存约 1003.8 MiB，位于 E 盘；不修改系统 PATH、不安装 VS 或改变系统安全设置。下载来源、散列和精确占用见 [环境说明](cpp-environment.md)。

SQLite 使用随源码提供的 3.51.1，编译不联网拉依赖。Python 仅用于独立 SQL 验证和源码打包，Java 仅用于 UML，均不是运行 SmartScheduleApp 的依赖。

## 3. 实际构建与检查结果

| 检查 | 实际结果 | 证据 |
|---|---|---|
| 工具检查脚本 | 成功显示 GCC/CMake 版本 | scripts/check_cpp_tools.ps1 本机实际执行 |
| Debug 全部构建 | 成功，生成桌面程序、库和测试 | [Debug 测试原始日志](evidence/ctest-debug.log) |
| Release 全部构建 | 成功，生成可运行开发 ZIP | [Release 测试原始日志](evidence/ctest-release.log) |
| C++ 基线检查 | 两种构建均 9/9 通过 | 上述日志 baseline_tests 输出 |
| 旧 C 回归 | 两种构建均通过 | 上述日志 legacy_c_tests；Release 显式保留 assert |
| 桌面 Debug 启动 | schemaVersion=1、实际完成绘制、背景加载、载入 4 条示例安排、周切换/滚动消息路径检查通过 | [Debug JSON](evidence/desktop-debug.json) |
| 桌面 Release 启动 | 同上，PATH 只包含 Windows 系统目录 | [Release JSON](evidence/desktop-release.json) |
| 二进制依赖检查 | 仅 Windows 系统 DLL，无外部 SQLite/MinGW/libstdc++ DLL | [导入表](evidence/runtime-dependencies.txt) |
| SQLite 草案验证 | 先前已完成 14/14 | [SQL 草案结果](design-schema-results.txt) |
| 源码包独立复现 | 解压到 E 盘全新含空格目录后完整构建、2/2 CTest、打包和桌面启动均通过 | [复现日志](evidence/ctest-source-package.log)、[启动 JSON](evidence/desktop-source-package.json) |
| 运行 ZIP 解压启动 | 解压后在仅系统 PATH 下通过桌面检查 | [包启动 JSON](evidence/desktop-runtime-package.json) |

9 个 C++ 检查覆盖：日期/学期边界；周次/节次相交；实体校验和数据所有权；Context 到周视图；线程取消和公共契约；真实 SQLite 初始化/重开；未知库保留；失败事务回滚；缺失 schema 拒绝。

桌面冒烟运行真实 GUI 可执行文件并创建/关闭窗口、初始化 COM/Direct2D、加载背景，再通过应用内的 Win32 消息处理路径检查上一周/下一周/本周和滚动。没有使用外部鼠标输入或人工观察来验证可用性。当前工具集合没有 Computer Use 所需 node_repl，故未进行该技能的窗口截图与人工式点击检查，不能声称已完成该项。

Release 首次全量构建时 GCC 16.2.0 对未修改的上游 SQLite `sqlite3ColumnSetColl` 内联代码给出一条 `-Wstringop-overread` 警告，构建未失败；本项目业务源码未产生该警告。此处保留事实，不据此宣称上游问题已定位或修复。

## 4. 复现命令

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/check_cpp_tools.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1 -Configuration Release -Package
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test_desktop_baseline.ps1
py -3 scripts/verify_design_schema.py
py -3 scripts/package_baseline.py
```

默认工具位置和非默认路径方法见环境说明。可执行开发 ZIP 位于 `dist/SmartSchedule-baseline-0.1.0-win64.zip`；源码 ZIP 位于 `dist/SmartSchedule-baseline-source.zip`，附散列和逐文件清单。打包脚本排除 Git、工具、用户数据库和构建目录，读回归档验证 CRC 与文件 SHA-256。

## 5. 工作边界

上述基线开发/验证阶段没有提交或推送，起点为本地 main 47739d8。随后用户明确授权“进行推送”，本次发布将设计、公共代码、依赖源码与验证材料统一提交到 main，并先保留远程 main 已有更新。组员以包含本文件的基线提交为共同起点；具体提交号由实际发布结果给出，不在提交内部硬编码自身散列。没有代替用户向组员发送消息。

尚待 A/B：完整跨对象冲突规则、资料 CRUD、SQLite 仓储事务/版本/幂等、JSON 序列化、业务服务、管理与编辑 UI、CSV 导出、智能体搜索/评分/解释、真实预览确认闭环和完整测试。最终 Windows 安装包及干净机器安装验收也在后续里程碑内，本次 ZIP 不能代替最终交付安装包。
