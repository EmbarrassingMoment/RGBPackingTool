[English](API.md)

# TextureChannelPacker API ドキュメント

このドキュメントでは、内部アーキテクチャの理解、機能の拡張、プロジェクトへの貢献を希望する開発者向けに、`TextureChannelPacker` モジュールの技術的な詳細を解説します。

## 概要

**TextureChannelPacker** は、個々のグレースケールまたはカラーテクスチャ (赤、緑、青、アルファ) を単一の RGBA テクスチャアセットにパッキングするための Slate ベースの UI ツールを提供する、エディタ専用のプラグインモジュールです。v1.8.0 からは逆の操作にも対応しており、**アンパック** タブでパック済みテクスチャをチャンネルごとのグレースケールアセットに分解できます。

### 主な機能
- **エディタ統合**: レベルエディタの「ツール (Tools)」メニューに統合されています。
- **スレッドセーフ**: 明示的なデータの抽出と再構築の手順を使用し、ゲームスレッド上で `UTexture2D` リソースを安全に扱います。
- **並列処理**: `ParallelFor` を使用して、テクスチャチャンネルの処理とリサイズを並行して行います。
- **スマート命名機能**: 入力アセットに基づいて出力ファイル名を自動生成します。
- **パック / アンパックモード**: ドックタブ上部のセグメンテッドコントロールで2つのワークフローを切り替えます（`SWidgetSwitcher`）。

## モジュールアーキテクチャ

モジュールの主要クラスは `FTextureChannelPackerModule`（`IModuleInterface` を継承）で、ドックタブとパックワークフローを所有します。アンパックワークフローは別クラス `FTextureChannelUnpacker` として実装され、モジュール起動時にインスタンス化されます。両ワークフローで共有される処理コードは `TextureChannelPackerUtils` 名前空間にあります。

*   **ソースパス**: `Plugins/TextureChannelPacker/Source/TextureChannelPacker/`
*   **ヘッダー**: `Public/TextureChannelPacker.h`
*   **実装**: `Private/TextureChannelPacker.cpp`
*   **共有ユーティリティ**: `Private/TextureChannelPackerShared.h` / `.cpp`（名前空間 `TextureChannelPackerUtils`）
*   **アンパックタブ**: `Private/TextureChannelUnpacker.h` / `.cpp`（クラス `FTextureChannelUnpacker`）
*   **処理コア**: `Private/TextureChannelPackerCore.h` / `.cpp`（名前空間 `TextureChannelPackerCore`）— UI に依存しないパック / アンパック、命名、圧縮設定、プリセットの保存
*   **リクエスト / 結果の型**: `Public/TextureChannelPackerTypes.h`（リフレクション対応の `USTRUCT` / `UENUM`）
*   **関数ライブラリ**: `Public/TextureChannelPackerLibrary.h`（クラス `UTextureChannelPackerLibrary`。Blueprint / Python / Remote Control 用）
*   **Commandlet**: `Private/TextureChannelPackerCommandlet.h` / `.cpp`（クラス `UTextureChannelPackerCommandlet`、`-run=TextureChannelPacker`）

### レイヤー構成

```
 Slate UI（パック / アンパックタブ）   UTextureChannelPackerLibrary   UTextureChannelPackerCommandlet
   ダイアログ・通知                      （Blueprint / Python /         （JSON ジョブ -> JSON 結果）
            \                             Remote Control）                    /
             \                                 |                             /
              +------------ TextureChannelPackerCore::Pack / Unpack --------+
                              （ダイアログなし。FChannelPackerResult を返す）
                                                |
                              TextureChannelPackerUtils（サンプリング、リサイズ）
```

UI は確認ダイアログと通知を従来どおり担当し、そのうえで `OverwritePolicy = Overwrite`、`bSave = false`（保存はユーザーが行う）、キャンセル可能な進捗ダイアログ付きでコアを呼び出します。ヘッドレスの呼び出し側は既定値（`Fail`、`bSave = true`、ダイアログなし）を使います。呼び出し側向けの API は [ヘッドレス実行](../RGBPackingTool/Plugins/TextureChannelPacker/Docs/Headless.ja.md) を参照してください。

### パブリックインターフェース

モジュールは主にエディタ UI を介して利用されるため、パブリックインターフェースは最小限です。

```cpp
class FTextureChannelPackerModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
    virtual void ShutdownModule() override;
};
```

- `StartupModule`: "TextureChannelPacker" タブスポーナーを登録し、「ツール」メニューを拡張します。
- `ShutdownModule`: タブスポーナーの登録を解除し、メニューの拡張をクリーンアップします。

## 内部実装

### コアクラス: `FTextureChannelPackerModule`

このクラスは UI の状態を管理し、入力テクスチャへの参照を保持し、パッキングロジックを実行します。

#### 主要メソッド

*   **`OnSpawnPluginTab`**: メインの Slate UI を構築します。
*   **`CreateChannelInputSlot`**: 各チャンネル入力用の一貫した UI ウィジェット (ラベル + オブジェクトピッカー) を作成するヘルパーメソッドです。
*   **`OnGenerateClicked`**: 生成をトリガーする前にユーザー入力を検証します (例: 少なくとも1つのテクスチャが選択されているか、解像度が有効か)。
*   **`CreateTexture`**: UI の状態から `FChannelPackerPackRequest` を組み立て（`BuildPackRequest`）、キャンセル可能な進捗ダイアログ付きで `TextureChannelPackerCore::Pack` を実行し、結果を通知で表示します。
*   **`AutoGenerateFileName`**: 入力ファイル名の最長共通接頭辞 (Longest Common Prefix) に基づいて、適切な出力ファイル名を決定するヒューリスティックロジックです。

### アンパッククラス: `FTextureChannelUnpacker`

アンパックタブの状態と UI をすべて所有します。`StartupModule` で作成され `ShutdownModule` まで保持されるため、ウィジェットのラムダは生の `this` ポインタを安全にキャプチャできます（モジュール自身と同じライフタイム契約です）。

#### 主要メソッド

*   **`CreateContent`**: アンパックタブの Slate UI（プリセットドロップダウン、ソースピッカー、2×2 チャンネルグリッド、出力設定、アンパックボタン）を構築します。
*   **`UpdatePreview`**: Mip 0 をロックして全ピクセルをちょうど1回走査し、4チャンネル分のボックスダウンサンプリングと均一チャンネル検出を同一パスで行った後、4枚のグレースケールプレビューテクスチャを構築します。フル解像度のコピーや `FColor` バッファは一切確保しません（後述の *メモリ特性* を参照）。
*   **`OnExtractClicked`**: 入力を検証し、上書き確認（対象アセットを一覧表示する単一ダイアログ）を行った後、`TextureChannelPackerCore::Unpack` を実行します。コアは選択された各チャンネルにつき1枚の `TSF_G8` テクスチャアセット（`TC_Grayscale`、`SRGB = false`）をソース解像度で書き出します。
*   **`AutoGenerateBaseName`**: ソース名から既知のパックサフィックス（各プリセットの `FileNameSuffix`）を除去し、`T_` プレフィックスを付与します。チャンネルごとの出力名は、選択中のプリセットのサフィックスを使った `<Base><UnpackSuffix>` になります。

アンパックタブはモジュール所有のプリセット配列を共有します（`FChannelPackerPreset` に `UnpackSuffixR/G/B/A` フィールドが追加され、既存の JSON ファイルは `_R`/`_G`/`_B`/`_A` をデフォルトとして読み込まれます）。プリセットの保存・削除後は、モジュールが `OnPresetListChanged` を呼び出してアンパック側のドロップダウンを同期します。

### データ構造

パックパスは入力ピクセルをその場で読み出し、フル解像度のコピーは一切行いません。ゲームスレッドとワーカースレッドの間でデータを受け渡すために、`TextureChannelPackerUtils` 名前空間 (`TextureChannelPackerShared.h`) で定義された2つのヘルパー構造体を使用します。

#### `FLockedTextureSource`
入力テクスチャの Mip 0 に対する読み取り専用ビューです。`Lock`（ゲームスレッド）が寸法とフォーマットを検証して `LockMipReadOnly` でミップをロックし、`Release` またはデストラクタで解除します。その間、ワーカーは `Data` を直接読み出します（読み取りアクセスはエンジンのテクスチャスレッディング規則で許可されています）。
```cpp
struct FLockedTextureSource
{
    const uint8* Data;          // ロック中の Mip 0 バイト列（Release まで有効）
    int32 Width;                // テクスチャの幅
    int32 Height;               // テクスチャの高さ
    ETextureSourceFormat Format;// 例: TSF_BGRA8, TSF_G8
    FString TextureName;        // ログ/デバッグ用
    bool bIsValid;              // ロックに成功した場合 true
    FText ErrorMessage;         // ロック失敗時のユーザー向けエラーメッセージ
};
```
読み取りロックは再帰可能なので、同じテクスチャを複数スロットに割り当てても問題ありません。また読み取り専用ロックでは、書き込みロック後の `UnlockMip` が行うペイロードの再ハッシュやソース GUID の再生成が発生しないため、パック処理が入力アセットを変更することもなくなりました。

#### `FTextureProcessResult`
ワーカースレッドからゲームスレッドへ、処理済みの単一チャンネルデータを返すために使用されます。
```cpp
struct FTextureProcessResult
{
    TArray<uint8> ProcessedData; // 常に 8bit シングルチャンネル (0-255)
    FText ErrorMessage;          // 失敗時のエラーメッセージ
    bool bSuccess;               // 成功フラグ
};
```

## 処理フロー

テクスチャ生成パイプライン (`TextureChannelPackerCore::Pack`。`CreateTexture` とヘッドレスの各入口から呼ばれます) は、応答性とスレッドセーフ性を考慮して設計されています。

1.  **ロック (ゲームスレッド)**
    -   各入力 (R, G, B, A) に対して `FLockedTextureSource::Lock` が呼び出されます。
    -   寸法とフォーマットを検証し、`UTexture2D` の `Source` ミップマップを読み取り専用でロックします。ピクセルデータはコピーしません。

2.  **処理 (並列スレッド)**
    -   `ParallelFor` を使用して、全4チャンネルに対して `ProcessTextureSourceData` を並行して実行します。
    -   **チャンネル抽出**: `ExtractChannelToG8` が `VisitChannelSampler` を通してロック中のミップから選択チャンネルを直接読み出し（行ごとに1タスク、内側は素直なループ）、1バイト/ピクセルのバッファを生成します。`TSF_BGRA8` (選択したソースチャンネル、デフォルトは Red), `TSF_RGBA16` (16bit カラー), `TSF_G8` (グレースケール), `TSF_G16` (16bit グレースケール), および Float 形式 (`TSF_R16F`, `TSF_RGBA16F`, `TSF_R32F`, `TSF_RGBA32F`) をサポートします。すべて 8bit `uint8` に変換されます。16bit の整数形式は上位バイトを残し、Float 形式は 255 倍して 0〜255 にクランプします。
    -   **リサイズ**: 入力解像度が `TargetWidth` や `TargetHeight` と異なる場合、抽出済みの 8bit チャンネルを `FImageCore::ResizeImage`（Box フィルタ、マルチスレッド）でリサイズします。フィルタはチャンネルごとに独立な線形演算なので抽出後にリサイズしても結果は同一で、4チャンネルを `FColor` のままリサイズする場合の 1/4 の計算量で済みます。
    -   空のスロット（またはサポート外フォーマット）は空の結果を返し、再構築ステップがスロットのデフォルト値（R/G/B は 0、Alpha は 255）で埋めます。
    -   4つの結果が揃った時点でソースのロックを解放します。

3.  **再構築 (ゲームスレッド)**
    -   新しい `UTexture2D` がパッケージ内に作成 (または更新) されます。
    -   書き込み用に `Source` ミップがロックされます。
    -   4つの `FTextureProcessResult` 配列からのデータが、最終的な `BGRA8` メモリレイアウトにインターリーブ (結合) されます。
    -   `UpdateResource()` と `PostEditChange()` が呼び出され、アセットがファイナライズされます。

### アンパックフロー

アンパックパス（`TextureChannelPackerCore::Unpack`）は `ProcessTextureSourceData` を経由しません。出力解像度は常にソース解像度と一致するためリサイズが不要であり、`LockMipReadOnly` でロックしたミップから、パックパスと同じサンプラーを通してチャンネルを直接読み出します。

1.  **サンプラーのディスパッチ**: `VisitChannelSampler`（`TextureChannelPackerShared.h` で共有）が `ETextureSourceFormat` で1回だけ分岐し、8bit へのインライン変換を行う `uint8 (int64 PixelIndex, int32 ChannelIndex)` 形式のサンプラーを呼び出し側に渡します。ピクセルループの外側で分岐することで内側のループから条件分岐を排除し、ピクセルインデックスが 64bit のため 2GB を超えるソース（例: 16K の `RGBA32F`）も中間バッファなしで扱えます。
2.  **均一チャンネル検出（ヘッドレスのみ）**: `bSkipUniformChannels` が有効な場合、`DetectUniformChannels` が要求された各チャンネルをフル解像度で走査し（最初に異なるピクセルが見つかった時点で打ち切り）、単一の値しか持たないチャンネルを除外します。アンパックタブはプレビューで既に検出済みのため、代わりにチェックボックスの状態を渡します。
3.  **抽出 (並列スレッド)**: `ExtractChannelBytes` が `ParallelFor` でサンプラーを通して読み出し、選択された各チャンネルにつき1バイト/ピクセルの配列を1つ埋めます。この間ミップはロックされたままです。
4.  **アセット作成 (ゲームスレッド)**: 選択された各チャンネルについて `TSF_G8` の Source を初期化し、チャンネルのバイト列を memcpy した後、`TC_Grayscale` 圧縮・`SRGB = false` でアセットをファイナライズします。

単一チャンネル形式（`G8`/`G16`/`R16F`/`R32F`）は、R/G/B にその唯一の値を、Alpha には不透明の `255` を返します。（パックパスの `ExtractChannelToG8` 側は意図的に「どのチャンネルを要求されても輝度値を返す」ルールを維持しています。パックタブでは、グレースケールマスクを Alpha スロットに割り当てる際にこの挙動に依存しているためです。）

### メモリ特性

アンパックの両パスは、ピーク使用量がソースのピクセルあたりバイト数に比例しないよう設計されています。

*   **プレビュー**: `ScanAndDownsampleChannels` は全ソースピクセルをちょうど1回走査し、ボックスフィルタの合計を4つの `DstW*DstH` 出力配列へ直接累積します。処理は出力行単位で分割され、各行が互いに素なソース行の帯を担当して自身の出力スライスのみに書き込むため、同期もマージも不要です。均一値検出も同じパスに統合されており、行ごとの判定を後段でマージすることで厳密性を保っています（平均化だけでは1ピクセルの差異が埋もれてしまうため）。確保量はソースサイズによらず約 256KB なので、16K テクスチャを選択してもメモリが跳ね上がりません。
*   **抽出**: ピークは「選択チャンネル数 × 1バイト/ピクセル」（例: 8K を全チャンネル展開して 4 × 67MB）であり、ソース形式には依存しません。

なお、作成された*出力アセット*自体は VRAM を消費します。`TC_Grayscale` は非圧縮の `PF_G8` になるため、8K のチャンネル1枚あたり約 67MB（＋ミップ）です。

### 出力の寿命

Pack と Unpack は、出力を `RF_Public | RF_Standalone` で作り、処理中だけ `TStrongObjectPtr` で保持します。出力をルートセットに入れることはありません。処理が終わったあとは、保存したかどうかにかかわらず、ほかのエディタのアセットと同じく `RF_Standalone` によってメモリに残ります。コンテンツブラウザで削除するとこのフラグが外れ、GC で解放されます。ルートセットに入れた出力は、削除してもエディタを閉じるまでメモリに残ってしまいます。

Commandlet はメモリ使用量を一定に保つため、ジョブの合間に `RF_NoFlags` で GC を行います。このままでは保存していない出力も解放されるので、保存しないジョブの出力は実行が終わるまで Commandlet が保持し、後のジョブから使えるようにしています。どちらも `Core.Lifetime` と `Commandlet` のテストで確認しています。

## 拡張ポイント

### 新しい圧縮設定の追加
`TextureChannelPackerCore::GetCompressionOptions()`（`TextureChannelPackerCore.cpp`）に新しい `FCompressionOption` エントリを追加します。
```cpp
FCompressionOption& MyOption = Options.AddDefaulted_GetRef();
MyOption.InternalName = TEXT("MyNewSetting");
MyOption.CompressionSetting = TC_HDR; // 適用する TextureCompressionSettings 列挙値
MyOption.DisplayNameEn = TEXT("My New Setting");
MyOption.DisplayNameJa = TEXT("新しい設定");
```
ドロップダウンはこの一覧から作られ、ヘッドレスの呼び出し側も `InternalName` で指定できます（`"compression": "MyNewSetting"`）。`TextureChannelPacker.Core.Compression` テストは選択肢の一覧と順序をそのまま検証しているので、その期待値にも追加してください（[テスト](#テスト) を参照）。

### 新しい入力フォーマットのサポート
`TextureChannelPackerShared.h` の `VisitChannelSampler` に case を追加し、追加の `ETextureSourceFormat` 型 (例: `TSF_BC1`) を処理できるようにします。パック・アンパックの両パスが自動的にこれを利用します。`TextureChannelPacker.Core.Formats` にならって、その形式からのパックとアンパックのテストも追加してください。`Core.FormatsUnsupported` は未対応形式の例として `TSF_BGRE8` を使っているので、この形式に対応する場合は別の形式に変えてください。

### ローカリゼーション (多言語対応)
モジュールは `LOCTEXT_NAMESPACE` とヘルパー関数 `GetLocalizedMessage` を使用して、英語と日本語をサポートしています。新しいユーザー向けの文字列はすべて、このパターンを使用してバイリンガルサポートを維持する必要があります。

## テスト

自動テストは `Private/Tests/` にあり、`WITH_DEV_AUTOMATION_TESTS` が有効なとき（エディタの Development ビルドなど）だけコンパイルされます。リポジトリのルートから、次のコマンドでヘッドレス実行できます。

```
<UE>/Engine/Binaries/Win64/UnrealEditor-Cmd.exe RGBPackingTool/RGBPackingTool.uproject -ExecCmds="Automation RunTests TextureChannelPacker; Quit" -TestExit="Automation Test Queue Empty" -unattended -nopause -nosplash -NullRHI -nosound -stdout
```

`RunTests TextureChannelPacker.Core` とすると、コアのテストだけを実行します。ログにはテストごとに `Test Completed. Result={Success}` の行が出ます。失敗したテストは `Result={Fail}` となり、その後に失敗したアサーションが続きます。

テスト名はすべて `TextureChannelPacker.` で始まります。

| テスト | ファイル | 検証内容 |
|---|---|---|
| `Core.Pack`、`Core.Unpack`、`Core.Validation`、`Core.Formats` | `TextureChannelPackerCoreTest.cpp` | パックとアンパックの出力、ドライラン、入力の検証、`RGBA16` / `RGBA16F` の入力 |
| `Core.FormatsSingleChannel`、`Core.FormatsRGBA32F`、`Core.FormatsUnsupported`、`Core.Resize`、`Core.Utilities` | `TextureChannelPackerFormatTest.cpp` | そのほかの入力形式、未対応の形式、リサイズ、共有ヘルパー |
| `Core.Overwrite`、`Core.Naming`、`Core.Compression`、`Core.Lifetime` | `TextureChannelPackerOutputTest.cpp` | 上書きポリシー、出力名、圧縮設定と sRGB、保存しない出力がルートセットに入らず削除で解放されること |
| `Core.Presets`、`Library` | `TextureChannelPackerPresetTest.cpp` | プリセットとその JSON ファイル、`UTextureChannelPackerLibrary` |
| `Commandlet` | `TextureChannelPackerCommandletTest.cpp` | ジョブの解釈、結果ファイル、終了コード、`-DryRun`、保存しない出力をジョブの合間も保持すること |
| `Perf.Pack` | `TextureChannelPackerPerfTest.cpp` | パック処理とプレビューの所要時間の計測（`-TCPPerfIterations=N`） |

テストを書くとき・変えるときの注意点:

*   **後片付け**: テストは小さな一時テクスチャを使い、出力は `/Game/TCPCoreTest` にメモリ上だけ作ります（`bSave = false` かドライラン）。アセットは保存されません。例外は `Core.Presets` で、`Saved/TextureChannelPacker/Presets/TCPAutomationTest_User.json` を書いて最後に消します。このファイルがすでにある場合は、触らずにテストを失敗させます。`Commandlet` はジョブファイルと結果ファイルを自動テスト用の一時フォルダに作り、最後に消します。
*   **共有ヘルパー**: `MakeTexture`、`ReadSourceBytes`、`ReleaseOutputs` などのヘルパーは、`TextureChannelPackerTestUtils.h` の名前空間 `TextureChannelPackerTests` にあります。新しいヘルパーもここに追加してください。ユニティビルドではテストファイルがまとめてコンパイルされるため、ファイルごとの無名名前空間に同じ名前のヘルパーがあると衝突します。
*   **正確な期待値**: 出力の全バイトが事前に計算できる入力を使い、全バイトを比較しています。
*   **一覧を固定しているテスト**: `Core.Compression` は圧縮設定の選択肢を、`Core.Presets` は 3 つの組み込みプリセットをそのまま検証し、`Core.FormatsUnsupported` は未対応形式として `TSF_BGRE8` を使っています。これらの一覧を変えたときはテストも更新してください。
*   **sRGB**: `TC_Masks` ではエンジン自身が（`PostEditChange` の中で）sRGB をオフにするため、プラグインの `SRGB = false` がなくても Masks の出力の sRGB チェックは通ります。`SRGB = false` の抜けを検出するのは、`Core.Compression`（Grayscale と Default）と `Core.Unpack`（Grayscale）のチェックです。
