# UnrealModelViewer

UnrealModelViewer は、外部 FBX を実行時に読み込み、Unreal Engine で描画した 3D モデルを Pixel Streaming 2 でブラウザに配信する Windows アプリケーションです。同じ LAN 上で共有 URL を開くと、複数のブラウザで同じモデルとカメラ視点を閲覧できます。

- 静的メッシュを含む FBX をランタイムで読み込み、モデル全体が収まるように初期視点を調整します。
- FBX 内の Base Color / Diffuse の相対参照を使ってテクスチャを読み込みます。色用画像の参照がない場合は、FBX の隣にある `texture` または `textures` フォルダから適用を試みます。
- FBX ごとに共有 URL を発行できます。異なる URL で別々のモデルと視点を保持できます。

## 動作環境

| 項目 | 検証環境・要件 |
| --- | --- |
| 配信・ビルドを行う PC | Windows、Unreal Engine 5.8.4、Windows 向け UE C++ ビルド環境。Visual Studio の構成は [`.vsconfig`](.vsconfig) を参照 |
| 配信基盤 | Pixel Streaming 2 プラグイン、Pixel Streaming Infrastructure の `UE5.8` ブランチ |
| 起動ツール | Git、Windows PowerShell 5.1 または PowerShell 7 |
| 閲覧端末 | WebRTC 対応ブラウザ。同じ LAN に接続すると別端末から閲覧可能 |
| 入力データ | 開発 PC 上の静的メッシュ FBX と、必要に応じて同梱する画像 |

開発 PC のブラウザで4種類のカメラ操作、同じ LAN 上のスマートフォンで映像表示を確認済みです。別 PC のブラウザからの操作は未検証で、スマートフォンのタッチ操作は未対応です。

## セットアップ

### 1. Windows パッケージを作成する

```powershell
git clone https://github.com/TOkada1996/UnrealModelViewer.git
Set-Location UnrealModelViewer
```

UE 5.8.4 で `UnrealModelViewer.uproject` を開きます。C++ モジュールのビルドを求められたら実行してください。プロジェクトでは `Pixel Streaming 2` が有効で、起動レベルは `lv_viewer` です。

エディタの `Platforms` メニューで `Windows` を選び、`Development` 構成で `Package Project` を実行します。以下では、出力先にプロジェクト直下の `Package` を指定した場合を例にします。 [Epic Games のパッケージ化手順](https://dev.epicgames.com/documentation/unreal-engine/packaging-your-project)

### 2. シグナリングサーバーを起動する

プロジェクト直下で、UE 5.8 向けの Infrastructure を取得します。シグナリングサーバーはブラウザのプレイヤーページを配信し、UE とブラウザ間の WebRTC 接続を仲介します。 [UE5.8 のシグナリングサーバー](https://github.com/EpicGames/PixelStreamingInfrastructure/blob/UE5.8/SignallingWebServer/README.md)

```powershell
git clone --single-branch --branch UE5.8 https://github.com/EpicGames/PixelStreamingInfrastructure.git .\Tools\PixelStreamingInfrastructure
& .\Tools\PixelStreamingInfrastructure\SignallingWebServer\platform_scripts\cmd\start.bat
```

サーバーのコンソールで、ブラウザ向け HTTP ポート `80` と UE 向けストリーマーポート `8888` の待ち受けを確認します。サーバーは起動したまま、次の手順を別の PowerShell で実行します。 [既定のポート設定](https://github.com/EpicGames/PixelStreamingInfrastructure/blob/UE5.8/SignallingWebServer/README.md#running)

### 3. FBX を開いて共有 URL を発行する

開発 PC の PowerShell でプロジェクト直下に移動し、[起動スクリプト](Tools/Start-ViewerSession.ps1) を実行します。別の端末で閲覧する場合は、`ipconfig` で開発 PC の LAN 内 IPv4 アドレスを確認し、下記の `192.168.1.25` を置き換えます。同じ PC だけで試す場合は `http://127.0.0.1` を使えます。

```powershell
powershell.exe -NoProfile -STA -ExecutionPolicy RemoteSigned -File ".\Tools\Start-ViewerSession.ps1" `
  -ViewerExe ".\Package\Windows\UnrealModelViewer.exe" `
  -ViewerBaseUrl "http://192.168.1.25"
```

Windows のファイル選択ダイアログが開いたら、開発 PC 上の FBX を1つ選びます。バッチなどから起動する場合は、引数に `-ModelPath "C:\Models\model.fbx"` を追加するとファイルパスを直接指定できます。ダイアログをキャンセルするとセッションは作成されません。

スクリプトは UE をオフスクリーンで起動し、`StreamerId`、`ShareUrl`、`ProcessId` を返します。配信がサーバーに登録されたら、ブラウザで `ShareUrl` を開いて再生します。LAN 内の相手には同じ `ShareUrl` を共有してください。セッションを終了する場合は、控えた `ProcessId` を指定して `Stop-Process -Id <ProcessId>` を実行します。

## ブラウザでの操作

再生中の映像をクリックしてから操作します。

| 入力 | 動作 |
| --- | --- |
| 左ドラッグ | 注視点を中心にカメラを回転 |
| マウスホイール | ズームイン・アウト |
| 右ドラッグ | パン（平行移動） |
| `R` | 読み込み直後の視点に戻す |

1つの共有 URL では、最初に操作用のデータチャネルが開いたブラウザが操作権を持ちます。操作した視点は同じ URL を開いたブラウザに反映されます。操作中のブラウザが切断すると、接続中の別のブラウザに操作権が移ります。別のモデルを同時に配信する場合は、同じシグナリングサーバーを使い、異なる FBX を指定して起動スクリプトを再度実行します。

## 接続できないとき

- **ページが開かない**場合は、開発 PC で `http://127.0.0.1` が開くか確認します。開発 PC では開ける場合は、閲覧端末が同じ LAN にいること、共有 URL の IPv4 アドレス、開発 PC のファイアウォール設定を確認します。
- **ページは開くが映像が出ない**場合は、シグナリングサーバーに UE が登録されているかを確認します。起動スクリプトを複数回実行したときは、対象セッションが返した `ShareUrl` を使ってください。
- **FBX は表示されるがテクスチャが表示されない**場合は、FBX 内の相対参照の先に画像があるか、参照がない場合は隣接する `texture` または `textures` フォルダに色用の画像があるかを確認します。

## 設計とライセンス

- [設計書と検証記録](DESIGN.md)
- [FBX パーサー ufbx のライセンス](Source/UnrealModelViewer/Private/ThirdParty/ufbx/LICENSE)
