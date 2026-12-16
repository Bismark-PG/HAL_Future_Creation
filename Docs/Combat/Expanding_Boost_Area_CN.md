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

伺服器在下一次區域取樣時套用加速。區內持續維持完整的 Duration Seconds，加速區消失或車輛離開最後一區時，從完整秒數開始倒數。預設擴張 2 秒、維持 5 秒，車輛離區後還有 5 秒加速。推進力與駕駛速度上限提高，實際速度仍由移動系統計算。

道具和區域共用一層加速。先吃道具再進區時，區域取代道具剩餘秒數，即使原本剩餘時間較長也會重設。在區內吃道具仍會消耗道具並保留區域的完整時間。離區後再吃道具按道具設定刷新。多區重疊時，倍率和秒數分別取當前區域的最大值。技能加速仍獨立計算。

區內使用一個持續效果，授予 `State.Movement.BoostArea`。離區後交給道具的限時效果。兩者都授予 `State.Movement.Boost` 和 `State.Visual.Pickup.Boost`。死亡和解除綁定不觸發離區倒數。

## 建立與擺放

1. 使用工程根目錄 `BuildAndLaunch.cmd -NoLaunch -NoPopup` 編譯，重開 Editor。
2. 新增 Blueprint Class → All Classes → `HALExpandingBoostArea`，命名例如 `BP_ExpandingBoostArea`。
3. 在 Class Defaults → Boost Area 設定倍率、半徑與時長，開啟 Debug Draw 後 Compile／Save。
4. 拖入場地，讓區域圓柱涵蓋車輛中心；半徑請改 Maximum Radius。手動測試可先把 Duration Seconds 設為 60，計時從 BeginPlay 開始。

也可直接放原生 Actor。動態生成可用 Spawn Actor 選擇上述 BP。開發控制台 `HALSpawnBoostArea` 在自己車頭前生成一區；Project Settings → Game → HAL Debug → Boost Area 可設定預設類別及前方距離（預設 350 cm），由伺服器選擇。空類別與非法設定會拒絕生成。`hal.BoostAreaLog 1` 顯示生效倍率，Shipping 禁用生成指令。

正向區域生成器使用 BP_HALExpandingBoostArea。修改 Duration Seconds 會同時改變區域維持時間和離區加速時間。
