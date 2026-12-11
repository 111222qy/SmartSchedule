# C++ 开发环境

## 1. 本机已准备的环境

2026-12-11 已在 `E:\SmartScheduleTools` 准备便携 GCC 16.2.0（w64devkit 2.12.0）和 CMake 4.5.1，构建使用 MinGW Makefiles。没有安装 Visual Studio，没有修改系统 PATH，没有申请管理员权限。C 盘剩余空间不足以容纳完整 VS C++ 工作负载，因此先用同样支持 C++17/Win32/Direct2D 的便携环境验证基线。

两个工具的下载量共 126114354 字节（约 120.3 MiB）。本次实测：编译器目录 762570034 字节（约 727.2 MiB），CMake 目录 149795868 字节（约 142.9 MiB）；包含下载缓存与 SQLite 临时解压的工具目录 1052520518 字节（约 1003.8 MiB），此数不含之后创建的 baseline-check 源码包复现目录。

## 2. 其他电脑准备方法

从以下原始发布地址下载，核对 SHA-256 后解压到自己选择的工具目录（默认 E 盘）。w64devkit 官方发布物是自解压归档，使用其正常解压界面；CMake 为 ZIP。工具准备是开发人员步骤，不属于最终用户的运行要求。

| 工具 | 发布文件 | SHA-256 |
|---|---|---|
| w64devkit 2.12.0 | [官方归档](https://github.com/skeeto/w64devkit/releases/download/v2.12.0/w64devkit-x64-2.12.0.7z.exe) | `1d4842404cc394b15e49978707e8995c8ba29da366bcd2c34561381ddd556d5e` |
| CMake 4.5.1 | [官方 ZIP](https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-windows-x86_64.zip) | `bfe6eadb245dc8213e0d3feea316b520cb2aae92f5667ffd76059ba6b05c430c` |

目录应为：

```text
E:/SmartScheduleTools/
  w64devkit/bin/g++.exe
  w64devkit/bin/gcc.exe
  w64devkit/bin/mingw32-make.exe
  cmake-4.5.1-windows-x86_64/bin/cmake.exe
```

基线交付使用只读工具检查脚本，不包含自动下载并执行安装程序的脚本。检查与构建：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/check_cpp_tools.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build_cpp.ps1
```

路径不同则两个脚本都加 `-ToolsRoot '你的工具目录'`。构建脚本只在自身进程临时设置 PATH，结束后恢复。

## 3. Visual Studio 路径

CMake 同时提供 MSVC 编译选项、UTF-8 和静态运行库配置。未来若安装 VS Build Tools，需要 C++ 桌面开发工具集、Windows SDK 和 CMake，先确认下载与磁盘用途；已安装后可用其开发终端执行：

```powershell
cmake -S . -B build/msvc -G "Visual Studio 17 2022" -A x64
cmake --build build/msvc --config Debug
ctest --test-dir build/msvc -C Debug --output-on-failure
```

生成器名称按实际版本调整。本轮没有安装或实测 MSVC，不把兼容配置描述为该工具链已验证。
