# LiteView — 极简 Windows 看图器

只用 Win32 API，单文件绿色 exe，目标是「JPEGView 级别的启动速度和内存占用 + 图形化设置 + 窗口置顶」。

## 当前状态

开发环境已在云主机就绪，并跑通一个可运行的最小原型（约 360 KB 单文件 exe）：
WIC 解码 + GDI 渲染 + 窗口置顶 + 拖拽打开 + 全屏。

## 开发环境

| 组件 | 版本 | 用途 |
|------|------|------|
| Ubuntu | 22.04.5 LTS (2C / 3.9G) | 编译机 |
| mingw-w64 GCC | 10.3.0 (x86_64-w64-mingw32) | 交叉编译出 Windows x64 程序 |
| CMake | 3.22.1 | 构建 |
| Ninja | 1.10.1 | 构建后端 |
| Wine | 6.0.3 + Xvfb | 在云端直接运行 exe、截图验证 |

Windows SDK 头/库（wincodec.h、gdiplus.h、d2d1.h、libwindowscodecs.a 等）随 mingw-w64 提供，无需装 Visual Studio。

## 构建

```bash
./build.sh
# 产物：build/LiteView.exe
```

## 运行

```
LiteView.exe <图片路径>
```

快捷键：`T` 切换窗口置顶 · `F` 全屏 · `ESC` 退出 · 支持把文件拖进窗口打开。

## 云端自测

```bash
./test_wine.sh          # 跑解码自检 + 启动 GUI 截图
```

自检工具是 `build/LiteViewSelfTest.exe`，会打印每个格式的解码结果，便于回归。

## 已知限制

1. **WebP / HEIC / AVIF 依赖系统编码扩展**：WIC 是系统级解码框架，Win10/11 需装商店的「WebP 图像扩展」「HEIF 图像扩展」（Win11 通常预装）。Wine 的内置 WIC 没有 WebP 解码器，所以云端自测这一项会失败，不代表真机失败。
2. 渲染暂无 Alpha 混合，PNG 透明区域目前铺底色；下一步接 `AlphaBlend` 或 Direct2D。
3. 目前只有单图查看，翻页、缩放、缩略图、设置面板尚未实现。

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
├── CMakeLists.txt
├── cmake/mingw-w64-toolchain.cmake   # 交叉编译工具链定义
├── res/LiteView.rc                   # 图标 / 版本信息 / 清单
├── res/LiteView.manifest
├── res/app.ico
├── src/main.cpp                      # 窗口、渲染、置顶、快捷键
├── src/image_loader.cpp|.h           # WIC 解码 -> DIB Section
├── src/selftest.cpp                  # 命令行解码自检
├── build.sh
├── test_wine.sh
└── LICENSE                           # MIT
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

## 许可证

本项目采用 [MIT 许可证](LICENSE) 发布。

Copyright (c) 2026 one18mb

