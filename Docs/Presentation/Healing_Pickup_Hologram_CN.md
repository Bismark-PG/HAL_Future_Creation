# 回血道具全息投影

回血道具以白色圆框、绿色医疗十字、透明扫描线及向下收束的投射光束表示。地面为分段圆环，带旋转高光；小十字持续上升。保持未来体育赛事的明亮风格，并让车体、球与场地边界可见。

拾取后的权威恢复与道具状态沿用原有规则。表现收到拾取状态后，十字消散、粒子上升、地面脉冲扩散；动画结束后隐藏。预告仍沿用闪烁，重新显示会取消未结束的消散效果。表现不新增 Tick、碰撞或网络复制。

`UHALPickupProjectionSettings` 的 `HealPanelMaterial`、`HealGroundMaterial` 分别指定回血专用投影与地面材质；未配置或无法加载时回退至共用材质。其他道具继续使用共用外观。`HealLift` 默认 230 cm；尺寸与地面半径沿用 `IconSize`、`GroundRadius`，不受拥有者缩放影响。

专用材质为 `M_PickupHealing_Panel` 和 `M_PickupHealing_Ground`。颜色沿用 `FrameColor`、`HealColor`；材质实例可调整 `Glow`、`Opacity`。扫描、悬浮、流光与小十字使用材质时间；拾取由组件传入 `BurstStart`、`BurstSeconds`。正式资产生成入口为 `Tools/PickupProjection/CreateHealingPickupMaterials.py`，仅处理这两份材质。

两份正式材质已生成并保存，生成入口显式启用 Static Mesh 用途，覆盖投影与地面所用的本地顶点工厂。场地预览已恢复绿色十字、白色圆框与扫描线，显示、隐藏和拾取消散已在场景验证。C++ Editor 编译与状态自动化已通过；车辆接触拾取、回血数值和联机表现仍待团队复测。

已知限制：四种道具的渲染自动化当前未通过，强制重编译后会出现默认棋盘回退；该测试结果不代表验证通过。修复测试夹具前，不将其作为外观验收依据。

## 独立外观资产

原本 BP_Pickup_Healing 与供给台预告默认使用共用旧外观。新版规划另存为 BP_Pickup_Healing_Hologram，继承原道具，只在 PickupProjection 组件启用 Use Healing Hologram；拾取、回血、碰撞与复制规则全部沿用原道具。组件默认关闭此选项，其他道具不受影响。

正式创建入口为 Tools/PickupProjection/CreateHealingHologramVariant.py。已存在的新版资产不会被脚本覆盖；两份专用材质继续保留。当前代码已准备，等待 Editor 编译后生成并验证蓝图；上文外观测试属于分离前版本。
