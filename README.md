# LiteView — 极简 Windows 看图器

只用 Win32 API，单文件绿色 exe。目标：JPEGView 级别的启动速度与内存占用，外加窗口置顶与零依赖分发；图形化设置仍在规划中。

## 当前状态（1.4.1）

约 339 KB 单文件 exe（346,624 字节），Win32 + WIC + Direct3D 11，静态链接 CRT，不依赖任何第三方 DLL。已实现：

- WIC 解码：JPG / PNG / BMP / GIF / TIFF / ICO / WDP / JXR（WebP、HEIC、AVIF、JXL 需系统已装对应扩展）
- EXIF 方向自动校正
- 缩放：滚轮自由缩放（光标锚点）、Shift + 滚轮档位缩放、适应窗口 / 原始大小
- 旋转：`↑` 顺时针 90°、`↓` 逆时针 90°，仅当前显示，切图复位，不写回文件
- GPU 渲染：D3D11 + DWM 合成（blt 交换链，不进入独立扫描）；双三次 shader + CPU mip 链；右键「锐化」切到全倍率点采样
- 深色纯黑标题栏，与空白背景一致；16–256 多尺寸应用图标
- 100% 显示直接取原像素；缩放由 CPU 选定 mip 层并传入层尺寸，shader 用 `Load` 抽头，不再逐像素求导
- 不透明图关闭 Alpha 混合，铺满客户区时跳过清屏
- 纹理尺寸按设备特性级别检查（FL11 单边 16384，FL10 8192），超出时提示并拒绝打开
- 透明通道正确混合，不再出现黑块
- 浏览：同目录上一张 / 下一张（自然排序），拖入文件或文件夹打开
- 视图：全屏、窗口置顶、左键拖动平移、深色背景
- 图片信息对话框（路径 / 尺寸 / 格式 / 文件大小）
- 文件关联登记与一键还原（仅写 HKCU，无需管理员权限）

## 构建依赖

| 组件 | 要求 | 用途 |
|------|------|------|
| WSL2 | 可选，仅用于 Linux 侧编译 | 交叉编译宿主 |
| mingw-w64 GCC | 支持 C++17（`x86_64-w64-mingw32`） | 交叉编译 Windows x64 程序 |
| Direct3D 11 | Win10/11 自带 | GPU 渲染（D3D11 + DXGI flip-model） |
| Windows PowerShell | 5.1+（Win10/11 自带） | 原生运行、截图、性能测试 |

构建直接在 WSL 里调用 mingw，不依赖 CMake、Ninja 或 Wine。Windows SDK 头/库（wincodec.h、d3d11.h、libwindowscodecs.a 等）随 mingw-w64 提供，无需装 Visual Studio。

Shader 以预编译字节码形式放在 `src/shaders_generated.h`，运行时不需要 `d3dcompiler_47.dll`。修改 `src/shaders.hlsl` 后，用 `tools/gen_shaders.cpp` 重新生成（需要 Windows interop），命令见文件头注释。

已在 WSL2（Ubuntu 26.04，mingw-w64 GCC 13）验证。测试通过 WSL interop 调用 Windows 原生 exe，用的是宿主真实的 WIC 编解码器与 GPU。

新实例先跑 `./setup_env.sh` 安装 mingw-w64；`./test.sh` 需要 `powershell.exe` 可达（WSL interop 默认开启）。

## 构建

```bash
./build.sh          # 产物：build/LiteView.exe、build/LiteViewSelfTest.exe
./build.sh clean    # 清理 build/
```

## 运行

```
LiteView.exe [图片路径]
```

不带参数时打开一个最小尺寸的空窗口，可把图片或文件夹拖进去；打开文件夹时取其中第一张图。

从 WSL 目录直接双击 `build/LiteView.exe`（即 `\\wsl.localhost\...`）时，Windows 会把它当网络位置，弹出「打开文件 - 安全警告：无法验证此文件的发布者」。这是位置标记，不是程序被拦截，签名也无法免除该提示。用本地副本启动即可避开：

```bash
./run.sh [图片路径]      # 复制到 %LOCALAPPDATA%\LiteView 后启动
```

首次执行后也可以直接双击 `%LOCALAPPDATA%\LiteView\LiteView.exe`，不会再有该提示；重新构建后先跑一次 `./run.sh` 刷新本地副本。

| 输入 | 行为 |
|---|---|
| 滚轮 | 以光标为锚点缩放，每格 1.25×，范围 10%~25600% |
| Shift + 滚轮 | 按 12.5 / 25 / 50 / 100 / 200 / 300 / 400 / 800 / 1600 / 3200 / 6400 / 12800 / 25600% 档位缩放 |
| 左键拖动 | 平移图像（图像超出窗口时） |
| ← / → | 同目录上一张 / 下一张 |
| ↑ / ↓ | 顺时针 / 逆时针旋转 90°（仅显示，切图复位） |
| 空格 | 按当前图重算窗口尺寸并适应窗口（同右键「默认大小」） |
| F11 | 全屏 / 退出全屏 |
| F12 | 窗口置顶开关 |
| ESC | 退出全屏；非全屏时关闭程序 |
| 右键 | 菜单：置顶(F12) / 全屏(F11) / 锐化 / 上一张(←) / 下一张(→) / 顺时转(↑) / 逆时转(↓) / 适应窗口 / 原始大小 / 默认大小(空格) / 图片信息 / 设为默认看图程序 |
| 拖入文件或文件夹 | 打开并重算窗口；文件夹取其中第一张 |

缩放上限 256 倍（1×1 图在最小窗口里刚好铺满）。默认由 GPU 在 mip 上做双三次采样；右键勾选「锐化」后，所有倍率改为点采样。

## 原生测试（WSL → Windows）

```bash
./test.sh                    # 壁纸 + 临时 PNG：解码自检 + 启动 GUI
./test.sh path/to/a.webp     # 指定图片
./test.sh --no-gui           # 只跑命令行解码自检
```

`test.sh` 只是入口，逻辑在 `tools/test.ps1`：先把 exe 复制到 Windows 临时目录（避免 9p 影响计时），用 `LiteViewSelfTest.exe` 逐张解码，再原生启动 GUI，记录启动耗时与工作集，用 `PrintWindow` 截图（不受其他窗口遮挡），最后输出：

- `build/test/window.png` — 窗口截图
- `build/test/report.json` — 每张图的解码结果、启动毫秒数、内存占用

自检输出形如 `decode <路径>: OK/FAILED  <宽>x<高>  alpha=<0|1>`。

调试时可用 `LITEVIEW_FORCE_WARP=1` 强制 WARP，验证软件设备路径。

帧时间基准（Windows 侧环境变量）：`LITEVIEW_BENCH=1` 启动后会在隐藏窗口下离屏测 1080p / 4K × 平滑 / 锐化，结果写入 `%TEMP%\liteview_bench.json`；`LITEVIEW_BENCH_OUT` 可指定输出路径，`LITEVIEW_BENCH_EXIT=1` 跑完直接退出。

## 性能（本机实测）

环境：Windows 10 + AMD Radeon R7 集显，1920×1200 桌面。

| 场景 | 结果 |
|---|---|
| 进程内首帧（含解码、上传、首帧渲染，1920×1200 JPEG） | 约 280 ms |
| `./test.sh` 测得的启动时间 | 约 0.8 s（含进程创建与杀软扫描） |
| 工作集 | 首图约 36–40 MB；24MP 图约 58 MB |
| 与 1.2.0 CPU Lanczos 同图对比 | PSNR 56.4 dB，平均误差 0.15/255 |

单帧 GPU 绘制（离屏，不含 Present；平滑 / 锐化）：

| 图像 | 1080p 窗口 | 4K 窗口 |
|---|---|---|
| 2MP（1600×1200） | 1.1 / 0.5 ms | 4.6 / 1.1 ms |
| 24MP（6000×4000） | 1.5 / 3.0 ms | 6.0 / 5.3 ms |

集显频率波动时，24MP 的 1080p 两项约有 ±20% 的浮动，其余组合较稳定。

24MP 在 1080p 下锐化反而更慢：点采样始终读 level 0 的 24MP 纹理，缓存局部性比平滑路径按 mip 取样差；4K 时两者都落在 level 0，锐化只剩单次采样，反而更快。

## 已知限制

1. **WebP / HEIC / AVIF / JXL 依赖系统编码扩展**：WIC 是系统级解码框架，Win10/11 需装商店的「WebP 图像扩展」「HEIF 图像扩展」（Win11 通常预装）。这些格式不进文件关联登记，避免设成默认却打不开。测试用的是宿主 Windows 的 WIC，没装扩展时对应格式的解码自检会失败。
2. 仅支持 Windows 10/11：交换链使用 `FLIP_DISCARD`，Win8.1 及更早系统无法初始化。
3. 动图（GIF / APNG / WebP）只显示首帧。
4. 单张图解码上限为 32767 边长 / 2.68 亿像素；上传还受显卡纹理上限约束（FL11 单边 16384、FL10 8192），超出会提示并拒绝打开。
5. 除纹理尺寸超限外，打开失败不弹提示：启动时失败留空窗口，切图或拖入失败停留在原图。
6. 尚无缩略图条、设置面板、配置持久化与像素网格。
7. 未做数字签名，首次运行可能触发 SmartScreen 提示。
8. GPU 不可用时自动尝试 WARP（同一套渲染代码），再失败则报错退出。

## 杀软误报处理

自编译的小体积 PE 很容易被启发式引擎命中，本项目已补全以下元数据：

- `VERSIONINFO` 版本资源（公司、产品、版本、版权）
- 应用清单（`asInvoker`、DPI 感知、Win7~Win11 兼容声明）
- 多尺寸应用图标（16/32/48/64/128/256）
- 链接标志 `--nxcompat --dynamicbase --high-entropy-va`（DEP / ASLR / 高熵地址随机化）

仍然缺少的是**数字签名**。没有签名 + 云端零信誉时，部分引擎仍会提示"未知程序"。

处置顺序：本地加入信任区 → 通过杀软弹窗的"误报反馈"提交样本 → 正式分发前用 OV/EV 证书签名。

## 目录

```
LiteView/
├── res/LiteView.rc                   # 图标 / 版本信息 / 清单
├── res/LiteView.manifest
├── res/app.ico
├── res/icon.png
├── src/main.cpp                      # 窗口、输入、快捷键、右键菜单
├── src/render_d3d.cpp|.h             # D3D11 设备、交换链、纹理、shader
├── src/resample.cpp|.h               # MipChain（CPU 盒式降采样）
├── src/shaders.hlsl                  # GPU shader 源
├── src/shaders_generated.h           # 预编译 shader 字节码（勿手改）
├── src/assoc.cpp|.h                  # 文件关联登记与还原
├── src/image_loader.cpp|.h           # WIC 解码 -> DIB Section
├── src/selftest.cpp                  # 命令行解码自检
├── tools/gen_shaders.cpp             # 从 HLSL 生成字节码头
├── tools/test.ps1                    # 原生测试：解码、启动计时、截图、报告
├── build.sh                          # mingw 直编，无 CMake / Ninja
├── test.sh                           # WSL 入口，拉起 tools/test.ps1
├── run.sh                            # 复制到 Windows 本地目录后启动，避开网络位置警告
├── setup_env.sh                      # 安装 mingw-w64
├── SPEC-frontend.md                  # 行为规范
├── LICENSE                           # MIT
└── .gitignore
```

## 变更记录

### 0.2.1
- 图片信息改为普通对话框：只读多行文本框，鼠标拖选后可 Ctrl+C 复制，含“关闭”按钮
- 右键“适应窗口”只调整图像，不改变窗口大小（与空格键区分：空格同时重算窗口）
- 右键菜单第二项加入“全屏”，与 F11 一致
- 修复资源编译器代码页：rc 中的中文在 UTF-8 下正确编译（按钮/标题不再乱码）

### 0.2.2
- 图片信息窗口按内容自适应尺寸，去掉按钮与滚动条，仅保留可选中、可复制的只读文本
- 打开时不默认全选；ESC / 回车可关闭

### 0.2.3
- 信息窗口只保留 ESC 关闭；回车不再退出（防误触）

### 0.2.4
- 拖动不再整窗重绘：滚动已有像素，只补画露出的边条
- 绘制走后台缓冲，单次 BitBlt 上屏，去掉擦背景带来的闪烁
- 拖到边界（偏移被钳制）时不再产生任何重绘

### 0.2.5
- 拖动改回整窗重绘（仍有后台缓冲，无闪烁），去掉滚动条带拼贴，避免缩放采样相位错位造成的条带变形

### 1.0.0（正式版）
- 信息窗每次打开都重新子类化编辑框，二次打开 ESC 依然有效
- 解码增加尺寸上限（32767 边长 / 2.6 亿像素）与 32 位溢出保护
- 主程序不再做全图 Alpha 扫描，打开大图少一次整幅遍历
- 支持拖入文件夹：自动打开其中第一张图
- 补 WM_CAPTURECHANGED / WM_SETCURSOR，拖动被抢焦点后光标与状态不残留
- 后台缓冲按 1.25 倍迟滞分配，窗口缩放时减少重建；创建失败退回直绘
- 未处理按键交还 DefWindowProc；EXIF 支持 2/4 翻转，元数据查询加兜底路径

### 1.0.1
- 窗口先隐藏创建，图片载入并算好最终尺寸后再一次性显示，消除“最小窗→图片窗”两帧闪动

### 1.1.0
- 新增文件关联登记：右键菜单“设为默认看图程序”，写入 ProgID / Capabilities / OpenWithProgids / Applications
  ，系统“设置 → 默认应用”里才会出现 LiteView
- 登记成功后该菜单项变为“还原注册表”，点击清理本程序写入的全部关联键
- 登记范围限定 WIC 基础格式（jpg/jpeg/png/bmp/gif/tif/tiff/ico/wdp/jxr）；
  webp/heic/avif/jxl 依赖系统扩展包，避免设成默认却打不开，故不自动登记
- 全部写在 HKCU，无需管理员权限；exe 换路径后再点一次即可修复登记路径

### 1.1.1
- 首次 GitHub 发布，采用 MIT 许可证
- 统一版本号：CMake / VERSIONINFO / 应用清单均为 1.1.1
- 版本资源补上许可证与项目主页信息
- 文档与实现对齐：更正快捷键、已知限制、窗口与缩放行为描述

### 1.2.0
- 开发脚手架重做：移除 CMake / Ninja / Wine，改为 mingw 直编 + PowerShell 原生测试
- 测试在 Windows 侧原生运行，覆盖解码自检、启动耗时、工作集与窗口截图
- 缩放上限由 16 倍提升到 256 倍，Shift + 滚轮档位同步扩展到 25600%
- 新增 Lanczos3（缩小）/ Catmull-Rom（放大）重采样与 mip 链，默认平滑显示
- 右键新增「锐化」勾选项，开启后全倍率使用最近邻

### 1.4.1
- 图标去掉外侧深色大边，白色相框铺满画布，小尺寸更醒目

### 1.4.0
- 标题栏改为深色纯黑，空白背景同步为纯黑；重做 16–256 多尺寸应用图标
- 新增旋转：`↑` 顺时针 90°、`↓` 逆时针 90°，右键菜单「顺时转 / 逆时转」；仅当前显示，切图复位，不写回文件
- 右键菜单新增「默认大小(空格)」，与空格键行为一致
- 右键菜单显示快捷键

### 1.3.2
- 修复 1.3.1 全屏后滚轮缩放、拖动平移等重绘不刷新的问题：同一窗口上 flip→blt 换链后，部分驱动仍返回成功但不再上屏
- 改为始终使用 blt 交换链（DWM 合成），不再在窗口/全屏之间切换交换模型；覆盖层闪屏的修复保留
- 全屏滚轮、拖动、右键菜单、翻页、F11 / ESC 全部恢复

### 1.3.1
- 全屏改用 blt 交换链（DWM 始终合成），窗口模式仍为 flip-model；Radeon 覆盖层等第三方覆盖层不再触发独立扫描切换（该换链方式有问题，1.3.2 改为始终 blt）
- 显示模式变化、窗口重新激活时补帧

### 1.3.0
- 渲染改为 Direct3D 11 + DXGI flip-model，移除 GDI 与 CPU 重采样
- 平滑：CPU mip 链 + GPU 双三次 shader；锐化：GPU 点采样
- 100% 显示改为单次取原像素；缩放层由 CPU 选定并传入层尺寸，双三次改用 `Load` 抽头
- 不透明图关闭 Alpha 混合，铺满客户区时跳过清屏
- 上传前检查设备纹理尺寸上限（FL11 16384 / FL10 8192），超出时明确提示
- 新增离屏帧时间基准（`LITEVIEW_BENCH`），覆盖 1080p / 4K 与平滑 / 锐化
- Shader 预编译为字节码，运行时不再依赖 `d3dcompiler_47.dll`
- 设备创建与 WIC 解码并行，首帧在 `ShowWindow` 前完成
- 透明通道正确混合，不再显示为黑色
- 硬件设备创建失败时自动改用 WARP
- 上传后释放 CPU 位图与 mip；切图复用同尺寸纹理并调用 DXGI `Trim()`，连续切换稳定在约 86 MB
- 设备丢失时按当前路径重新解码并上传
- 系统要求调整为 Windows 10/11

## 许可证

本项目采用 [MIT 许可证](LICENSE) 发布。

Copyright (c) 2026 one18mb

