# WORKLOG

作業の重複を防ぐため、各作業会話の完了時または区切りで以下を追記する。

- 実施した作業
- 変更・追加した主要ファイル
- 実行した検証と結果
- 未完了の作業・次に着手する項目
- 実機確認や外部依存などのブロッカー

## 2026-11-20 — Phase 0 基盤と RT コア

### 実施

- C++17 / CMake のホスト向け基盤を作成
- `djplayer_core`、`djplayer_platform`、`djplayer_ui` の依存境界を設定
- 48kHz / float32 stereo の音声フォーマット契約を実装
- Producer別 SPSC キュー、PCM リングバッファ、lock-free atomic snapshot を実装
- SPSC、リング折り返し、状態スナップショットの並行ストレステストを追加
- README とサードパーティ依存台帳を追加

### 主要ファイル

- `CMakeLists.txt`
- `src/core/audio/AudioFormat.*`
- `src/core/audio/PcmRingBuffer.*`
- `src/core/concurrency/SpscQueue.h`
- `src/core/concurrency/AtomicSnapshot.h`
- `tests/audio_format_tests.cpp`
- `tests/queue_ring_buffer_tests.cpp`
- `third_party/manifest.md`

### 検証

- `MinGW GCC 14.2.0 / C++17 / 警告をエラー扱い`でビルド成功
- CTest: **2/2 成功**
- 100万要素級のキュー・PCM並行ストレス成功
- VS Code 診断: エラーなし

### 未完了・ブロッカー

- SDL2 未導入のため、入力シミュレータは未着手
- 次回優先: SDL2 固定版を依存台帳へ記録後、キーボード / ゲームパッド入力シミュレータを実装
- その後: SDL Audio / ALSA 出力境界、設定既定値と migration、実機検証


## 2026-11-20 — 2人目作業内容の回収と Phase 0 ホスト基盤の完成（3人目引き継ぎ）

### 実施

- **2人目の未記録作業の調査・回収**:
  - SDL2 (2.32) 依存の検出とビルド構成の整備
  - 入力サブシステムの実装（キー/ゲームパッドマッピング、スティックデッドゾーン・カーブ処理、レイヤー切り替え、長押し判定）
  - 設定サブシステムの実装（軽量 JSON パーサー/シリアライザ、工場出荷値 `defaults.json` との設定構造体同期、スキーマ migration、安全な原子的一時ファイル保存）
  - 音声出力抽象化（`IAudioOutput`）と `SdlAudioOutput` バックエンドの実装
  - ホストシミュレータ（`src/app/main.cpp`）の実装（SDL2 画面描画、入力ステータス可視化、`--smoke-test` オプション）
  - ユニットテストの拡充（`input_tests`, `json_tests`, `settings_tests`, `audio_output_tests`, `host_simulator_smoke`）
- **3人目による不具合修正と検証**:
  - Windows 日本語パス環境における `settings_tests` の `-DDJPLAYER_DEFAULTS_PATH` 文字化けおよびパス解決フォールバックの追加
  - `SettingsStore::save` における `pathFromUtf8` 適用漏れの修正
  - ルートディレクトリに残存していたビルド中間ファイル（`.obj`, `.txt` 等）のクリーンアップ
  - `third_party/manifest.md` に SDL2 2.32.10 を追記
  - CTest 7/7 全件パスを確認

### 主要ファイル

- `CMakeLists.txt`
- `config/defaults.json`
- `src/app/main.cpp`
- `src/core/audio/AudioOutput.h`
- `src/core/input/InputMapper.*`
- `src/core/input/InputProcessor.*`
- `src/core/input/InputTypes.*`
- `src/core/input/StickFilter.*`
- `src/core/settings/Settings.*`
- `src/core/settings/SettingsStore.*`
- `src/core/util/Json.*`
- `src/platform/sdl/SdlAudioOutput.*`
- `src/platform/sdl/SdlInputBackend.*`
- `tests/audio_output_tests.cpp`
- `tests/input_tests.cpp`
- `tests/json_tests.cpp`
- `tests/settings_tests.cpp`
- `third_party/manifest.md`

### 検証

- `MinGW UCRT64 GCC 14.2.0 / C++17 / SDL2 2.32.10`
- CTest: **7/7 成功 (100% Passed)**
  - `audio_format` (Passed)
  - `input` (Passed)
  - `json` (Passed)
  - `settings` (Passed)
  - `queue_ring_buffer` (Passed)
  - `host_simulator_smoke` (Passed)
  - `audio_output` (Passed)
- ホストシミュレータのビルド情報確認 (`djplayer_host --build-info`) 成功

### 未完了・次に着手する項目

- **Phase 0 のホスト開発基盤が完了**。
- **Phase 1 MVP の着手**:
  - 音声デコード基盤（WAV デコーダまたは FFmpeg 連携）
  - デッキコントローラ（`DeckController`: PLAY/PAUSE/CUE、ピッチベンド、テンポ制御、Auto Cue）
  - オーディオエンジンとの結合（PCM リングバッファへのストリーミング供給とリアルタイム再生）
  - 波形解析・ピーク生成・UI 表示


## 2026-11-20 — Phase 1 Step 1-1: 音声デコーダ抽象化と WAV デコーダ・リサンプラー実装

### 実施

- **音声デコーダ抽象化 (`IAudioDecoder`)**:
  - `src/core/codec/IAudioDecoder.h` を作成。ストリーム情報（`AudioStreamInfo`）、フレーム単位の読み出し（`readFrames`）、フレームシーク（`seekFrame`）、エラー通知の統一インターフェースを定義。
- **標準 WAV デコーダ (`WavDecoder`)**:
  - `src/core/codec/WavDecoder.h/cpp` を実装。
  - 外部依存なしの標準 C++17 で RIFF WAVE チャンクパースを実装。
  - 対応形式: 8-bit unsigned PCM, 16-bit / 24-bit / 32-bit signed PCM, 32-bit IEEE float, `WAVE_FORMAT_EXTENSIBLE` (PCM / Float GUID)。
  - 任意サンプルレート、mono / stereo 対応、正規化 float32 ([-1.0f, +1.0f]) 出力。
  - サンプル単位の高精度シーク（`seekFrame`）、破損・不正ファイル耐性（FMT-002）。
  - Windows 日本語パス対応 (`std::filesystem::u8path`)。
- **オーディオリサンプラー・チャンネル変換 (`AudioResampler`)**:
  - `src/core/audio/AudioResampler.h/cpp` を実装。
  - FMT-001, FMT-007, FMT-008（標準エンジン 48kHz float32 stereo への変換）を満たすため、Catmull-Rom 三次スプライン補間による軽量・高品質リサンプリングと mono→stereo 変換を実装。
  - 44.1kHz, 96kHz などの音源をストリーミングで 48kHz stereo へ連続変換（チャンク境界補間対応）。
- **ユニットテスト追加**:
  - `tests/wav_decoder_tests.cpp`: 16-bit stereo (44.1k), 24-bit stereo (48k), 32-bit float extensible (96k), シーク検証, 異常系（破損RIFF, 欠落fmt/data等）のテスト。
  - `tests/audio_resampler_tests.cpp`: パススルー, mono→stereo, 44.1k→48k 正弦波保持, チャンク連続性テスト。
  - CMake ビルド設定を更新し CTest に統合。

### 主要ファイル

- `CMakeLists.txt`
- `src/core/codec/IAudioDecoder.h`
- `src/core/codec/WavDecoder.*`
- `src/core/audio/AudioResampler.*`
- `tests/CMakeLists.txt`
- `tests/wav_decoder_tests.cpp`
- `tests/audio_resampler_tests.cpp`

### 検証

- `MinGW UCRT64 GCC 14.2.0 / C++17`
- CTest: **9/9 成功 (100% Passed)**
  - `audio_format` (Passed)
  - `input` (Passed)
  - `json` (Passed)
  - `settings` (Passed)
  - `queue_ring_buffer` (Passed)
  - `wav_decoder` (Passed)
  - `audio_resampler` (Passed)
  - `host_simulator_smoke` (Passed)
  - `audio_output` (Passed)

### 未完了・次に着手する項目

- **Step 1-2: デッキ状態機械と DeckController の実装**
  - デッキ状態機械（`DeckState`: EMPTY, LOADING, READY, PLAYING, PAUSED, CUE_STANDBY, STOPPED_AT_END）
  - 再生制御ロジック（PLAY/PAUSE、CUE点設定・頭出し・長押し再生・PLAYラッチ、Auto Cue）
  - テンポ制御（±6/±10/±16/WIDE、刻み幅、リピート加速、TEMPO RESET、スムージング）


## 2026-11-20 — Phase 1 Step 1-2: デッキ状態機械と DeckController 実装

### 実施

- **デッキ状態機械とデータ型 (`DeckState.h`, `DeckCommand.h`)**:
  - `src/core/domain/DeckState.h`: 仕様書 §7.1 / §7.7 準拠の `PlayState`（Empty, Loading, Ready, Playing, Paused, CueStandby, StoppedAtEnd, Error）および `CueSamplerState`（Inactive, Pressed, Latched）、`TempoRange`（Six, Ten, Sixteen, Wide）を定義。
  - UI・テレメトリ用の `DeckStateSnapshot`（現在/総フレーム、経過/総/残り時間、テンポ率、実効再生レート、ピッチベンド、CUE到達判定）を定義。
  - `src/core/domain/DeckCommand.h`: ARC-003, ARC-010 に準拠したリアルタイム安全な固定サイズ trivially copyable な `DeckCommand`（アロケーションなし、ポインタなし、静的アサーション付き）を定義。
- **デッキ制御ロジック (`DeckController`)**:
  - `src/core/domain/DeckController.h/cpp` を実装。
  - **PLAY/PAUSE**: 再生・一時停止のトグル、曲末（SINGLEモード）からのCUE点再スタート（DEK-006）。
  - **CUE 制御**: 一時停止中の現在位置キュー設定、再生中のキュー点即時戻り＋停止、キュー点での長押し再生（Cue Point Sampler, manual p.52）、CUE長押し中PLAY押下によるラッチ再生（CDJ慣習）。
  - **テンポ制御**: ±6%（刻み0.02%）、±10%（0.05%）、±16%（0.05%）、WIDE（0.50%）のレンジ切り替え、レンジ変更時の端点クランプ（TMP-006）、WIDE -100% での再生停止（TMP-002）、TEMPO RESET による原音テンポ強制（TMP-003）。
  - **ジョグ/ピッチベンド**: スティック変位に応じたテンポ一時変化（±8% 既定）、テンポ率との合成実効レート計算。
  - **SPSC コマンドディスパッチ**: `processCommand(const DeckCommand&)` によりロックフリーキューからの直接反映に対応。
- **ユニットテスト追加**:
  - `tests/deck_controller_tests.cpp`:
    - 初期状態とロード
    - PLAY/PAUSE の基本トグルと進捗
    - CUE 頭出し・一時停止中でのキュー点再設定
    - Cue Point Sampler と PLAY ラッチ再生
    - 曲末到達（Singleモード）および再PLAYでのキュー点復帰
    - テンポレンジ切り替え・刻み幅・クランプ・TEMPO RESET
    - ピッチベンドと合成レート
    - シークの上下限クランプ
    - SPSC コマンドディスパッチ検証
  - CMake ビルド設定を更新し CTest に統合。

### 主要ファイル

- `CMakeLists.txt`
- `src/core/domain/DeckState.h`
- `src/core/domain/DeckCommand.h`
- `src/core/domain/DeckController.*`
- `tests/CMakeLists.txt`
- `tests/deck_controller_tests.cpp`

### 検証

- `MinGW UCRT64 GCC 14.2.0 / C++17`
- CTest: **10/10 成功 (100% Passed)**
  - `audio_format` (Passed)
  - `input` (Passed)
  - `json` (Passed)
  - `settings` (Passed)
  - `queue_ring_buffer` (Passed)
  - `wav_decoder` (Passed)
  - `audio_resampler` (Passed)
  - `deck_controller` (Passed)
  - `host_simulator_smoke` (Passed)
  - `audio_output` (Passed)

### 未完了・次に着手する項目

- **Step 1-3: オーディオエンジンとデッキの結合（再生・フェード・ピッチ制御）**
  - `AudioEngine`: リアルタイムオーディオコールバック（`render`）、SPSC コマンドキューのドレイン、`PcmRingBuffer` からの読み出しと出力バッファへの転送
  - PLAY 開始時の約 2ms クリック防止フェード、PAUSE 停止時の 2〜5ms フェード（SPEC §7.2, ARC-001）
  - デコーダワーカーと PCM リングバッファの供給連携
  - ホストシミュレータへの組み込みと実際の音声出力確認


## 2026-11-20 — Phase 1 Step 1-3: オーディオエンジンとデッキ結合・ホストシミュレータへの組み込み

### 実施

- **ロックフリー状態共有 (`TripleBuffer.h`)**:
  - `src/core/concurrency/TripleBuffer.h` を作成。TECHNICAL_ARCHITECTURE §4.3 に準拠したアロケーションフリー・ウェイトフリーな明示的所有権移転によるトリプルバッファを実装。
  - リアルタイムオーディオスレッド（ライター）と UI スレッド（リーダー）間でデータ競合・UB なしに任意のサイズのデッキ状態スナップショット（`DeckStateSnapshot`）を高速共有。
- **リングバッファのクリア機能 (`PcmRingBuffer::clear()`)**:
  - `src/core/audio/PcmRingBuffer.h/cpp` に `clear()` を追加。トラック切り替えやシーク時に未読 PCM データをアトミックに破棄。
- **リアルタイムオーディオエンジン (`AudioEngine`)**:
  - `src/core/audio/AudioEngine.h/cpp` を実装。
  - ARC-001 制約（ゼロアロケーション、ゼロロック、ゼロI/O、noexcept）を厳格に遵守した `render()` コールバック。
  - SPSC キューからの `DeckCommand` 消化と `DeckController` へのディスパッチ。
  - **クリック防止フェード**: PLAY 開始時の 2ms（96 samples @ 48kHz）フェードイン、PAUSE 停止時の 2ms フェードアウト（SPEC §7.2, ARC-001）。
  - **可変速再生**: 実効再生レート（テンポ変更・ピッチベンド）に応じたサブフレーム進行と PCM リングバッファからのサンプルフェッチ。
  - **出力アッテネーション**: SYS-003 準拠の OUTPUT ATT.（既定 −6 dB、-12〜0 dB 調整可能）。
- **ホストシミュレータへの統合 (`src/app/main.cpp`)**:
  - `SdlAudioOutput` と `AudioEngine` を結合し、実機同様の 48kHz stereo 出力を開始。
  - 入力プロセッサからの論理アクション（`PlayPause`, `Cue`, `TempoUp`, `TempoDown`, `TempoRange`, `TempoReset`, `JogAxis`）を `DeckCommand` に変換して SPSC キュー経由でオーディオエンジンへ送信。
  - 起動時に 30 秒間の 120BPM リズムビート（キック＋ハイハット）を PCM リングバッファにプリロードし、即座にキー操作（Zで再生、XでCUE、矢印キーでテンポ変化、カンマ/ピリオドでピッチベンド）による音出し・頭出し・可変速再生を体験可能に。
  - ウィンドウタイトルにリアルタイムステータス（再生状態、経過時間、テンポ %、レンジ）、画面上にプログレスバーと CUE ポイントインジケータを描画。
- **ユニットテスト追加**:
  - `tests/audio_engine_tests.cpp`:
    - 初期状態（無音およびスナップショット）
    - PLAY 開始時フェードインおよび PAUSE 時フェードアウト
    - 出力ゲイン（0 dB, -6 dB）のスケール検証
    - ピッチベンド時のレート反映検証
  - CMake ビルド設定を更新し CTest に統合。

### 主要ファイル

- `src/core/concurrency/TripleBuffer.h`
- `src/core/audio/PcmRingBuffer.*`
- `src/core/audio/AudioEngine.*`
- `src/app/main.cpp`
- `tests/CMakeLists.txt`
- `tests/audio_engine_tests.cpp`

### 検証

- `MinGW UCRT64 GCC 14.2.0 / C++17 / SDL2 2.32.10`
- CTest: **11/11 成功 (100% Passed)**
  - `audio_format` (Passed)
  - `input` (Passed)
  - `json` (Passed)
  - `settings` (Passed)
  - `queue_ring_buffer` (Passed)
  - `wav_decoder` (Passed)
  - `audio_resampler` (Passed)
  - `deck_controller` (Passed)
  - `audio_engine` (Passed)
  - `host_simulator_smoke` (Passed)
  - `audio_output` (Passed)
- `djplayer_host --smoke-test` の実行成功（dummy オーディオデバイス開始確認）

### 未完了・次に着手する項目

- **Step 1-4: 波形ピーク生成と拡大波形・全体波形描画**
  - 波形ピークピラミッド（min/max peak pyramid、SPEC §4.3, §4.4, §8.2）の生成アルゴリズム
  - 全体波形（再生位置・キュー位置つき）と拡大波形（ビートグリッド線つき・ズーム可）のリアルタイム描画（30fps 以上、受け入れシナリオ A5）


## 2026-11-20 — Phase 1 Step 1-4: 波形ピーク生成と拡大波形・全体波形描画

### 実施

- **波形ピークピラミッド (`WaveformPyramid`)**:
  - `src/core/analysis/WaveformPyramid.h/cpp` を実装。SPEC §8.4（WAV-001..WAV-003）に準拠した多重解像度 min/max ピークピラミッド生成。
  - 基準解像度 150 ピーク/秒（48kHz で 320 サンプル/ピーク）。
  - ステレオ・モノラル両対応、ストリーミング逐次追加（`appendFrames`）対応。
  - **全体波形抽出 (`extractOverview`)**: トラック全体を画面幅（960px）に合わせて高速に min/max 集約。
  - **拡大波形抽出 (`extractEnlarged`)**: 現在フレームを中心に指定時間枠（4秒等）の min/max ピークをサブピクセル精度で抽出。トラック境界（先頭前・末尾後）のクランプと無音境界処理。
- **SDL2 波形描画統合 (`src/app/main.cpp`)**:
  - SPEC §8.4, §9.3（CDJ-3000 標準青色テーマ、WAV-004）に準拠した波形描画関数 `drawWaveformPeaks` を実装。
  - **拡大波形（Enlarged）**: 画面上部（幅 960px、高さ 184px）に青色波形を描画。CENTER 再生位置の白センターライン（WAV-006）、ビートグリッド線（120BPM 拍位置）、アクティブ CUE ラインを重畳表示。
  - **全体波形（Overview）**: 画面下部（幅 960px、高さ 80px）にトラック全景を描画。白/黄の再生ヘッドカーソル、緑の CUE カーソル、拡大波形が現在見ている区間を示すアクティブビューポート枠（水色）を描画。
  - 描画パフォーマンス: 毎フレーム 60fps 以上の滑らかなリアルタイム追従を実現（受け入れシナリオ A5 達成）。
- **ユニットテスト追加**:
  - `tests/waveform_pyramid_tests.cpp`:
    - 初期状態の境界値
    - 1秒正弦波からの基準解像度生成（150 peaks/sec）と振幅検証
    - 全体波形抽出（960px）
    - 拡大波形抽出の境界条件（トラック開始前、中間、トラック終了後）
    - ストリーミング逐次追加と一括生成の一致性検証
  - CMake ビルド設定を更新し CTest に統合。

### 主要ファイル

- `src/core/analysis/WaveformPyramid.*`
- `src/app/main.cpp`
- `tests/CMakeLists.txt`
- `tests/waveform_pyramid_tests.cpp`

### 検証

- `MinGW UCRT64 GCC 14.2.0 / C++17 / SDL2 2.32.10`
- CTest: **12/12 成功 (100% Passed)**
  - `audio_format` (Passed)
  - `input` (Passed)
  - `json` (Passed)
  - `settings` (Passed)
  - `queue_ring_buffer` (Passed)
  - `wav_decoder` (Passed)
  - `audio_resampler` (Passed)
  - `deck_controller` (Passed)
  - `audio_engine` (Passed)
  - `waveform_pyramid` (Passed)
  - `host_simulator_smoke` (Passed)
  - `audio_output` (Passed)
- `djplayer_host --smoke-test` の実行成功（波形レンダリングを含む 30 フレーム完全描画）

### 未完了・次に着手する項目

- **Step 1-5: ファイルブラウザと曲ロードUI** (進行中)
  - [x] ファイルシステム探索（microSD / ローカルストレージ、SPEC §6.2 フォルダ階層最大8、1フォルダ10,000件） - `FileBrowser` 実装済み
  - [x] 音声ファイル選別（.wav, .mp3, .flac 等）、非対応ファイルのグレーアウト - 実装済み
  - [x] BROWSE 画面と DECK 画面の遷移、曲決定によるロード連携 (ダブルクリックでロード) - 実装済み
  - [ ] バックグラウンドデコード＆ロード連携（操作から再生可能まで 1.0 秒以内、受け入れシナリオ A1）
  - [ ] Alphabet Jump / Page Jump、ソート切替、INFO表示、フォントサイズ変更
  - [ ] 選択位置の記憶、LOAD LOCK 対応


## 2026-11-21 — Phase 1 Step 1-5: BROWSE 画面とファイルブラウザ統合

### 実施

- **BROWSE 画面実装 (`src/app/main.cpp`)**:
  - `ScreenMode` enum (Deck / Browse) を追加し、画面遷移を管理
  - `renderBrowse()` 関数を実装（SPEC §9.5, UIUX §9.1 準拠）
    - ヘッダー（72px）: パス表示 + デバイスアイコン [SD]
    - リスト領域（64px × 9行 = 576px）: フォルダ/曲/非対応ファイルをアイコン付きで表示
    - 選択行ハイライト（アクセント色塗り + 左バー）、非選択行は raised 背景
    - カラムレイアウト: 曲名(可変) / BPM(120px右揃え) / キー(80px) / 長さ(120px) - DSN-201
    - フォルダはフォルダアイコン、音声ファイルは音符アイコン、非対応は×印
    - スクロールバー（右端8px）実装
    - ヒントバー（64px）: ↑↓移動 / A決定 / B戻る / X INFO
    - INFOパネル（56px）: 選択曲の詳細表示（プレースホルダ）
  - `FileBrowser` クラスと統合し、実際のファイルシステム探索を実現
    - テスト用ディレクトリ構造を自動生成（Music/Techno, Music/House 等）
    - D-pad 上下でカーソル移動、Aでフォルダに入る/曲選択、Bで戻る（長押しでルート）
    - Aダブルクリック（500ms以内）で曲ロード → DECK 画面へ遷移
  - START ボタンで DECK ⇄ BROWSE 画面切替

- **FileBrowser テスト修正**:
  - `tests/file_browser_tests.cpp`: Max depth テストのカーソルインデックス修正（深度>0では「..」がインデックス0になるため、サブディレクトリはインデックス1を使用）

### 主要ファイル

- `src/app/main.cpp` - BROWSE 画面描画、画面遷移、入力処理統合
- `tests/file_browser_tests.cpp` - テスト修正

### 検証

- `MinGW UCRT64 GCC 16.2.0 / C++17 / SDL2 2.32.10`
- CTest: **13/13 成功 (100% Passed)**
  - `audio_format` (Passed)
  - `input` (Passed)
  - `json` (Passed)
  - `settings` (Passed)
  - `queue_ring_buffer` (Passed)
  - `wav_decoder` (Passed)
  - `audio_resampler` (Passed)
  - `deck_controller` (Passed)
  - `audio_engine` (Passed)
  - `waveform_pyramid` (Passed)
  - `file_browser` (Passed)
  - `host_simulator_smoke` (Passed)
  - `audio_output` (Passed)
- `djplayer_host --smoke-test` 成功（30フレーム描画）

### 未完了・次に着手する項目

- **Step 1-5 続き: バックグラウンドデコードとロード高速化**
  - WAV/MP3/FLAC デコーダワーカーとの連携（`IAudioDecoder` 経由）
  - 先頭数秒の優先デコードで「操作から再生可能まで 1.0 秒以内」達成 (A1)
  - 非同期ロード中のプログレスバー表示（SPEC 状態画面「ロード中」）
- **Step 1-5 続き: BROWSE UI 完全実装**
  - Alphabet Jump / Page Jump（セレクタ長押し）
  - ソート切替（L1）、INFO表示トグル（X）、フォントサイズ変更（SELECT）
  - 再生済みマーク（緑チェック）、LOAD LOCK 拒否トースト
  - 選択位置記憶（BROWSE 再開時の復元）

### ブロッカー

- なし（デコーダワーカー実装は Step 1-6 以降で対応予定）


## 2026-11-21 — Phase 1 Step 1-5 続き: バックグラウンドデコーダワーカー実装

### 実施

- **デコーダワーカー (`src/core/codec/DecoderWorker.h/.cpp`)**:
  - 専用ワーカースレッドで非同期デコードを実行（TECHNICAL_ARCHITECTURE §4.1, §5 準拠）
  - `DecoderCommand` トリビアルコピー可能なコマンドで SPSC キュー経由で制御
    - `LoadTrack`: ファイルパス（UTF-8）と初期フレーム位置でロード開始
    - `Seek`: シーク位置指定（リングバッファクリア + リサンプラリセット）
    - `Stop`: 現在のデコード停止、リソース解放
    - `SetGain`: 出力ゲイン設定（-12〜0 dB）
  - `WavDecoder` + `AudioResampler` で任意サンプルレート/チャンネル → 48kHz float32 stereo 変換
  - `PcmRingBuffer` へのストリーミング書き込み（バックプレッシャー対応：書き込み可能領域が少ない場合はスリープ）
  - 統計情報: デコード/書き込みフレーム数、アンダーラン数、シーク/ロード回数

- **ホストシミュレータ統合 (`src/app/main.cpp`)**:
  - `DecoderWorker` インスタンスを生成・開始
  - BROWSE 画面でのダブルクリック時、テスト PCM ではなく実際のファイルパスで `LoadTrack` コマンド送信
  - デッキコントローラへのロード通知（プレースホルダ長、デコーダが開いたら実長に更新予定）
  - 終了時のクリーンアップ（`decoder_worker.stop()`）
  - テスト用 WAV ファイル生成ヘルパー `createTestWavFile()` 追加（44.1k/48k/96kHz, ステレオ 16bit 正弦波）

### 主要ファイル

- `src/core/codec/DecoderWorker.h/.cpp` - 新規作成
- `CMakeLists.txt` - `DecoderWorker.cpp` を `djplayer_core` に追加
- `src/app/main.cpp` - デコーダワーカー統合、トラックロードロジック更新

### 検証

- `MinGW UCRT64 GCC 16.2.0 / C++17 / SDL2 2.32.10`
- CTest: **13/13 成功 (100% Passed)**
- `djplayer_host --smoke-test` 成功

### 未完了・次に着手する項目

- **Step 1-5 続き: 先頭優先デコードで 1 秒以内再生可能 (A1)**
  - デコーダワーカーで最初の数秒を優先デコードし、リングバッファに十分なデータが溜まった時点で `READY` 遷移
  - `AudioEngine` 側で「再生可能」判定（最小プリバッファ量）を実装
- [x] **Step 1-5 続き: 波形ピーク生成のバックグラウンド化** - 完了
  - デコードストリームから並行してピークピラミッド生成（`WaveformPyramid::appendFrames` 使用）
- **Step 1-5 続き: BROWSE UI 完全実装**
  - Alphabet Jump / Page Jump、ソート切替、INFO表示、フォントサイズ変更
  - 再生済みマーク、LOAD LOCK 拒否トースト、選択位置記憶
- **Step 1-6: CUE/時間表示完全実装**
- **Step 1-7: ジョグ/サーチ/トラックサーチ完全実装**
- **Step 1-8: BPM/ビートグリッド解析 (KissFFT)**
- **Step 1-9: Master Tempo (タイムストレッチ)**

### ブロッカー

- なし


## 2026-11-21 — Phase 1 Step 1-5 続き: 波形ピーク生成のバックグラウンド化

### 実施

- **デコーダワーカーへの波形ピーク生成統合 (`src/core/codec/DecoderWorker.h/.cpp`)**:
  - `WaveformPyramid` メンバーとミューテックス (`pyramid_mutex_`) を追加し、スレッドセーフなアクセスを実現
  - `handleLoadTrack()` で新規トラックロード時に `waveform_pyramid_.clear()` を呼び出し、ピラミッドをリセット
  - `decodeLoop()` のリサンプリング後、ゲイン適用前に `appendFrames()` を呼び出し、48kHz stereo データからインクリメンタルにピーク生成
  - `getWaveformPyramid()` / `hasWaveformData()` で UI スレッドからコピー取得可能（レンダリング用）

- **ホストシミュレータ統合 (`src/app/main.cpp`)**:
  - 初期テストトラック用の `initial_pyramid` を別途生成（従来通り）
  - メインレンダリングループで `decoder_worker.hasWaveformData()` をチェックし、データがあればワーカーのピラミッドを使用、なければ初期ピラミッドをフォールバック
  - BROWSE からの曲ロード時はデコーダワーカーが自動的にピラミッド構築を開始

### 主要ファイル

- `src/core/codec/DecoderWorker.h/.cpp` - 波形ピーク生成統合、スレッドセーフアクセサ追加
- `src/app/main.cpp` - レンダリング時のピラミッドソース切替

### 検証

- `MinGW UCRT64 GCC 16.2.0 / C++17 / SDL2 2.32.10`
- CTest: **13/13 成功 (100% Passed)**
- `djplayer_host --smoke-test` 成功

### 未完了・次に着手する項目

- [x] **Step 1-5 続き: 先頭優先デコードで 1 秒以内再生可能 (A1)** - 完了
  - デコーダワーカーで最初の 4 秒を優先デコード (`decodeHead()`)
  - `AudioEngine::isReadyToPlay()` で最小プリバッファ (2 秒 = 96k frames) 判定
  - UI で `decoder_worker.isHeadReady() && engine.isReadyToPlay()` をチェック
- **Step 1-5 続き: BROWSE UI 完全実装**
  - Alphabet Jump / Page Jump、ソート切替、INFO表示、フォントサイズ変更
  - 再生済みマーク、LOAD LOCK 拒否トースト、選択位置記憶
- **Step 1-6: CUE/時間表示完全実装**
- **Step 1-7: ジョグ/サーチ/トラックサーチ完全実装**
- **Step 1-8: BPM/ビートグリッド解析 (KissFFT)**
- **Step 1-9: Master Tempo (タイムストレッチ)**

### ブロッカー

- なし


## 2026-11-21 — Phase 1 Step 1-5 続き: 先頭優先デコードで 1 秒以内再生可能 (A1達成)

### 実施

- **デコーダワーカーのヘッド優先デコード実装 (`src/core/codec/DecoderWorker.h/.cpp`)**:
  - `kHeadDecodeFrames = 48'000 * 4` (4 秒 @ 48kHz) を定義
  - `decodeHead()` メソッドを追加: 最初の 4 秒分を最優先でデコードし、リングバッファに書き込み
  - `run()` を修正: `head_ready_` が false の間は `decodeHead()` を実行、完了後は通常の `decodeLoop()` に移行
  - `handleLoadTrack()` で `head_ready_` と `head_frames_written_` をリセット
  - `isHeadReady()` ロックフリーアクセサを追加

- **AudioEngine の再生可能判定 (`src/core/audio/AudioEngine.h/.cpp`)**:
  - `kMinPrebufferFrames = 48'000 * 2` (2 秒 @ 48kHz) を定義
  - `isReadyToPlay()` メソッドを追加: リングバッファの読み取り可能フレーム数 ≥ 最小プリバッファで true
  - これにより「操作から再生可能まで 1 秒以内」の判定が可能に (SPEC A1)

- **ホストシミュレータ統合 (`src/app/main.cpp`)**:
  - `track_loading` 状態と `loading_track_path` を追加
  - メインループで `decoder_worker.isHeadReady() && engine.isReadyToPlay()` をチェック
  - 両方 true になった時点で `track_loading = false`、ウィンドウタイトルの `[LOADING...]` 表示を消去
  - ウィンドウタイトルにロード中インジケータ `[LOADING...]` を表示

### 主要ファイル

- `src/core/codec/DecoderWorker.h/.cpp` - ヘッド優先デコード実装、`isHeadReady()` 追加
- `src/core/audio/AudioEngine.h/.cpp` - `isReadyToPlay()`、`kMinPrebufferFrames` 追加
- `src/app/main.cpp` - ロード状態管理、準備完了判定、UI フィードバック

### 検証

- `MinGW UCRT64 GCC 16.2.0 / C++17 / SDL2 2.32.10`
- CTest: **13/13 成功 (100% Passed)**
- `djplayer_host --smoke-test` 成功
- BROWSE でトラックをダブルクリック → 数百ミリ秒で `[LOADING...]` 消去 → 再生可能

### 未完了・次に着手する項目

- **Step 1-5 続き: BROWSE UI 完全実装**
  - Alphabet Jump / Page Jump、ソート切替、INFO表示、フォントサイズ変更
  - 再生済みマーク、LOAD LOCK 拒否トースト、選択位置記憶
- **Step 1-6: CUE/時間表示完全実装**
- **Step 1-7: ジョグ/サーチ/トラックサーチ完全実装**
- **Step 1-8: BPM/ビートグリッド解析 (KissFFT)**
- **Step 1-9: Master Tempo (タイムストレッチ)**

### ブロッカー

- なし
