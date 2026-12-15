# 车辆技能图标 · 方案 B

512 × 512 透明图标，车型色切角底牌配暖白技能剪影。[整套预览](Images/VehicleSkillIcons_B.png) · [小尺寸预览](Images/VehicleSkillIcons_B_HUD.png) · [PNG 源图](../../SourceArt/SkillIcons/Competition) · [制图提示词](../../SourceArt/SkillIcons/Competition/Prompts.json)

## 车型与资产

纹理目录：`/Game/UI/UI_Textures/SkillIcons`。

| 车型 | 展示 | 纹理 | 底牌色 |
|---|---|---|---|
| Car01 | 车号占位 | `T_Skill_Car01_Placeholder` | `#C53D8F` |
| Car02 | 车号占位 | `T_Skill_Car02_Placeholder` | `#19795B` |
| Car03 | 战斗陀螺 | `T_Skill_BattleTop` | `#F2B411` |
| Car04 | 蛮牛冲撞 | `T_Skill_BullCharge` | `#14ADA9` |
| Car05 | 龙卷风 | `T_Skill_Tornado` | `#1686AE` |
| Car06 | 警笛追捕 | `T_Skill_PolicePursuit` | `#465C6F` |
| Car07 | 侧向换线 | `T_Skill_SideShift` | `#DA581C` |
| Car08 | 烟幕 | `T_Skill_SmokeScreen` | `#355FA4` |
| Car09 | 消防水炮 | `T_Skill_WaterCannon` | `#C63849` |
| Car10 | 钩锁甩投 | `T_Skill_HookThrow` | `#727D84` |
| Car11 | 滑油 | `T_Skill_SlipperyTrail` | `#6C9437` |
| Car12 | 蝙蝠飞镖 | `T_Skill_Batarang` | `#32373C` |
| 共用 | 通用加速 | `T_Skill_MovementBoost` | `#3B6483` |
| 共用 | 冲击免疫 | `T_Skill_ImpactImmunity` | `#6D598C` |

<a id="skill-icon-catalog-20261129"></a>

## 配置与预载

车型图标配置入口：`/Game/Data/Gameflow/DA_VehicleCatalog_Default → Vehicles → 对应车型 → Skill Icon`。对应 `FHALVehicleCatalogEntry.SkillIcon`，允许留空，仅决定展示，不决定实际授予的技能。`Icon` 仍用于车辆缩略图。[车辆目录说明](../Networking/RoomView_Vehicle_Skill_Card_CN.md)

<a id="skill-icon-preload-20261129"></a>

比赛预载自动收集本局参赛车型的 SkillIcon，去重并跳过空引用，沿用现有异步加载和资源持有／释放。新增车型时配置目录引用即可。

<a id="skill-icon-display-diagnosis-20261129"></a>

HUD 从当前 View 的车型 ID 和 LoadedCatalog 获取图标。更换技能图时保留纹理透明边距；图标层与禁用遮罩保持一致尺寸。不可发动时通过 `IMG_DisabledMask` 压暗，图标本身保持不透明。

<a id="skill-input-key-text-20261210"></a>

## 技能按键文字

车辆主技能使用 `IMC_Vehicle → IA_PrimarySkill`。键鼠按鼠标右键施放，比赛和练习状态栏的 `WBP_GF_SkillIcon → TXT_InputKey` 显示 `RMB`。练习房操作指南从当前输入映射读取按键，显示「右クリック」。两种手柄驾驶方式都用 `LT` 施放。

`WBP_GF_SkillIcon` 继承 `UHALSkillIconWidget`。`Keyboard Input Text`、`Gamepad Input Text` 可在 Class Defaults 或控件实例中配置。`Preview Input Device` 用于 Designer 预览。

文字由所属本地玩家的 `HALInputHintSubsystem` 设备变化事件更新，创建或重建时同步当前状态，隐藏期间仍更新，销毁时解除订阅。无需 Text 属性绑定、Select 接线、Tick 或定时刷新；未取得本地输入状态时回退键鼠文字。`TXT_InputKey` 的字体、字号、尺寸、边距、颜色及父级布局参数保留原值，技能纹理、能量和就绪表现仍由原蓝图管理，代码只更新文字内容。

<a id="skill-charge-count-20261215"></a>

## Car 07 技能次数

比赛和练习的 SkillIcon 在驾驶 Car 07 且显示技能能量时显示次数。次数按已确认能量可支付的完整次数计算，当前每 50 点为一次，满能量显示 `×2`。其他车型和观战状态折叠次数区。

底板和文字颜色随当前是否允许发动切换。若仍存有能量但暂时不能换线，数字继续显示剩余次数，底板和文字使用不可发动色。四项色值在 `WBP_GF_SkillIcon` 的 Class Defaults 中调整。

| 状态 | 底板 | 文字 |
| --- | --- | --- |
| 可发动 | `#FFF5E3` | `#30243F` |
| 不可发动 | `#50465F` | `#A89BB9` |

<a id="2026-12-07技能可发动时的同步闪动"></a>
<a id="2026-12-07沿就绪外框绘制同色尖刺"></a>
<a id="2026-12-08圆滑尖刺与顺时针沿框移动"></a>

## 就绪表现与接口

`UHALSkillReadyPulseExtension` 为现有控件提供同步的外框脉冲、能量条提亮及程序尖刺。就绪条件是 `bEnergyVisible && View.bCanActivate`，不要求满能。尖刺谷部圆滑、长短稳定随机，顺时针匀速沿框移动，中心透明并固定避让底部按键。不可发动、复位或销毁时清除就绪表现，实际能量比例保持不变。

外框沿用 `T_SkillIcon_Outline`，尖刺继承其笔画原色和 Tint；能量材质提供 `FlashAmount`。由同一驱动管理轮廓透明度和能量闪动，蓝图中避免重复写入这些属性。

接口职责：`ConfigureReadyPulse` 绑定外框和能量 Image；`SetReady` 提交就绪状态；`SetReadySpikesPaintWidget` 指定绘制宿主；SkillIcon 的 `OnPaint` 调用 `DrawReadySpikes`；`ResetReadyPulse` 强制清除。重复提交同一状态不会重播或重新抽取随机长度。

## 调参

入口：`WBP_GF_LocalPlayerStatus → ReadyPulseSettings`。以下为 C++ 默认值，蓝图已保存的自定义值优先。

| 字段 | 默认值 | 调整作用 |
|---|---|---|
| `PeriodSeconds` / `UpdateIntervalSeconds` | 0.8 / 0.033 秒 | 脉冲周期／刷新间隔 |
| `OutlineMinOpacity` / `OutlineMaxOpacity` | 0.35 / 1 | 外框亮暗范围 |
| `EnergyFlashStrength` | 0.3 | 能量条提亮强度 |
| `Spikes.bEnabled` / `Count` | true / 24 | 尖刺开关／数量（8～64） |
| `Spikes.MinLength` / `MaxLength` | 4 / 12 | 随机峰值长度 |
| `Spikes.BaseWidth` | 9 | 峰顶圆滑宽度 |
| `Spikes.ValleyRoundness` | 0.65 | 谷底平缓程度（0.1～0.9） |
| `Spikes.PulsesPerLap` | 1 | 每圈经过几次脉冲（1～16） |
| `Spikes.MaxOpacity` / `PulseExponent` | 0.9 / 3 | 透明度／闪光向峰值集中的程度 |

每圈秒数 = `PeriodSeconds × Spikes.PulsesPerLap`。例如 0.8 秒脉冲配 4，则每 3.2 秒转一圈，亮暗周期仍为 0.8 秒。

长度以缩放前的本地 UI 单位计。修改实际布局尺寸时，按同一倍率调整 MinLength、MaxLength 和 BaseWidth。更换外框形状时，更新 `Spikes.ContourUV` 的五个顺时针顶点（左上起），并保证顶边中点位于实色笔画上；祖先裁剪应给外围尖刺留出空间。
