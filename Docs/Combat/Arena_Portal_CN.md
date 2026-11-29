# 双向传送门 · Fred 测试场

打开 `/Game/Maps/Fred_TestScene`，在大纲的 `Gimmick/Portals` 下可以找到 `Portal_A` 和 `Portal_B`。从任意一面驶入，车辆从另一扇门的对应一面驶出。两门有 45° 的朝向差，容易观察出门后的车头和漂移方向。

## 首测规则

| 对象 | 过门结果 |
|---|---|
| 车辆 | 保留相对门面的入射角、平面速度、垂直速度和角速度。车辆可以倒车或侧滑过门。持球车和球一起判定出口空间，同一次搬运，球权和倒计时延续。 |
| 主球及特殊球 | 主球、爆炸球、黑洞球、陨石球、定时炸弹球、跟踪导弹球，只要实体穿过门面就能传送。巡游炸弹在出口继续巡游。正在飞行的导弹或它锁定的车辆过门，导弹都会失锁直飞，继续原有的加速和寿命。 |
| Car05、Car12 | 龙卷风按风眼过门，飞镖按镖身过门。风眼在出口继续前进，飞镖在出口继续原来的弧线。已经扎入车身的飞镖随目标走。 |
| 其他持续效果 | Car07 侧移的弧线随车转向。钩锁任一车辆端过门时断开。烟幕、油迹等已落地的作用区域留在原地，后续排放从出口继续。已生成的黑洞、爆炸和陨石定点落区保留世界坐标；追踪阶段的陨石标记继续跟车。 |
| 堵门 | 入口中心穿过门面时检查出口，只占一部分车道的堵门车会留下实际空隙。装得下就能通过；空间不足时停在入口、地纹闪橙。清出出口后可继续驶入。 |

## 摆放和调节

- 蓝图在 `/Game/Assets/ArenaMechanics/Portal/BP_ArenaPortal`。在图内放两个实例，将两边的 **Other Gate** 分别选为对方。保持实例缩放为 1，底部锚点对准实际路面，绕竖轴旋转确定出门方向。
- **Opening Radius** 同时控制门洞、门环和侧框，首测为 560 cm。**Axis Height** 为门环中心到路面的高度，首测为 85 cm。对应路面附近的开口约 11.1 m。金属下沿埋入地面，左右金属框各用一个简单盒体阻挡；蓝色内缘和地纹用于提示。
- 正式网格为同目录下的 `SM_ArenaPortalRing`，来自导入网格的独立副本。编辑器制作用的脚本在 `Tools/ArenaPortal/CreatePortalPilot.py`。比赛场的部署由关卡另行决定。

## 复测入口

在 Fred 单车模式或使用相同地图的 Listen Server／Client 中运行 `Automation RunTests HAL.Portal.Fred.PairedTransit`。端到端测试会移动测试车辆，适合在专用测试进程运行。人工试车时可让两辆车从不同方向同时到门口，检查堵门、斜向带球和出门后的镜头手感。

### 2026-11-29 首测记录

- 从磁盘重新载入 Fred 后，两扇门互相配对。各自的三条横穿射线均得到预期结果，中央畅通、左右金属框阻挡。D3D12 实拍可透过门洞看到地板，地面导向纹和蓝色内缘正常显示。
- 实体测试覆盖主球和五种特殊球、Car05 正向及左右 45°、Car04 左右 45° 携带正式主球、车身堵出口与同一颗球绕开侧隙、导弹自身／目标分别过门、Car05 风眼、Car12 飞镖，以及主球从 B 的背面返回 A。
- 双进程测试启动同一张 Fred 图，临时用 Listen GameMode 容纳第二名玩家，主机设置 `Net PktLag=80`。客户端观察自己的车辆过门、Car04 和持球同时到达、五种特殊球、飞镖和风眼。两门之间临时放置的通电电幕没有记录虚假车辆接触。
- 现有电幕、水柱、侧移、龙卷风、飞镖和特殊球自动化合计 25 项通过。四名玩家同时争抢出口的手感留给真人联测。

验证环境为 UE 5.8.3 CL58210709，Win64 Development。单车、主机、客户端的穿越测试各 1/1，通过与同款同速空中自由球对照，核对了主球反向过门后的自旋。本机报告在 `Saved/PortalPilot/VerifiedSolo`、`VerifiedNet` 和 `MechanicsRegression`，实机截图为 `Saved/PortalPilot/FredPortal.png`。

Editor 使用 `BuildAndLaunch.cmd -NoLaunch -NoPopup`。另检查独立游戏目标的编译分支，命令如下。

```powershell
& 'D:/Program Files/Epic Games/UE_5.8/Engine/Build/BatchFiles/Build.bat' HAL_Future_Creation Win64 Development -Project=D:/HAL_Future_Creation/HAL_Future_Creation.uproject -WaitMutex -NoHotReload -NoLiveCoding -Log=D:/HAL_Future_Creation/Saved/PortalPilot/GameVerified.log
```
