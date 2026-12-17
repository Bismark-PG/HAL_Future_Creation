# 隨機正面區域生成柱

`AHALArenaEffectGenerator` 新增 `Settings → Effects → Effect Pool`：`Traps` 為原有陷阱池，`Positive Areas` 為回血、回能、加速區域池。原有陷阱枚舉值、預設模式與 BP 引用保持相容，兩個池共用伺服器狀態機、轉盤減速、預告圈、倒數、柱子下沉／升起與聯機同步。

**C++ 已接入，`BP_PositiveAreaGenerator` 已建立並保存於 `Content/Blueprints/MapMechanic`。** 新 BP 使用正面池及下表三個區域 BP，已指定回血、回能、加速圖示，並包含兩個僅供外觀的柱子 Mesh；既有陷阱 BP 與三個區域 BP 保持原設定。2026-12-11 UE 5.8.2 Editor 編譯、保存 BP 編譯與 12 項相關回歸通過；雙人 PIE 已通過三種區域的生成、設定同步及完整復位循環。延遲模擬、獨立進程、實體四機及打包尚未驗收。

## 生成規則

每根柱子等機率抽出當前池中的一種效果，允許連續重複。結果由伺服器決定，客戶端只呈現相同的結果與時間。流程是輪播 → 減速鎖定 → 範圍提示 → 反應倒數 → 生成區域 → 區域結束 → 柱子復位 → 下一輪。

| 正面池欄位 | 建議指定的既有 BP | 全息圖示欄位 |
|---|---|---|
| Healing Area Class | `BP_ExpandingHealingArea` | Healing Area Icon |
| Energy Area Class | `BP_ExpandingEnergyArea` | Energy Area Icon |
| Boost Area Class | `BP_HALExpandingBoostArea` | Boost Area Icon |

生成保留被選中 BP 自己的半徑、擴張時間、持續時間與效果配方；不以生成器的預設數值覆寫。每根柱子同時只擁有一個區域，區域結束後才開始下一輪。兩根柱子各自獨立；區域重疊依原有各接收器的規則處理。

`MVPB_Match` 的兩根增益柱共用 `BP_ExpandingHealingArea`。回血區擴張 2 秒，隨後維持 10 秒。車輛在區內每滿 1 秒恢復 3.75 HP。調整回血量請修改 `Settings → Healing → Heal Per Tick`，維持時間由 `Duration Seconds` 控制。回能與加速區域各有 2 秒擴張和 5 秒維持時間，因此回血區的生成柱會更晚復位。

預告範圍讀取該 BP 的 Maximum Radius。生成位置為柱子世界座標＋Base Effect Offset＋所選區域 Offset；不受柱子 Scale 影響。三個正面區域各自的 Offset 預設為世界 Z +110 cm，實際應讓區域圓柱涵蓋車輛中心，可依場地與柱子擺放高度調整。

預設等待比賽進入 Playing。比賽停止互動、結束、地圖退出或柱子被刪除時，停止生成並清除自己擁有的區域。生成器與區域照常透過自己的 EndPlay 清理車輛效果。

## BP 設定與擺放

生成柱以綠色為主調：翡翠綠發光外殼、深綠底座與淺綠全息面板，保留原貼圖細節、金屬零件及三種效果圖示。專用材質位於 `/Game/Assets/Materials/Arena/PositiveGenerator`，不修改共用的原始材質。效果鎖定時仍沿用既有回血、回能、加速的辨識色；生成時序、區域引用、位置、碰撞與動畫設定保持原值。

現有 `BP_PositiveAreaGenerator` 由 `BP_HALArenaEffectGenerator` 複製而來，Effect Pool 已設為 Positive Areas，並指定上表的三個區域 BP。新 BP 可獨立設定時序、材質、三張圖示與各區域的位置偏移；既有陷阱 BP 繼續使用 Traps。轉盤時序沿用原 BP：輪播 0.8 秒、減速 1.3 秒、提示 0.5 秒、反應倒數 2 秒、復位 0.5 秒。

提示顏色依生成器所屬的池決定，不再依抽中的效果：`Positive Areas`（回血／回能／加速）為綠色，`Traps`（打滑／黑洞／電場）為紅色。套用於地面範圍提示圈、全息面板鎖定後的選取色，以及提示／倒數期間的文字。可在 `Settings → Presentation → Hint` 的 `Traps Hint Color`、`Positive Areas Hint Color` 調整；僅影響表現，不改變抽選、時序或效果。

全息面板沿用原有三格材質，正面池的格位依序為回血、回能、加速。可使用現有的 `T_PickupProjection_Heal`、`T_PickupProjection_Energy`、`T_PickupProjection_Boost` 作為辨識圖示。正面池未指定完整三張圖示時顯示 HEALING／ENERGY／BOOST 文字，不顯示陷阱佔位圖。未指定 Forecast Material 時同樣採用文字。

拖入正式場地後，預設等比賽開始。預覽場地若需立即運作，可關閉 Wait For Match Start；比賽結束清理仍保留。轉盤與效果壽命分開：生成器只等待區域結束，不提前收掉區域或額外延長其壽命。區域 Class 無效時會停止並報錯，不偷偷縮小抽選池或改生其他效果。

本功能不接入道具補給的時間表、拾取球或其他隨機生成池，也不自動改動既有地圖。
