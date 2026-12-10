# 单车离线测试场景与观察相机

## 击飞淘汰预览

在 `Fred_TestScene` 以单人模式开始 Play，驾驶任意车型时打开游戏控制台，输入 `hal.TestAirKO`。提交后控制台会收起。车辆受到一次侧向上抛，翻滚约 0.20 秒后按当时的空中姿态触发正式扫描回收。想看车身侧面，可先按 **F2** 切到观察相机。预览会沿当前观察角度取景，给整段抛物线留出空间。

扫描结束后，原车型会在出生点满血补回，镜头回到原来的驾驶或观察模式。再次输入同一条指令即可重播。此指令仅在开发版单车测试模式生效，平时在 Fred 扣到零血仍可继续试车。

## 手柄驾驶模式

练习房和正式比赛沿用同一份本地手柄驾驶设置。房主开赛后，本局模式锁定。驾驶时按 **Esc 或手柄 Menu（Start）** 打开菜单。在编辑器视口内试玩（PIE）时可用 **Tab** 或手柄 Menu，Esc 是编辑器默认的停止试玩键。[选车后的模式演示与比赛锁定规则](../Networking/Room_VehicleSelection_Practice_Match_Construction_CN_v0.2.md#正式版手柄驾驶模式选择)

- **选车后**　确认车型会打开双卡演示。用左摇杆、十字键或键盘方向键左右选卡，按 **A／Enter** 进入练习。按 **B／Esc** 回到原车型。鼠标可点卡片，再点「練習へ」确认。
- **练习驾驶中**　按手柄 **十字键 ↑** 切换「ハンドル」和「画面方向」。右上操作指南同步显示模式和按法。切换时若左杆仍有输入，先松回中位再推杆。也可在菜单中选「パッド操作」，按 A、Enter 或点击切换。
- **正式比赛**　从报名名单锁定到返回练习房，「パッド操作」显示该玩家本局的模式并锁定。直接以联机模式启动 MVPB_Match 时，等待开赛阶段可调整，正式开赛后同样锁定。
- **Fred_TestScene 与开发调车**　Fred 的「操作設定」和左侧测试栏均支持切换。开发版 **F6 → 基础 → 手柄驾驶** 遵循当前场景的同一限制。选择立即保存在本地玩家档案，换车和下次启动都会沿用。

| 手柄操作 | 方向盘（默认） | 屏幕方向 |
| --- | --- | --- |
| 向车头或两侧推左摇杆 | 左右打方向，B 给油 | 车头转向推杆方向，推得越远给油越多。松杆滑行 |
| 向车尾方向推左摇杆 | 按摇杆横轴转向 | 先减速，持续推住后车尾朝推杆方向倒车。推幅控制刹车和倒车力度，回中松刹 |
| A 刹车 / 倒车 | 按住减速并在低速时倒车 | A 优先于推杆给油。进入倒车后推向希望车尾退去的一侧 |
| RB 手刹 | 漂移或低速转头 | 同样可漂移和倒车漂移。甩尾期间摇杆仍可修正车头 |

屏幕方向按每位驾驶者自己的镜头解释。例如车头朝画面下方时，向上推杆就能刹车并倒车。推杆进入车尾左右各 45° 时触发，倒车时可以斜推修正方向，超过车尾左右各 60° 就恢复给油转向。

开球与向前释放的技能仍取实际车头。Car07 横移和 Car12 飞镖读取摇杆相对于车身的横向意图。Car10 钩住目标后，松杆回中，再沿屏幕提示推向要甩的一边。选边后再次回中即可恢复推杆驾驶。键盘用 W/S 给油和刹车、A/D 转向。

更新：2026-11-11。适用现有 `BP_VehicleTestGameMode` 与 `SingleVehicleTest`。运行逻辑由原生C++提供，蓝图仅配置车型和框架类。代理不修改保存的Blueprint或地图。

本次Alt鼠标操作已通过UE5.8.3完整Editor构建和链接，重新打开Editor即可加载，现有蓝图接线保持。现有相机用例已扩充Alt／滚轮绑定、绕焦点旋转、同步平移、距离缩放与上下限、侧面重新聚焦检查。专项启动没有生成UE日志或报告，因此自动化实际执行与鼠标操作未记为通过。1245份资产／Config／公共源码保护基线逐份一致。日志为`Saved/VehicleTest/20261111/AltMouseNavigation/Build_Editor_R3.log`，验证摘要继续维护在现有`SingleVehicleTest_Verification_20261110.json`。

## 1. 编译与资产接线

新增反射类需要关闭Editor和Live Coding后完整构建Editor Target。编译后重新打开 `BP_VehicleTestGameMode`：

1. **Class Settings → Parent Class** 选择 `HALVehicleTestGameMode`。
2. **Class Defaults → Classes** 核对下表。复制自联网GameMode的蓝图可能保留旧类覆盖值，重新指定这些类。

| 属性 | 指定值 |
|---|---|
| Player Controller Class | `HALVehicleTestPlayerController` |
| Player State Class | `HALPlayerState` |
| Game State Class | `HALMatchGameState` |
| Default Pawn Class | **`BP_VehiclePawn_Car_02`** |
| Vehicle Test → Test Vehicle Classes | 加入需要切换的车辆BP，例如Car_02、Car_03、Car_04 |

Default Pawn Class自动包含在运行时列表中，无需重复添加。候选类必须继承 `TestVehiclePawn` 并具有有效Definition、输入、Impact及GAS配置。工具没有写死车型资产路径；初始Car_02由本蓝图显式配置。无需Widget Blueprint或Level Blueprint事件。

3. 编译并保存 `BP_VehicleTestGameMode`。
4. 打开 `/Game/Maps/SingleVehicleTest/SingleVehicleTest`，**World Settings → GameMode Override** 选择 `BP_VehicleTestGameMode`，保存地图。
5. 场景保留一个PlayerStart或HALPlayerStart。HALPlayerStart的Spawn Slot可为0；新模式不依赖联网席位分配。起点应位于实际碰撞体可以完整放入的位置，Z至少覆盖 `地面Z + 碰撞体半高 + 适当余量`。
6. Play选项使用 **Number of Players=1、Net Mode=Play Standalone**。可以使用Selected Viewport或独立游戏窗口；相机按钮和F2均不依赖F8。

GameInstance保持现有项目配置。专用Controller跳过联网大厅、房间UI、网络就绪轮询及比赛观战更新；不会执行Host、Join或ServerTravel。测试GameMode直接设置Playing，不创建Room、倒计时、胜负判定或比赛截止时间。测试世界的车辆不启用Network Physics History。Play Standalone可同时避免UE自身创建Listen Server网络驱动。

## 2. 左上角测试面板

Play后自动显示原生面板，包括车型下拉框、Apply selected vehicle、相机切换、侧面聚焦、当前Pawn、GAS就绪和HP。

| 操作 | 行为 |
|---|---|
| 选择车型 → Apply selected vehicle | 生成配置有效的新车型，通过现有GAS生命周期切换，再销毁旧车辆 |
| Switch to observation camera / F2 | 切到独立侧面观察相机，车辆仍由原Controller控制 |
| Switch to vehicle camera / F2 | 返回当前车辆原有Local Camera |
| Focus vehicle from the side | 相机重新定位到当前车辆侧面，俯角约10° |
| 观察模式Alt + 左键拖动 | 围绕观察中心旋转，调整水平角度和俯仰 |
| 观察模式Alt + 中键拖动 | 拉近／拉远摄像机，改变观察距离 |
| 观察模式Alt + 右键拖动 | 沿摄像机画面方向平移，同时移动观察中心 |
| 观察模式滚轮 | 向前拉近、向后拉远，无需Alt |
| 松开拖动按键或Alt | 结束操作并恢复车辆通常输入；仍按住的按键会等待释放后重新响应 |

观察模式使用Alt鼠标操作；原右键配合WASD／Q／E／Shift飞行已移除。初始观察中心位于车辆中心，平移后围绕新的观察中心旋转；侧面聚焦按钮可重新对准当前车辆。缩放保持镜头FOV，通过改变距离实现，距离限制为25～50000 cm。旋转俯仰限制为±89°。

Alt拖动仅在鼠标位于面板外且游戏视口具有焦点时开始。拖动期间车辆获得中性输入；松开Alt／鼠标、失去焦点、切换镜头或换车时恢复车辆输入。滚轮在面板上不会缩放镜头。平时车辆原有键盘／手柄输入仍可使用，可以从侧面观察车辆运动。摄像机操作不会解除Possess、替换GAS Avatar、回血或清除冷却。在车辆视角下，按住鼠标中键拖动可观察，单击右键施放主技能。面板鼠标可见时也可用手柄观察。

已有驾驶、刹车、手刹、发射、主技能、自救及相机Action仍由车型Local Config读取。测试模式跳过房间Ready／网络确认门槛，但保留配置有效性、真实GAS绑定、物理绑定就绪及技能自身冷却／眩晕等玩法条件。测试模式没有赋予未配置的技能，也不会绕过角色配置错误。

## 2.1 對手車（2026-11-17 新增；編譯與自動化通過，PIE 實機未驗收）

面板在車型選單下方多一組 **OPPONENT CAR**：用來在場上放第二台不會自己動的車，測試車對車碰撞。

| 操作 | 行為 |
|---|---|
| 選擇車型 → Spawn / replace opponent | 在玩家車正前方 700 cm 生成該車型，車頭朝向玩家；已有對手車時直接換成新車型 |
| Remove | 移除對手車 |

- **車型清單與玩家車相同**（Default Pawn Class＋Test Vehicle Classes），不需要另外設定，也不需要新的 Blueprint 或 DA。
- **它是什麼**：一台 `HALSkillTestDummy`，執行時以所選車輛 BP 自己的 Vehicle Definition 建立，所以碰撞體、質量、外觀、HP、抗性、胎痕代表色都是那台車的真實設定。它自帶 ASC，能正常接受撞擊、傷害與技能效果，頭上顯示 `OPPONENT` 與血條。
- **它不是什麼**：沒有玩家、沒有輸入、不會開、不會放技能、不吸球。要測「兩台都在動」的對撞，只能由玩家車去撞它。
- **換玩家車不影響對手車**；對手車也不會被換車時的清理移除。對手車 HP 歸零後不再是有效目標，按一次 Spawn / replace 即可重生。
- **生成失敗時保留原本的對手車**，原因顯示在面板的 `Opponent:` 一行。常見原因：前方 700 cm 有牆或其他車（把車頭轉向空地再按一次）、所選車輛 BP 不是 Definition 設定來源、或碰撞形狀不是 ConvexMesh。
- 距離與抬升高度可在 `BP_VehicleTestGameMode` 的 **Vehicle Test → Opponent**（`OpponentSpawnDistanceCm`、`OpponentSpawnLiftCm`）調整；`OpponentClass` 留預設即可。

## 3. 换车行为与失败处理

- 每次应用车型都在PlayerStart重新生成一辆车，物理状态重新开始。PlayerController、PlayerState和ASC保留。
- 复用 `HALPlayerState::ChangeVehicleAvatar`，清理旧车技能来源、Avatar效果、冷却、球权、区域状态与输入，按新车型种子初始化属性。
- 独立观察相机在换车后继续存在，并重新聚焦新车；车辆相机模式则切到新车的Local Camera。
- 成功切换后，运行时销毁该测试世界中遗留的普通TestVehiclePawn和PassiveTestVehicle。2026-11-15起，新的HALSkillTestDummy作为显式技能目标保留，既不进入可驾驶车型列表，也不在出生碰撞预检中被忽略；见[技能木桩配置](Skill_Test_Dummy_CN_v0.1.md)。保存地图中的Actor不受修改。
- 配置、候选列表或出生碰撞预检失败时保留当前车辆，原因显示在左上角。出生检查使用实际Chaos碰撞根，并忽略即将被替换的测试车辆。
- 极端情况下GAS提交后失败，状态栏要求重新选择或重开Play，日志保留原因；不把已经Retired的旧Avatar重新接回ASC。

## 4. 程序与验证入口

| 文件 | 职责 |
|---|---|
| `HALVehicleTestGameMode` | 单车生成、Playing初始化、候选车型与GAS换车 |
| `HALVehicleTestPlayerController.h/.cpp` | ViewTarget切换、侧面聚焦、观察相机输入，以及`.cpp`内部的左上角Slate面板 |

左上角面板已合并为Controller实现文件内的私有Slate类，直接挂接本地玩家视口并在EndPlay移除。独立的`HALVehicleTestWidget.h/.cpp`已删除，无需Widget Blueprint或额外可配置Widget类。车型、相机按钮、侧面聚焦和GAS／HP显示保持原接口。

测试Controller保留对`HALPlayerController`的继承，以复用真实GAS换车生命周期和已有调试命令。它在自身的`BeginPlay`、`SetupInputComponent`、`TickActor`与`PostSeamlessTravel`中显式调用UE的`APlayerController`实现，跳过大厅界面、房间事件订阅／就绪轮询、房间菜单按键和比赛观战更新。清理仍经过公共Controller的`EndPlay`，释放继承的调试命令可能创建的资源。

公共`HALPlayerController.h/.cpp`、`HALPlayerControllerRound.cpp`与`HALGameFlowPermissions.h/.cpp`保持仓库原实现。测试世界识别放在`HALVehicleTestGameMode`，Room Ready例外及光标／鼠标策略放在`HALVehicleTestPlayerController`的静态辅助函数中。公共车辆和动态相机保留少量辅助函数调用；例外仅针对专用测试Controller，本地Room Ready例外还要求处于测试GameMode。原有联网Controller继续执行原有门槛，测试功能没有增加公共Controller虚函数或公共流程接口。

新增自动化过滤器 **`HAL.FutureCreation.VehicleTest`**，四项测试覆盖Standalone初始Car_02、Playing／GAS／全部输入权限、真实生命周期换车、侧面镜头保留Possess与冷却、错误配置／阻挡出生时保留旧车。公共Controller隔离调整还覆盖测试启动／跨图后不订阅房间UI、普通Controller仍订阅房间UI并保留Room Ready与光标门槛，以及右键启用／释放车辆鼠标观察。

团队实测可依次检查：Play后左上角出现面板且只有一辆Car_02；驾驶、刹车、手刹、发射、技能及自救可用；按钮和F2在车辆／观察镜头间往返；观察视角可看清车身侧面；Alt左键旋转、Alt中键及滚轮缩放、Alt右键平移正确，结束拖动／松开Alt／失焦后恢复驾驶输入；面板操作没有误转镜头或缩放；Car_02与其他候选往返切换后GAS和镜头仍绑定当前车；运行超过正式比赛时长仍维持Playing，不自动转场。

面板合并前，本机UE5.8.3-58210709的Editor R3与Game R3均构建成功，四项新增测试已编译。早期DLL占用解除后主工程DLL已写入；此前独立模块链接保留原时点。专项启动进程退出0，但没有生成UE日志或自动化报告，因此四项测试、实际面板点击、相机输入及驾驶结果均未记为通过。合并面板后Editor／Game重新构建通过，源码和链接清单不再依赖旧Widget；1224份保存资产及四份Config与合并前基线逐份一致。本轮没有新增测试文件或重跑自动化，实际面板操作仍待团队验证。

构建与自动化的本次实际结果单独记录于 `SingleVehicleTest_Verification_20261110.json`。团队完成第1节接线后可在Session Frontend运行上述过滤器，再执行实际输入和镜头验收。

2026-11-10公共Controller隔离调整后，UE5.8.3-58210709的Editor R3与Game R1均重新编译、链接成功。四项现有测试已扩充房间UI订阅、普通Controller的Room Ready／光标规则及右键观察检查，没有新增测试文件。两次以单车测试与相机过滤器启动的进程均退出0，但没有生成UE日志或自动化报告，因此四项单车测试与九项相机测试的实际执行及结果均未验证。1235份保存资产、Config、公共Controller头文件及构建配置的保护基线保持一致。构建日志与启动结果位于`Saved/VehicleTest/20261110/ControllerIsolation`；初次批处理临时目录和UBA缓存写入问题通过仅针对本次进程指定工程内目录解决，没有修改全局或引擎配置。
