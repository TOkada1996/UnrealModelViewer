#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "RuntimeFbxLibrary.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;

UCLASS()
class UNREALMODELVIEWER_API URuntimeFbxLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * 外部FBXの静的ジオメトリを同期的に読み込み、実行時に表示できるメッシュを生成する。
	 * @param FilePath 読み込むFBXファイルのパス。
	 * @param Error 読み込みやメッシュ生成に失敗した場合の理由。
	 * @return 生成した一時メッシュ。失敗した場合は nullptr。
	 */
	UFUNCTION(BlueprintCallable, Category = "Unreal Model Viewer|FBX", meta = (DisplayName = "Load Runtime FBX"))
	static UStaticMesh* LoadRuntimeFbx(const FString& FilePath, FText& Error);

	/**
	 * 外部FBXの静的メッシュと、FBXの参照または隣接フォルダから解決したベースカラー画像を適用する。
	 * BaseColorMaterial には BaseColorTexture パラメータを持つ親マテリアルを指定する。
	 * Error はメッシュを表示できなかった理由。TextureWarning は既定マテリアルに戻したスロットの理由。
	 */
	UFUNCTION(BlueprintCallable, Category = "Unreal Model Viewer|FBX", meta = (DisplayName = "Apply Runtime FBX"))
	static bool ApplyRuntimeFbx(const FString& FilePath, UStaticMeshComponent* TargetComponent,
		UMaterialInterface* BaseColorMaterial, FText& Error, FText& TextureWarning);
};
