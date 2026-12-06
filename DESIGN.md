# UnrealModelViewer 設計書

## 目的

Unreal Engineで3Dモデルを描画し、Pixel Streamingを通じてブラウザから閲覧・操作できるアプリケーションを開発する。利用者は専用ソフトのインストールなしでモデルを閲覧できる。将来的には共有URLを発行し、複数人が同じモデルと視点を共有できるようにする。

個人制作のポートフォリオとして、UEでのランタイムインポート、描画と操作、ブラウザとの入力連携、セッション管理の設計と実装を示す。UEは描画と操作を担当し、Pixel Streamingはその映像と操作入力をネットワーク経由でやり取りする。

## 開発環境と現状

- Windows上のUE C++プロジェクトを使用する。作成済みプロジェクトの起動ログでUE 5.8.4を確認済み。
- GitHubの `main` に初期プロジェクトとUE向けの `.gitignore` を登録済み。
- エディタから起動したStandalone Gameで、起動引数から指定した外部FBXと、別ファイルから読み込んだベースカラーテクスチャの表示を確認済み。
- InterchangeでのFBX読み込みはWindowsのパッケージ版で失敗したため、C++に `ufbx` を組み込んだ。Windows Developmentパッケージで、外部FBXのメッシュと同梱のベースカラー画像の表示を確認済み。
- FBXの読み込み後に、メッシュの境界に合わせてカメラの初期位置を調整する。サイズの異なるFBXでStandalone Gameの表示を検証し、カメラ調整を含む最新版のWindowsパッケージでも動作を確認した。

## Phase 1 — 外部FBXのランタイム読み込み

### 初期仕様

| 項目 | 内容 |
| --- | --- |
| 実行環境 | Windows向けにパッケージ化したUEアプリケーション |
| ファイル指定 | 配信を始める前に、開発PC上のFBXをファイル選択UIから1つ選べることを必須とする。バッチ起動ではパスを引数で指定できる |
| 表示対象 | 外部FBX内の静的メッシュ。ベースカラーまたはディフューズ画像の相対参照を優先し、FBXに色用画像の参照がない場合は同梱画像の適用を試みる |
| 初期配置 | メッシュの境界から中心と大きさを求め、モデルを画面内に収める。位置とサイズを調整できるようにする |
| エラー処理 | ファイルが存在しない、読み込めない、表示可能なメッシュがない場合に理由を表示し、別のファイルで再試行できるようにする |

テクスチャの相対パスは、読み込んだFBXファイルのあるフォルダを基準に解決する。描画対象のマテリアルにベースカラーまたはディフューズの参照が一つもない場合は、FBXの隣にある `texture` または `textures` フォルダ直下を確認する。ファイル名に `basecolor`、`albedo`、`diffuse`、`diff` などが含まれる色用画像を優先し、該当しない場合は用途を判別できない画像が1枚だけなら使用する。法線、粗さ、変位などと判別できる画像は候補から除外する。

候補を特定できない場合や画像を読み込めない場合は、該当スロットを既定マテリアルで表示し、`Apply Runtime FBX` の `Texture Warning` から理由をBlueprintへ返す。メッシュを表示できなかった場合は `Error` を返す。埋め込み画像、絶対パスの画像参照、利用者による画像指定は今回の対象外とする。

スケルタルメッシュ、アニメーション、法線マップなどの追加テクスチャやFBX固有のシェーダーの再現は今後の検討に回す。追加の入力形式はGLB / glTF、OBJなどを候補とする。

### 処理の責務

1. **ファイル指定** — ホストがダイアログで選んだFBXの絶対パスを、起動スクリプトが `-ModelPath` でUEへ渡す。
2. **インポート** — ファイルを読み込み、表示に必要なメッシュか、利用者に伝えるエラーを返す。
3. **表示** — 読み込んだモデルを配置し、位置とサイズを調整する。モデルの境界に合わせて初期視点を設定する。

インポート方式を変更した場合も表示処理を再利用できるようにする。将来ブラウザからアップロードを受け付ける際は、サーバー側に保存したファイルのパスを同じインポート処理に渡す構成を検討する。

### 技術選定

UE 5.8.4のWindowsパッケージ版で `-ModelPath` がBlueprintまで届くことを確認した。InterchangeのFBXフラグを有効にしても、入力形式が未対応として拒否された。使用中のエンジンのビルドルールでは `InterchangeFbxParser` がEditorとProgramターゲットに限定されている。

パッケージ版で外部FBXを直接開く要件を維持するため、C++からWindowsのGameターゲットで使用できるFBXパーサーを組み込む。最初の検証候補は、ポータブルなCソースとして組み込める `ufbx` とする。組み込み時にバージョンを固定し、ライセンスを同梱する。 [ufbx公式の組み込み手順](https://ufbx.github.io/getting-started/)

1. C++でFBXの静的ジオメトリを読み、頂点、三角形、法線、UVをUEの座標系と単位に変換する。
2. 描画用の `UStaticMesh` を実行時に生成し、Blueprintにメッシュまたは失敗理由を返す。
3. `BP_LoadMeshActor` の起動引数処理と `Set Static Mesh` を使って、Windowsパッケージ版で `ConeExe.FBX` の形状を表示する。
4. Blueprintの `Apply Runtime FBX` にFBXのパス、表示用コンポーネント、共通の親マテリアルを渡す。C++で面のマテリアル割り当てをUEのスロットへ引き継ぎ、FBXの参照または同梱フォルダから解決した画像を `BaseColorTexture` に設定する。

### 検証と完了条件

- **最初の技術検証** — Windows向けにパッケージ化し、UEエディタを起動せず、パッケージに同梱していないFBXを指定して静的メッシュを表示できることを確認する。
- **正常系** — 単純なFBXと、サイズや向きが異なるFBXを使い、モデルが画面内に収まり、位置とサイズを調整できることを確認する。
- **異常系** — 存在しないパス、破損FBX、表示可能なメッシュを含まないFBXで理由を確認でき、正常なファイルで再試行できることを確認する。
- **テクスチャ** — 相対パスの参照、参照なしで同梱画像あり、同梱画像なし、候補が複数、参照先の画像の欠落を検証する。メッシュが表示され、画像を適用できないスロットでは前の画像が残らず、Blueprintが理由を受け取れることを確認する。
- **記録** — UEのバージョン、パッケージ化に必要な設定、入力モデル、検証結果と採用理由を残す。

### Windowsパッケージ版の初回起動に関する検証記録

- 新しくパッケージ化したWindows版の初回起動で、外部FBXのテクスチャが反映されない現象が報告された。同じFBXのテクスチャはStandalone GameとWindows Developmentパッケージで表示を確認済み。
- 利用者の環境では、パッケージ版の初回起動時にNortonのスキャンが実行される。スキャンとテクスチャ表示の因果関係は未確認。
- この現象の追加調査は保留してPhase 2へ進む。再発時は、同じパッケージと同じFBXで初回起動と再起動を比較し、画面、UEのログ、Nortonのスキャン時刻を記録する。

## Phase 2 — ビューアー操作

### 操作方法

Windowsパッケージ版を `-ModelPath="<FBXファイルのパス>"` で起動する。読み込みに成功すると、モデルが画面内に収まるようにカメラの初期位置を調整し、次の操作を有効にする。

| 入力 | 動作 |
| --- | --- |
| 左ボタンを押したままドラッグ | 注視点を中心にカメラを左右・上下に回す。上下の角度は `-85°〜85°` に制限する |
| マウスホイールを上／下に回す | カメラを注視点へ近づける／注視点から遠ざける |
| 右ボタンを押したままドラッグ | カメラと注視点を画面に沿って同じ方向・距離だけ平行移動する |
| `R` キー | 読み込み直後のカメラ位置、回転、注視点、距離に戻す |

回転とズームは現在の注視点 `Camera_Center` と距離 `CameraDistance` を使う。リセット時は保存済みのカメラ位置・回転に加え、`Camera_Center` を初期の注視点に、`CameraDistance` を初期距離 `Camera_FitDistance` に戻す。

### 検証結果

Windows Developmentパッケージで、開発者が回転・ズーム・パン・リセットを一通り手動で試し、問題なく動作することを確認した。開発中はリセット直後に回転するとカメラがリセット前の距離へ跳ね戻っていた。リセット時に `CameraDistance` を初期値へ戻すことで解消した。検証用コピーでは、リセット直後と移動量 `0` で回転処理を呼んだ後の両方で、初期距離が保たれることを確認した。

### モデルの表示設定

背景を見やすくし、モデルに濃い影が落ちないよう、`lv_viewer` の表示設定を調整した。

- 環境光に `SkyLight` を使い、背景を `Sphere` と `M_AdvancedSkyDome` で表示する。
- プロジェクト設定の自動露出を無効にし、画面内の明るさに応じた露出の自動調整を止める。
- `DirectionalLight` と `SkyLight` の `Cast Shadows`、背景の `Sphere` と `BP_LoadMeshActor` の `ImportModel` の `Cast Shadow` を無効にする。
- FBX表示用の `M_RuntimeModel` を `Unlit` にし、`BaseColorTexture` のRGBを `Emissive Color` に接続する。これにより、照明による明暗を加えずにテクスチャの色を表示する。

設定変更後、開発者がモデルを表示し、背景と影の見え方が意図どおりであることを確認した。

### 将来の表示設定

利用者がビューアー上で表示設定を変更する機能は、今回の要件の対象外とする。将来の拡張では、ライティングの方向・明るさ・影の有無、モデルのマテリアル表示（`Unlit` と照明を反映する表示）、背景色や背景のプリセットを変更できるようにする。

## Phase 3 — Pixel Streaming

### プラグインの選定

`Pixel Streaming` と `Pixel Streaming 2` は、どちらもUnreal Engineが描画した映像をWebRTCでブラウザへ配信し、ブラウザの操作入力をUEへ返すプラグインである。従来の `Pixel Streaming` はWebRTCを直接利用する。`Pixel Streaming 2` はUE 5.5で導入されたEpicの共通通信レイヤーを利用し、BlueprintノードやC++公開APIも更新されている。従来のプラグインから移行する場合は、Pixel Streaming固有のノードやAPIの置き換えが必要になる。基本の起動手順と `-PixelStreamingURL` による接続方法は共通である。 [Epic GamesのPixel Streaming 2概要](https://dev.epicgames.com/documentation/unreal-engine/pixel-streaming-2-overview-in-unreal-engine)

本プロジェクトはUE 5.8.4で `Pixel Streaming 2` を採用する。UEのバージョンに合わせ、公式のPixel Streaming Infrastructureの `UE5.8` ブランチを `Tools/PixelStreamingInfrastructure` に配置する。 [UE 5.8のInfrastructure概要](https://dev.epicgames.com/documentation/unreal-engine/pixel-streaming-infrastructure) · [UE5.8ブランチ](https://github.com/EpicGames/PixelStreamingInfrastructure/tree/UE5.8)

### 構成と役割

| 要素 | この構成での役割 |
| --- | --- |
| UnrealModelViewerとPixel Streaming 2 | 外部FBXを読み込んで描画する。プラグインが映像をキャプチャ・エンコードしてWebRTCで配信し、ブラウザから届いた入力をUEへ渡す |
| Infrastructureの `SignallingWebServer` | ブラウザにプレイヤーページを配信し、UEとブラウザがWebRTC接続を確立するための情報交換を仲介する |
| Infrastructureの `Frontend` | ブラウザで映像を再生し、マウスやキーボードの入力をUEへ送る |

この構成では、プラグインに加えて、プレイヤーページの配信とWebRTC接続の仲介が必要になる。Infrastructureの標準サーバーとフロントエンドがこれらを担い、接続確立後はUEとブラウザの間で映像と入力をやり取りする。同一PC・1ブラウザの初期検証では、複数の視聴者へストリームを転送するSFUの起動は不要である。 [シグナリングサーバーの説明](https://github.com/EpicGames/PixelStreamingInfrastructure/blob/UE5.8/SignallingWebServer/README.md) · [Epic Gamesのネットワーク構成ガイド](https://dev.epicgames.com/documentation/unreal-engine/hosting-and-networking-guide-for-pixel-streaming-in-unreal-engine?lang=en-US)

### 同一PCでの検証

1. Infrastructureの `SignallingWebServer/platform_scripts/cmd/start.bat` でシグナリング・Webサーバーを起動する。
2. `-ModelPath` に外部FBXを指定し、`-PixelStreamingURL=ws://127.0.0.1:8888` を追加してStandalone Gameを起動する。
3. 同じPCのブラウザで `http://127.0.0.1` を開き、標準プレイヤーで映像を表示する。

### 検証結果

Standalone GameとWindows Developmentパッケージの両方で、同じPCのブラウザにFBXの映像が表示された。Windowsパッケージ版では、標準プレイヤーから左ドラッグで回転、ホイールでズーム、右ドラッグでパン、`R` キーでリセットできることを開発者が手動で確認した。パッケージ版のUEログでも `DefaultStreamer` へのブラウザの接続とデータチャネルの有効化を確認した。

## Phase 4 — LAN内共有

開発PCをホストとし、同じLANに接続した端末のブラウザから、Windowsパッケージ版の映像を閲覧できるようにする。起動するUEアプリケーションはホスト上の1インスタンスとし、ブラウザはホストのLAN内IPv4アドレスに接続する。 [Epic Gamesのネットワーク構成ガイド](https://dev.epicgames.com/documentation/unreal-engine/hosting-and-networking-guide-for-pixel-streaming-in-unreal-engine?lang=en-US)

### 接続手順

1. 開発PCと検証用PCを同じLANに接続する。開発PCで `ipconfig` を実行し、接続中のWi-FiまたはイーサネットのIPv4アドレスを確認する。以降は `192.168.1.25` を例とする。
2. 開発PCで、Pixel Streaming Infrastructureの `SignallingWebServer/platform_scripts/cmd/start.bat` を実行する。コンソールでブラウザ用のHTTPポートとUE用のストリーマーポートを確認する。既定値はそれぞれ `80` と `8888`。 [UE5.8のシグナリングサーバー設定](https://github.com/EpicGames/PixelStreamingInfrastructure/blob/UE5.8/SignallingWebServer/README.md)
3. 開発PCでWindowsパッケージ版の `start.bat` を実行する。`-ModelPath` には開発PC上のFBXを指定する。UEとシグナリングサーバーは同じPCにあるため、UEの接続先には引き続き `ws://127.0.0.1:8888` を使う。まず開発PCのブラウザで `http://127.0.0.1` を開き、配信が始まることを確認する。

   ```bat
   UnrealModelViewer.exe -ModelPath="C:\path\to\model.fbx" -PixelStreamingURL=ws://127.0.0.1:8888
   ```

4. 別PCのブラウザで `http://192.168.1.25` を開く。手順1で確認したアドレスに置き換え、HTTPポートを変更した場合はURLの末尾に `:ポート番号` を付ける。標準プレイヤーの再生ボタンを押し、開発PCが描画するモデルが映ることを確認する。 [別の端末からの接続手順](https://dev.epicgames.com/documentation/en-us/unreal-engine/getting-started-with-pixel-streaming-in-unreal-engine)
5. 別PCのブラウザで回転、ズーム、パン、`R` キーによるリセットを順に試す。ページを再読み込みし、映像を再生して操作を再開できることも確認する。

### 接続できない場合の切り分け

| 症状 | 確認する箇所 |
| --- | --- |
| 別PCでプレイヤーページが開かない | 別PCのPowerShellで `Test-NetConnection 192.168.1.25 -Port 80` を実行する。失敗する場合は、開発PCのアドレス、サーバーの待受ポート、ファイアウォールの受信許可、ゲストWi-Fiの端末間通信制限を確認する |
| ページは開くがストリームが表示されない | 開発PCでの映像表示と、UEおよびサーバーのログでストリーマーの接続を確認する。開発PCでは再生できる場合は、別PCとのWebRTC接続を確認する |
| 映像は表示されるが操作できない | プレイヤーの映像領域をクリックしてから4つの操作を試す。開発PCのブラウザで再現するかを比較し、UEログにブラウザの参加とデータチャネルの有効化が記録されているか確認する |

ファイアウォールに受信許可を追加する場合は、検証に使うプライベートネットワークに限定する。 [Microsoftのファイアウォール設定](https://support.microsoft.com/en-us/windows/security/firewall/risks-of-allowing-apps-through-windows-firewall)

### 検証結果

同じLANに接続したスマートフォンのブラウザから、開発PCが配信する映像を表示できることを確認した。Phase 4は、この映像表示の確認をもっていったん完了とする。

### 残課題

- **同じLAN上の別PCからの操作確認** — 検証に使える別PCが現時点でないため未実施。別PCを用意できたら、ブラウザで回転・ズーム・パン・リセットの4操作と、ページ再読み込み後の再接続を確認する。使用ブラウザ、操作結果、接続時のログを記録する。
- **スマートフォンからの操作対応** — 現時点でスマートフォンからの操作には未対応。タッチ操作で回転・ズーム・パン・リセットを行えるようにする作業は、今回の要件から外し、今後の対応とする。

## Phase 5 — 共同閲覧

### セッションと操作権

1つの閲覧セッションは、外部FBXを読み込んだ1つのUEインスタンスと、その `StreamerId` で構成する。同じIDを指定したブラウザは、そのインスタンスが描画する同じモデルとカメラ視点を受信する。異なるモデルを同時に配信するときは、同じシグナリングサーバーに異なるIDでUEインスタンスを接続する。 [UE5.8の配信先選択処理](https://github.com/EpicGames/PixelStreamingInfrastructure/blob/UE5.8/Frontend/library/src/WebRtcPlayer/WebRtcPlayerController.ts#L1249)

UEを `-PixelStreamingInputController=Host` で起動し、複数のブラウザが同時にカメラを動かさないようにする。最初に操作用のデータチャネルが開いたブラウザに操作権を割り当て、そのブラウザが切断した場合は、接続中の別のブラウザが操作権を引き継ぐ。

### 共有URLの発行

開発PCでシグナリングサーバーを起動し、プロジェクト直下から [Start-ViewerSession.ps1](Tools/Start-ViewerSession.ps1) を実行する。`ViewerExe` にWindowsパッケージ版の実行ファイル、`ViewerBaseUrl` にブラウザからアクセスする開発PCのLAN内URLを渡す。`ModelPath` を省略すると、Windowsのファイル選択ダイアログが開く。

```powershell
powershell.exe -NoProfile -STA -ExecutionPolicy RemoteSigned -File ".\Tools\Start-ViewerSession.ps1" `
  -ViewerExe ".\Package\Windows\UnrealModelViewer.exe" `
  -ViewerBaseUrl "http://192.168.1.25"
```

引数のパスとIPv4アドレスは、実際の環境の値に置き換える。`-ExecutionPolicy RemoteSigned` はこの起動で使うPowerShellプロセスに適用する。 [Microsoftの実行ポリシーの説明](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_execution_policies?view=powershell-5.1)

ダイアログでは既存のFBXを1つ選択できる。キャンセルした場合はUEを起動せず、共有URLも発行しない。バッチなどから `-ModelPath` を指定するとダイアログを省略できる。どちらの経路でも、対象をFBXファイルとして検証してからUEへ渡す。

スクリプトは起動ごとにGUIDから `StreamerId` を生成し、そのIDでWindowsパッケージ版をオフスクリーン起動する。戻り値には `StreamerId`、`ShareUrl`、`ProcessId` が含まれる。UEがシグナリングサーバーに登録された後、`ShareUrl` をブラウザで開く。

### 検証結果

- 開発PCのファイル選択ダイアログでFBXを選び、発行された共有URLを開いて、選んだモデルがブラウザに表示されることを開発者が確認した。
- 開発PCと同じLAN上のスマートフォンを同じ配信に接続し、両方に同じモデルとカメラ視点が表示されることを確認した。
- `Host` モードでブラウザを2タブ接続し、後から接続したタブの操作が反映されず、先に接続したタブを閉じると操作権が移ることを確認した。
- 手動で設定した `StreamerId` では指定どおりの映像が表示され、存在しないIDを指定したスマートフォンではその配信に接続できなかった。異なるFBXとIDで2つのUEインスタンスを同時に起動し、各URLが対応するモデルを表示することも確認した。
- `Start-ViewerSession.ps1` を呼ぶバッチを2つ用意し、それぞれに異なるFBXを指定してWindowsパッケージ版のUEインスタンスを同時に起動した。発行された2つの共有URLの `StreamerId` が異なり、ブラウザで各URLを開くと対応するFBXが表示されることを確認した。これをもってPhase 5の検証を完了とする。

## 開発フェーズ

| フェーズ | 到達目標 |
| --- | --- |
| 1. FBX読み込み | パッケージ版で外部FBXの静的メッシュを読み込み、表示する |
| 2. ビューアー操作 | 回転、拡大・縮小、平行移動、カメラ操作、表示のリセットに対応する。ライティング、マテリアル、背景の切り替えは将来の拡張とする |
| 3. Pixel Streaming | 同一PC上でUE映像をブラウザに配信し、ブラウザ入力で操作する。Pixel Streaming Infrastructureを接続基盤とし、WebRTCとHTML / CSS / JavaScriptを使う構成を想定する |
| 4. LAN内共有 | 開発PCをホストにし、同一LAN上の別端末から同じUEアプリケーションの映像を閲覧できるようにする |
| 5. 共同閲覧 | 共有URLまたはセッションIDとUE側のセッションを紐付け、同じモデルとカメラ視点を複数人で共有する。複数接続時の操作権限と入力競合の扱いを決める |
| 6. インターネット公開 | 任意の拡張として、LAN外からの接続と必要に応じたクラウド移行を検討する |

## ポートフォリオの成果物

- 動作するアプリケーションとGitHubリポジトリ
- README、システム構成図、実装機能と技術選定理由の説明
- 開発中の技術課題、検証結果、解決方法の記録
- スクリーンショットと動作デモ動画
