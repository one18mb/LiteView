#pragma once

class D3DRenderer;

// 离屏帧时间基准，仅由 LITEVIEW_BENCH 环境变量开启（测试用）。
// 返回 true 表示基准已完成且要求直接退出。
bool RunBench(D3DRenderer& renderer, int imageW, int imageH);
