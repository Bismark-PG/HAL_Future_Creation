# 双向传送门

正式比赛图 `/Game/Maps/MVPB_Match` 和单车测试图 `/Game/Maps/Fred_TestScene` 各有一对互相配对的 `Portal_A`、`Portal_B`。沿黄（橙）箭头指向穿过入口，就沿另一扇门的黄箭头驶出。蓝色同理。Fred 两门有 45° 朝向差，便于观察传送后的车头与漂移方向。

## 首测规则

| 对象 | 过门结果 |
|---|---|
| 车辆 | 保留相对门面的入射角、平面速度、垂直速度和角速度。车辆可以倒车或侧滑过门。持球车和球一起判定出口空间，同一次搬运，球权和倒计时延续。 |
| 主球及特殊球 | 主球、爆炸球、黑洞球、陨石球、定时炸弹球、跟踪导弹球，只要实体穿过门面就能传送。巡游炸弹在出口继续巡游。正在飞行的导弹或它锁定的车辆过门，导弹都会失锁直飞，继续原有的加速和寿命。 |
| Car05、Car12 | 龙卷风按风眼过门，飞镖按镖身过门。风眼在出口继续前进，飞镖在出口继续原来的弧线。已经扎入车身的飞镖随目标走。 |
| 其他持续效果 | Car07 侧移的弧线随车转向。钩锁任一车辆端过门时断开。烟幕、油迹等已落地的作用区域留在原地，后续排放从出口继续。已生成的黑洞、爆炸和陨石定点落区保留世界坐标；追踪阶段的陨石标记继续跟车。 |
| 堵门 | 物体中心穿过门面时检查出口。堵门车只占部分门洞时，留出的空隙仍可通过。空间不足时停在入口，驶入侧门槛出现两道短橙杠。清出出口后可继续驶入。 |

## 摆放和调节

- 蓝图在 `/Game/Blueprints/MapMechanic/BP_ArenaPortal`。在图内放两个实例，将两边的 **Other Gate** 分别选为对方。保持实例缩放为 1，底部锚点对准实际路面，绕竖轴旋转确定出门方向。
- **Opening Radius** 控制门洞、侧框、蜂格膜和地面箭头。蓝图默认半径和正式比赛图的两个实例均为 560 cm，Fred 的两个实例为 400 cm。**Axis Height** 为圆心到路面的高度，两图均为 85 cm。Fred 的路面净宽约 7.8 m，左右两侧金属框有阻挡碰撞。
- 只调膜面曲率时，在大纲多选两扇门，在 Details 搜索 **Membrane Bulge (%)**（`Portal → Art`）。数值表示膜中央**每一面**向外凸出的深度占门洞半径的百分比。默认 20，正式图单面 112 cm；想再平一些可试 15（84 cm），填 0 可预览近似平面。若要影响以后新放的门，在 `BP_ArenaPortal` 的 Class Defaults 调同一项。
- 正式网格为 `/Game/Assets/ArenaMechanics/Portal/SM_ArenaPortalRing`，来自导入网格的独立副本。两份表现材质也在此目录。

## 蜂格膜与方向提示

- 两枚箭头背对背，箭尖均从门槛指向外侧。黄（橙）箭头指向门的本地 +X，蓝箭头指向 −X。以**实际穿过门槛的行驶方向**选路线。例如，车从蓝箭头所在侧朝黄箭头尖开过去，就从另一门沿黄箭头驶出。倒车时也看实际移动方向，车头、侧滑和自旋随两门的朝向差一起旋转。旋转单扇门 180°，它的箭头和对应路线随之转动。
- 待机时，全门洞覆盖透明青蓝蜂格，钢板接缝可透过膜面看到。膜中央向两面鼓起，边缘收回门框，每侧只混合一层颜色。
- 车头、车侧或车尾贴住膜时，接触处的蜂格泛起薄荷青亮边，整格轮廓轻微明暗变化。车停在门口，贴着的位置持续可见。倒退出膜，亮边随接触范围收回。车辆物理中心越过门槛、出口有空间时，才传送并在两扇门的对应位置各亮起几格，约半秒后淡回。连续穿越保留最近四个脉冲，重叠处取最高亮度。出口受堵时，入口仍可出现贴膜亮边，地面短橙杠提示受阻，出口不播穿越脉冲。
- 蓝图的 **Membrane Material** 和 **Marker Material** 分别使用 `M_PortalHoneycomb`、`M_PortalFloorMark`。两者均无碰撞，发光经过曝光补偿。编辑器 Python 制作脚本 `Tools/ArenaPortal/CreatePortalPilot.py` 的 `-HALPortalMembraneOnly` 仅重建蜂格膜，`-HALPortalSurfaceOnly` 同时重建蜂格膜和地面箭头。

## 复测入口

在 Fred 单车模式或使用相同地图的 Listen Server／Client 中运行 `Automation RunTests HAL.Portal.Fred.PairedTransit`。端到端测试会移动测试车辆，适合在专用测试进程运行。人工试车时可让两辆车从不同方向同时到门口，检查堵门、斜向带球和出门后的镜头手感。

单独复测表现可运行 `Automation RunTests HAL.Portal.Fred.HoneycombPresentation`。它通过实际发球检查两扇门的接触点、时刻、反向穿越和堵门。单机渲染进程加 `-HALPortalPhoto` 可在 `Saved/PortalPilot` 得到 A、B 两门各自的待机与触发截图。

<a id="arrow-travel-direction"></a>

### 2026-11-30 黄、蓝箭头行驶方向修正

- 旧版在两门朝向差上再转 180°，把来车脚下那一侧的颜色当作出门颜色。旧用例也按物理侧面验收，所以未覆盖截图中沿黄箭尖行驶的情况。现按两门的朝向差旋转车身、速度及接触位置，并沿实际驶出方向越过出口门槛。出口受堵时，警示仍显示在来车所在的一侧。
- 正式比赛图的 A、B 门分别为 −120°、60°。用图中车型从 A、B 各走黄、蓝两条路线，再在测试进程里将 B 旋转 180° 重测，包含斜入、侧滑和倒车。用实拍地面的箭头颜色逐次对照车辆跨门前后的速度、朝向和实际落点。旧版 8 次均出到反色，新版 8/8 同色。跨门相邻采样帧中，车辆相对门的水平速度方向最大差 0.21°，相对车头朝向最大差 0.07°。[按截图路线复现的修复前后对照](Art/ArenaPortal/MVPB_Match_Portal_Directions_20261130.jpg)
- UE 5.8.3 Win64 Development Editor 和 Game 编译通过。Fred 单机完整穿越与蜂格专项 2/2 通过。80 ms 主机出站延迟下，Listen 主机、客户端各通过完整穿越 1/1，覆盖主球、五种特殊球、Car04 携球、Car05 风眼、Car12 飞镖、客户端自车和车辆堵门。原始路测、箭头颜色采样和自动化报告分别在 `Saved/PortalPilot/ArrowRoute{Before,After}`、`ArrowRouteSolo`、`ArrowRouteNet`。这轮关卡与蓝图包均沿用测试开始时的版本。
- 球与独立技能另做了四条路线的实射。A→B、B→A 各沿黄、蓝箭尖穿门，逐次比对实际出口侧和运动方向。主球与五种特殊球的自由球体共 24/24，已锁定并发射的导弹、Car05 风眼、Car12 弧线飞镖共 12/12。飞镖取穿门后弧线的切向，导弹同时验证过门失锁。Fred 单机和 80 ms 主机出站延迟的 Listen 主机各通过 36/36，客户端另行验证球与技能的复制和双门反馈。复测命令为 `Automation RunTests HAL.Portal.Fred.PairedTransit`，本机报告位于 `Saved/PortalPilot/EntityArrowFourRoutes` 和 `EntityArrowFourRoutesNet`。

<a id="vehicle-touch"></a>

### 2026-11-30 拱幅与车身贴膜实测

- 此前每一面固定向外凸出半径的 43%，正式图相当于 240.8 cm。现默认 20%，正式图为 112 cm，Fred 为 80 cm。用编辑器逐门切换 0、12、20、43 四档，结果符合半径比例，四扇门的门框碰撞与配对均一致。
- 在正式图的 D3D12 单车进程使用 −80° 驾驶机位，A 门从蓝侧斜向开入，B 门从橙侧倒入。车身中心分别距门槛约 2.31 m、2.21 m 时，两侧均已出现贴膜亮边。继续开到约 1.1 m 处停住，亮边持续可见。两车位分别退到 6.3 m 左右，接触效果消退。重新开过门槛，两次均实际到达对门。[同一车位开关接触效果的正式场实拍](Art/ArenaPortal/MVPB_Match_Portal_Contact_20261130.jpg)
- 贴膜反馈由本地材质读取不透明物体的可见表面和蜂格中心深度，地板与门框边缘从接触范围中剔除。80 ms 主机出站延迟下，Fred 的主机与客户端各通过完整穿越回归 1/1，含堵门和成功时两门对应位置的脉冲。Fred 的单机蜂格专项通过 1/1。UE 5.8.3 Win64 Development Editor 与 Game 均已编译。正式场渲染帧及同车位对照在 `Saved/PortalPilot/VehicleTouchCells`，调参实测在 `Saved/PortalPilot/EditableBulge.json`，自动化结果在 `VehicleTouchCellsNet`、`VehicleTouchCellsSolo`。四人同门时的视觉辨识度待真人联测。

<a id="match-gate-overhead"></a>

### 2026-11-30 正式比赛场俯视实拍

- 用单车测试模式载入 `MVPB_Match`，从相反的两侧接近关卡里已摆好的 A、B 门，记录驾驶相机，再按相同位置、−80° 俯角和 90° 视野重拍。旧膜中央仅约 4% 不透明，平面从其中一个视角几乎全被门框遮住。新版让青蓝底色与蜂格覆盖门心，用收边的扁透镜露出门面。原有地板灯和钢板接缝仍从膜后可见。[两扇门调整前、待机与主球穿越对照](Art/ArenaPortal/MVPB_Match_Portal_Visibility_20261130.jpg)
- 在 1440 × 900 截图的同一门区对比待机和隐藏膜的两帧。以 8 位颜色计，绿对红至少增加 10、蓝对红至少增加 5 的像素，A 门从 121 增至 18,774，B 门从 61 增至 15,103。这两张待机图的改色区域均未出现 RGB 三通道同时达到 245 的像素。驶开车辆后检查四枚箭头，宽箭头均在远离门槛的一侧，箭杆靠内。原始帧和投影坐标在 `Saved/PortalPilot/ArenaGateFinal`，实拍对照图使用的穿越后续帧在 `Saved/PortalPilot/ArenaGateCapture`。
- UE 5.8.3 的 Win64 Development Editor 和 Game 增量编译通过。Fred 的蜂格专项在单机通过 1/1，完整穿越在 Listen 主机、客户端各通过 1/1。主机出站延迟设为 80 ms，客户端在同一帧收到两门对应位置的脉冲。报告在 `Saved/PortalPilot/ArenaGateFinalSolo` 和 `ArenaGateFinalNet`。正式比赛图和测试图的关卡文件及两个蓝图路径的文件散列均与施工前一致。四名真人同时过门的辨识度待团队联测。

### 2026-11-30 蜂格膜与双向箭头实测

- Fred 的两门均使用场景内保存的 400 cm 半径。重新打开工程后核对到 `BP_ArenaPortal` 的 **Membrane Material** 从空值绑定到 `M_PortalHoneycomb`，地纹和内缘使用更新后的正式材质。D3D12 / SM6 下可透过待机膜看清后方路面，球在偏离中心的位置穿门时，对应蜂格局部亮起。对照图拍摄时隐藏了邻近机关的 Niagara 粒子，以便看清门面。[待机与穿越实拍](Art/ArenaPortal/Fred_Honeycomb_20261130.jpg)
- 蜂格专项在单机、Listen 主机和客户端各通过 1/1。主机设置 `Net PktLag=80`，客户端在同一显示帧收到两端的反馈，对应接触点的左右位置镜像、离地高度相同。堵门时只在驶入侧显示警示，清开侧隙后同一颗球成功触发两端。三个本机报告在 `Saved/PortalPilot/HoneyProof/Solo` 和 `Saved/PortalPilot/HoneyFilmNetwork/{Host,Client}`。
- 当前门宽下，Car05 空车左右 45°、Car04 携主球左右 30° 均可通过。Car04 携主球在 45° 时，车身与球合起来占用的净空超过门洞。下方 11 月 29 日携球 45° 的记录对应当时的 560 cm 半径。
- 完整穿越回归在单机、主机及客户端各通过 1/1，覆盖主球、五种特殊球、携球车辆、飞行中的导弹、Car05 风眼和 Car12 飞镖。Fred 的动态电球偶尔覆盖 B 门出口，实射会在出门处立即引爆导弹。持续飞行用例选择电场消退后的时间段，验证失锁直飞。飞镖沿车头居中发射，弧线穿过当前门洞。报告在 `Saved/PortalPilot/HoneyVerifiedSolo` 和 `HoneyVerifiedNet`。
- UE 5.8.3 Win64 Development Editor、Game 增量编译均通过。编辑器使用项目统一入口，独立游戏目标使用本文末尾的 Game 构建命令，日志为 `Saved/PortalPilot/HoneyGameVerified.log`。本轮相关机制自动化通过 25/25，见 `Saved/PortalPilot/HoneyMechanics`。四人同时过门时的视觉可读性留给真人联测。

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
