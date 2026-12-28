# 実機テスト チェックリスト（まとめて1回分）

対象 zip: BrickDJP.zip（Phase 1 polyphase SRC + Phase 2 連続テンポ + Phase 3 トランジェント層入り）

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
