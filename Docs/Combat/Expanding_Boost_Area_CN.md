# 擴散式加速區域

狀態：C++ 已實作；本輪編譯未通過引擎前置檢查，尚未確認 C++ 編譯、PIE 或主客端實測。

`AHALExpandingBoostArea` 沿用回能區域的擴張、世界 XY 圓柱、進出判定與生命週期。伺服器每 0.02 遊戲秒判定車輛中心，擴張期間即生效，生成者也能受益。車輛須存活、配置有效、ASC 已綁定，且比賽流程允許場地互動。

| 屬性 | 預設 | 意義 |
|---|---:|---|
| Expansion Seconds | 2 s | 半徑從 1 cm 線性擴張；0 代表立即全範圍 |
| Duration Seconds | 5 s | 擴張完成後的維持時間，預設總壽命 7 s |
| Maximum Radius | 500 cm | 世界半徑，不受 Actor Scale／Rotation 影響 |
| Half Height | 200 cm | Actor 中心上下各 200 cm |
| Boost → Acceleration Multiplier | 1.5 | 油門推進力倍率，可調 1～3 |
| Boost → Speed Limit Multiplier | 1.25 | 駕駛速度上限倍率，可調 1～3 |
| Show Editor Gizmo | true | 選取時顯示橙色最大範圍與青色高度圓柱 |
| Debug Draw | false | 遊戲內顯示目前半徑；青色擴張、橙色維持 |

進區即獲得持續加速效果，離開最後一個來源、區域銷毀／到期、車輛死亡或退出時移除。此處「即」為伺服器下一次區域取樣；不等待回能週期，也不反覆累加速度。改變的是推進力與速度上限，不會直接設定車速；離區後既有慣性由原本移動系統處理。

多個加速區的推進力、速度上限各自取最大值，不相加；離開較強區後改用仍覆蓋車輛的較弱值。每輛車僅持有一個本接收器的無限期 GE，使用獨立 Handle 清理。加速道具／技能的限時效果仍獨立存在；與它們依既有移動系統做加法增量合成，最終倍率上限仍為 3。減速／打滑區仍走原本區域通道，並與此加速通道依現有公式合成。

效果授予 `State.Movement.Boost` 與 `State.Movement.BoostArea`，資產標籤為 `Effect.Scope.Avatar`、`Effect.Vehicle.BoostArea`。不使用限時加速道具的 Effect 標籤或移除操作。物理消費沿用 GAS → Movement Bridge → 權威物理歷史，客戶端只接收結果。

## 建立與擺放

1. 使用工程根目錄 `BuildAndLaunch.cmd -NoLaunch -NoPopup` 編譯，重開 Editor。
2. 新增 Blueprint Class → All Classes → `HALExpandingBoostArea`，命名例如 `BP_ExpandingBoostArea`。
3. 在 Class Defaults → Boost Area 設定倍率、半徑與時長，開啟 Debug Draw 後 Compile／Save。
4. 拖入場地，讓區域圓柱涵蓋車輛中心；半徑請改 Maximum Radius。手動測試可先把 Duration Seconds 設為 60，計時從 BeginPlay 開始。

也可直接放原生 Actor。動態生成可用 Spawn Actor 選擇上述 BP。開發控制台 `HALSpawnBoostArea` 在自己車頭前生成一區；Project Settings → Game → HAL Debug → Boost Area 可設定預設類別及前方距離（預設 350 cm），由伺服器選擇。空類別與非法設定會拒絕生成。`hal.BoostAreaLog 1` 顯示生效倍率，Shipping 禁用生成指令。

獨立區域不自動加入隨機生成池；本次未建立 BP、美術或修改地圖。
