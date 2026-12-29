# 実機テスト チェックリスト（まとめて1回分）

対象 zip: BrickDJP.zip（Phase 1〜5 + UI修正入り）

## 1. Phase 1 SRC の CPU
- 44.1kHz FLAC、MT ON +8% / -8% で各30秒再生
- `brickdjp/conf/brickdjp/perf.log` の render_pct が 20%前後か（前回は55〜91%）
- 音質: 高域のざらつき・折り返し感がないか

## 2. Phase 2 連続テンポ
- MT ON で再生中、テンポフェーダーを -8% → +8% までゆっくり往復
- 音が途切れないか、クリックノイズがないか
- テンポ変更が約1秒以内に反映されるか（以前は再起動で途切れていた）
- ピッチベンド（MT ON）も同様に確認

## 3. Phase 3 トランジェント層
- キックの効いた曲、MT ON ±8〜16%
- キックのアタックが二重に聞こえないか、逆に潰れていないか
- ハイハットが滲まないか、不自然なクリックが増えていないか

## 4. 既存の未確認項目
- Hot Cue 連打で音が途切れるか（warm pacing + キー量子化後）
- DAC Keep Alive LOW で曲頭の欠けが解消するか（HIGH は LOW で足りない場合のみ）
- タップテンポのスナップ感（打点に吸着するか）
- ボタン遅延（描画分離後、体感が変わったか）
- Return to Start（Function+Select）

## 送ってほしいもの
- `brickdjp/conf/brickdjp/perf.log`
- `brickdjp/log.txt`
- 上記各項目の体感（OK / NG + 一言）

## 5. Phase 4 / 5 と UI
- Settings → Multi-Res Stretch ON で MT ON ±16%: 低音のうねりが減るか、render_pct が予算内か（ホスト計測ではストレッチCPU +60%）
- Function+右スティック左右でキーシフト ±1〜6半音、Function+R3でリセット（MT ON時）
- REMAIN（赤）/ ELAPSED（アクセント色）の区別が付くか
- TEMPO下のステータスチップが読みやすいか
- 未設定ホットキューが暗く、設定済みだけ色付くか

## 6. 左スティック
- 左右: アナログピッチベンド（最大±8%、離すと戻る）でビートマッチ微調整できるか
- 上下: テンポフェーダー（下=速い、離してもテンポ保持、再タッチでジャンプしないか）
- Function+左右: 従来の粗いシーク

## 7. Phase 6 出力段
- log.txt の AUDIO 行で format=S32(24bit) になっているか（DAC対応時）
- EQブースト時の歪み・ポンピング感（トゥルーピークリミッタ）
- DAC Keep Alive LOW で頭切れなし（確認済み 2026-12-28）

## 8. レイテンシー
- ホットキュー連打後、log.txt の SEEK_LATENCY dispatch_to_apply_ms と warm= を送ってください
- オーディオバッファ128化で音切れが増えていないか

## 合格基準（数値）
- 1時間再生でアンダーラン0
- Hot Cue連打＋テンポ操作中もアンダーラン0
- SEEK_LATENCY dispatch_to_apply_ms が概ね20ms以下
- MT ON render_pct 定常35%以下
