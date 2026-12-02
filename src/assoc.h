#pragma once

// 文件关联登记（全部写在 HKCU，不需要管理员权限，适合绿色版）
// 只登记“本程序能打开这些格式”，不抢默认；设为默认仍需用户在系统界面点一次。

bool AssocIsRegistered();      // 当前用户下是否已登记，且登记路径与当前 exe 一致
bool AssocRegister();          // 幂等写入 ProgID / Capabilities / OpenWithProgids
bool AssocUnregister();        // 清理本程序写入的全部关联键
bool AssocOpenDefaultAppsUI(); // 打开系统的“默认应用”设置页
