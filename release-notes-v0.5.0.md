# BrickDJP v0.5.0

Trimui Brick Pro + Knulli / PortMaster 向け1デッキDJプレイヤー。

## 新機能・改善
- プレイリスト対応（music/playlists/*.m3u8、作成・追加・削除・並べ替え）
- SETTINGS PAGE（Function + Start）と安全なQuit
- AIFF/AIF対応
- Club Sound Tuner（常時5バンドPEQ、プリセット、リファレンス信号）
- キーマップ変更ツール（デッキ操作37件を再割り当て可能）
- DAC Keep Alive（OFF/LOW/HIGH、曲頭の欠け対策）
- Master TempoをSignalsmith Stretchへ移行、MT OFFはsinc補間、TPDFディザ
- タップクオンタイズ（タップ位置を打点へ吸着）
- 最初のビートへ戻る（Function + Select）
- Phase 0実機計測（perf.log）
- 音質Phase 1〜6: float sinc SRC、連続テンポ、トランジェント層、
  マルチレゾリューション（任意）、キーシフト±6半音、
  トゥルーピークリミッタ、24bit出力（対応DAC時）
- 左スティック: アナログピッチベンド（左右）／テンポフェーダー（上下）
- UI改善: REMAIN/ELAPSED色分け、ステータスチップ拡大、
  未設定ホットキューを暗く表示、設定画面スクロール化、
  ブラウザ検索タブを上部へ、表記を英語化
- レイテンシー: オーディオバッファ128サンプル、シーク遅延ログ

## インストール
BrickDJP.zipをPortMasterフォルダに展開してください。曲は brickdjp/music/ へ。
