#include "RuntimeFbxLibrary.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include "MeshUVChannelInfo.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "StaticMeshAttributes.h"
#include "Templates/UniquePtr.h"
#include "UObject/UObjectGlobals.h"

THIRD_PARTY_INCLUDES_START
#include "Private/ThirdParty/ufbx/ufbx.h"
THIRD_PARTY_INCLUDES_END

#define LOCTEXT_NAMESPACE "RuntimeFbxLibrary"

DEFINE_LOG_CATEGORY_STATIC(LogRuntimeFbx, Log, All);

namespace
{
// ufbx が確保したシーンの解放を TUniquePtr に任せる。
// 読み込み後にメッシュ生成が失敗して途中で return した場合も、所有権を持つ変数の破棄時に解放される。
struct FFbxSceneDeleter
{
	void operator()(ufbx_scene* Scene) const
	{
		ufbx_free_scene(Scene);
	}
};

FVector3f ToVector(const ufbx_vec3& Value)
{
	// 座標変換済みの値を、UEのメッシュ属性が使う単精度のベクトル型へ移す。
	return FVector3f(Value.x, Value.y, Value.z);
}

struct FFbxBaseColorReference
{
	FString Path;
	bool bHasReference = false;
};

FFbxBaseColorReference ResolveBaseColorReference(const ufbx_material& Material, const FString& FbxDirectory)
{
	// PBRのベースカラーを優先し、従来のFBXマテリアルではディフューズ画像を使う。
	FFbxBaseColorReference Reference;
	const ufbx_material_map* ColorMaps[] = { &Material.pbr.base_color, &Material.fbx.diffuse_color };
	for (const ufbx_material_map* Map : ColorMaps)
	{
		const ufbx_texture* Texture = Map->texture;
		if (!Texture || !Map->texture_enabled || Map->feature_disabled)
		{
			continue;
		}
		Reference.bHasReference = true;
		if (Texture->type != UFBX_TEXTURE_FILE || Texture->relative_filename.length == 0)
		{
			continue;
		}

		// FBXに記録された相対参照を、実際に読み込んだFBXの位置から解決する。
		FString RelativePath(UTF8_TO_TCHAR(Texture->relative_filename.data));
		FPaths::NormalizeFilename(RelativePath);
		if (FPaths::IsRelative(RelativePath) && !RelativePath.StartsWith(TEXT("/"))
			&& !RelativePath.Contains(TEXT(":")))
		{
			Reference.Path = FPaths::ConvertRelativePathToFull(FbxDirectory, RelativePath);
			break;
		}
	}
	return Reference;
}

FString FindCompanionBaseColor(const FString& FbxDirectory, FText& Warning)
{
	const TSet<FString> Extensions = { TEXT("png"), TEXT("jpg"), TEXT("jpeg"), TEXT("tga"), TEXT("bmp"), TEXT("exr") };
	const TSet<FString> OtherMaps = {
		TEXT("normal"), TEXT("normalmap"), TEXT("nor"), TEXT("nrm"), TEXT("bump"),
		TEXT("roughness"), TEXT("rough"), TEXT("gloss"), TEXT("metal"), TEXT("metallic"), TEXT("metalness"),
		TEXT("height"), TEXT("disp"), TEXT("displacement"), TEXT("mask"), TEXT("opacity"),
		TEXT("ao"), TEXT("occlusion"), TEXT("spec"), TEXT("specular"), TEXT("orm"), TEXT("rma"), TEXT("arm"),
		TEXT("alpha"), TEXT("emissive"), TEXT("emission")
	};
	TArray<FString> ColorImages;
	TArray<FString> UnclassifiedImages;
	for (const TCHAR* Folder : { TEXT("texture"), TEXT("textures") })
	{
		const FString Directory = FPaths::Combine(FbxDirectory, Folder);
		TArray<FString> Filenames;
		IFileManager::Get().FindFiles(Filenames, *FPaths::Combine(Directory, TEXT("*")), true, false);
		for (const FString& Filename : Filenames)
		{
			if (!Extensions.Contains(FPaths::GetExtension(Filename).ToLower()))
			{
				continue;
			}

			FString Name = FPaths::GetBaseFilename(Filename).ToLower().Replace(TEXT("-"), TEXT("_"));
			Name.ReplaceInline(TEXT(" "), TEXT("_"));
			Name.ReplaceInline(TEXT("."), TEXT("_"));
			TArray<FString> Tokens;
			Name.ParseIntoArray(Tokens, TEXT("_"), true);
			if (Tokens.ContainsByPredicate([&OtherMaps](const FString& Token) { return OtherMaps.Contains(Token); }))
			{
				continue;
			}

			// 用途が分かる画像を優先し、名前で判別できない画像は候補が一つに絞れる場合に使う。
			TArray<FString>& Candidates = Name.Contains(TEXT("base_color")) || Name.Contains(TEXT("base_colour"))
				|| Tokens.Contains(TEXT("basecolor")) || Tokens.Contains(TEXT("basecolour"))
				|| Tokens.Contains(TEXT("albedo")) || Tokens.Contains(TEXT("diffuse")) || Tokens.Contains(TEXT("diff"))
				|| Tokens.Contains(TEXT("color")) || Tokens.Contains(TEXT("colour")) ? ColorImages : UnclassifiedImages;
			Candidates.Add(FPaths::Combine(Directory, Filename));
		}
	}

	const TArray<FString>& Candidates = ColorImages.IsEmpty() ? UnclassifiedImages : ColorImages;
	if (Candidates.Num() == 1)
	{
		return Candidates[0];
	}
	Warning = Candidates.IsEmpty()
		? LOCTEXT("NoCompanionBaseColor", "No base-color image was found in the texture or textures folder next to the FBX.")
		: LOCTEXT("AmbiguousCompanionBaseColor", "More than one image in the texture or textures folder could be the base-color texture.");
	return FString();
}

struct FFbxMaterialGroups
{
	FString FbxDirectory;
	TArray<FFbxBaseColorReference> BaseColorReferences;
	TMap<const ufbx_material*, FPolygonGroupID> Groups;

	FPolygonGroupID GetOrAdd(const ufbx_node& Node, size_t FaceIndex, FMeshDescription& Description)
	{
		// 面のマテリアル番号をノードの割り当てへ対応付ける。同じFBXメッシュのインスタンスも個別の割り当てを持てる。
		const ufbx_material* Material = nullptr;
		if (!FbxDirectory.IsEmpty() && FaceIndex < Node.mesh->face_material.count)
		{
			const uint32 MaterialIndex = Node.mesh->face_material[FaceIndex];
			if (MaterialIndex < Node.materials.count)
			{
				Material = Node.materials[MaterialIndex];
			}
		}
		if (const FPolygonGroupID* Group = Groups.Find(Material))
		{
			return *Group;
		}

		// グループを作る順序と静的メッシュのマテリアルスロットの順序を揃える。
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		const FName SlotName(TEXT("FBXMaterial"), Group.GetValue() + 1);
		FStaticMeshAttributes(Description).GetPolygonGroupMaterialSlotNames()[Group] = SlotName;
		BaseColorReferences.Add(Material ? ResolveBaseColorReference(*Material, FbxDirectory) : FFbxBaseColorReference());
		Groups.Add(Material, Group);
		return Group;
	}
};

// FBXのノードごとに形状を変換し、表示用のメッシュ記述へまとめる。
void AppendMesh(const ufbx_node& Node, FMeshDescription& Description, FFbxMaterialGroups& Materials)
{
	// 呼び出し元で登録した属性への書き込み口を取得する。頂点には位置を付け、
	// 頂点インスタンスには面の角ごとに変わり得る法線、接線、従法線の符号、UVを付ける。
	const ufbx_mesh& Mesh = *Node.mesh;
	FStaticMeshAttributes Attributes(Description);
	auto Positions = Attributes.GetVertexPositions();
	auto Normals = Attributes.GetVertexInstanceNormals();
	auto Tangents = Attributes.GetVertexInstanceTangents();
	auto BinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
	auto UVs = Attributes.GetVertexInstanceUVs();

	// 各頂点をノードのローカル座標からFBXシーン内の共通座標へ移す。
	// FBXの頂点番号でUEの頂点IDを引けるように、元の頂点順で対応表を作る。
	// 複数のノードを一つのメッシュにまとめても、FBX上の相対位置を維持できる。
	TArray<FVertexID> Vertices;
	Vertices.Reserve(Mesh.num_vertices);
	for (const ufbx_vec3& SourcePosition : Mesh.vertices)
	{
		const FVertexID Vertex = Description.CreateVertex();
		Positions[Vertex] = ToVector(ufbx_transform_position(&Node.geometry_to_world, SourcePosition));
		Vertices.Add(Vertex);
	}

	// 不均一な拡大縮小などでも法線の向きを保てるよう、位置用の行列とは別に法線用の行列を使う。
	// 位置用の行列の行列式から、ノードの変換に鏡映が含まれるかを判定する。
	const ufbx_matrix NormalMatrix = ufbx_get_compatible_matrix_for_normals(&Node);
	const bool bMirrored = ufbx_matrix_determinant(&Node.geometry_to_world) < 0;

	// 最大の多角形を三角形へ分割できる作業領域を一度だけ確保し、すべての面で再利用する。
	TArray<uint32> Corners;
	Corners.SetNumUninitialized(Mesh.max_face_triangles * 3);
	for (size_t FaceIndex = 0; FaceIndex < Mesh.faces.count; ++FaceIndex)
	{
		const ufbx_face Face = Mesh.faces[FaceIndex];
		// ufbxは分割後の三角形を、元の面の角を指すインデックス3個ずつで返す。
		const uint32 TriangleCount = ufbx_triangulate_face(Corners.GetData(), Corners.Num(), &Mesh, Face);
		for (uint32 Offset = 0; Offset < TriangleCount * 3; Offset += 3)
		{
			uint32 CornerIndices[] = { Corners[Offset], Corners[Offset + 1], Corners[Offset + 2] };
			// 鏡映で表裏が反転するため、2つの角を入れ替えて三角形の頂点順を補正する。
			if (bMirrored)
			{
				Swap(CornerIndices[1], CornerIndices[2]);
			}

			// 面の角からFBXの頂点番号を引き、先ほど作った対応表でUEの頂点IDに変換する。
			const FVertexID TriangleVertices[] = {
				Vertices[Mesh.vertex_indices[CornerIndices[0]]],
				Vertices[Mesh.vertex_indices[CornerIndices[1]]],
				Vertices[Mesh.vertex_indices[CornerIndices[2]]]
			};
			// UEで使う頂点順に合わせて外積から面法線を求める。
			// 三角形がつぶれて法線を作れない場合は除外する。この法線は各角の法線の補完にも使う。
			const FVector3f EdgeA = Positions[TriangleVertices[1]] - Positions[TriangleVertices[0]];
			const FVector3f EdgeB = Positions[TriangleVertices[2]] - Positions[TriangleVertices[0]];
			const FVector3f FaceNormal = FVector3f::CrossProduct(EdgeB, EdgeA).GetSafeNormal();
			if (FaceNormal.IsNearlyZero())
			{
				continue;
			}

			// 面の角ごとに頂点インスタンスを作る。位置を共有する角に別々の法線やUVを付けることで、
			// 硬い稜線やテクスチャの継ぎ目を保持できる。
			FVertexInstanceID Instances[3];
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const uint32 Corner = CornerIndices[Index];
				const FVertexInstanceID Instance = Description.CreateVertexInstance(TriangleVertices[Index]);
				Instances[Index] = Instance;

				// 角の法線をシーン内の向きに変換し、単位ベクトルにする。
				// 変換結果がほぼゼロの場合は、三角形そのものの法線を使う。
				FVector3f Normal = ToVector(ufbx_transform_direction(&NormalMatrix, Mesh.vertex_normal[Corner])).GetSafeNormal();
				if (Normal.IsNearlyZero())
				{
					Normal = FaceNormal;
				}
				Normals[Instance] = Normal;
				// 接線の初期値は法線と補助軸の外積で求める。法線がZ軸に近い場合は、
				// 外積がほぼゼロになるのを避けるため、前方軸を補助軸に使う。
				const FVector3f Reference = FMath::Abs(Normal.Z) < 0.99f ? FVector3f::UpVector : FVector3f::ForwardVector;
				Tangents[Instance] = FVector3f::CrossProduct(Reference, Normal).GetSafeNormal();
				BinormalSigns[Instance] = 1.0f;
				// ソースにUVがあれば、最初のUVセットをチャネル0に格納する。
				// V成分を 1 - V にして、画像を貼るときの縦方向をUEに合わせる。
				if (Mesh.vertex_uv.exists)
				{
					const ufbx_vec2 UV = Mesh.vertex_uv[Corner];
					UVs.Set(Instance, 0, FVector2f(UV.x, 1.0 - UV.y));
				}
			}
			// 分割した三角形を、分割前の面に割り当てられていたマテリアルのグループへ登録する。
			Description.CreateTriangle(Materials.GetOrAdd(Node, FaceIndex, Description), Instances);
		}
	}
}
UStaticMesh* BuildFbxMesh(const FString& FilePath, FFbxMaterialGroups& Materials, FText& Error)
{
	// エラー出力を初期化し、空のパスやFBX以外の入力をファイル読み込み前に弾く。
	Error = FText::GetEmpty();
	if (FilePath.IsEmpty() || !FPaths::GetExtension(FilePath).Equals(TEXT("fbx"), ESearchCase::IgnoreCase))
	{
		Error = LOCTEXT("InvalidPath", "Specify a path to an FBX file.");
		return nullptr;
	}

	// 日本語などを含むパスはUEのファイルAPIで扱い、ファイルの内容をバイト列として読み込む。
	// パスが存在しない場合やアクセスできない場合は、この時点で失敗理由を返す。
	TArray64<uint8> FileBytes;
	if (!FFileHelper::LoadFileToArray(FileBytes, *FilePath))
	{
		Error = FText::Format(LOCTEXT("UnreadableFile", "Could not read FBX file {0}."), FText::FromString(FilePath));
		return nullptr;
	}

	// 静的ジオメトリを読み取るため、アニメーションと埋め込みデータの読み込みを省き、
	// 欠けている法線はufbxで補う。左手系・Zアップ、1単位=1cmに統一し、頂点順もUEに合わせる。
	ufbx_load_opts Options{};
	Options.file_format = UFBX_FILE_FORMAT_FBX;
	Options.ignore_animation = true;
	Options.ignore_embedded = true;
	Options.generate_missing_normals = true;
	Options.target_axes = ufbx_axes_left_handed_z_up;
	Options.target_unit_meters = 0.01;
	Options.reverse_winding = true;

	// ファイルのバイト列を解析し、ノードやメッシュを含むシーンを得る。
	// 解析に失敗した場合は、ufbxが返した詳細をパスと一緒にBlueprintへ返す。
	ufbx_error LoadError{};
	TUniquePtr<ufbx_scene, FFbxSceneDeleter> Scene(
		ufbx_load_memory(FileBytes.GetData(), FileBytes.Num(), &Options, &LoadError));
	if (!Scene)
	{
		char Details[1024]{};
		ufbx_format_error(Details, sizeof(Details), &LoadError);
		Error = FText::Format(LOCTEXT("InvalidFbx", "Could not parse FBX file {0}. {1}"),
			FText::FromString(FilePath), FText::FromString(UTF8_TO_TCHAR(Details)));
		return nullptr;
	}

	// UEに渡すメッシュ記述を作り、必要な頂点属性とUVチャネル0を用意する。
	// マテリアルグループは有効な三角形を追加したときに作る。
	FMeshDescription Description;
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	Attributes.GetVertexInstanceUVs().SetNumChannels(1);

	// 三角形のあるメッシュを持つノードを取り込む。UCX_で始まる衝突用の形状は描画対象から除外する。
	for (const ufbx_node* Node : Scene->nodes)
	{
		if (Node->mesh && Node->mesh->num_triangles > 0
			&& !FString(UTF8_TO_TCHAR(Node->name.data)).StartsWith(TEXT("UCX_"), ESearchCase::IgnoreCase))
		{
			AppendMesh(*Node, Description, Materials);
		}
	}
	// FBXの解析が成功しても、描画対象の面が残らなければメッシュは生成できない。
	if (Description.Triangles().Num() == 0)
	{
		Error = LOCTEXT("NoTriangles", "The FBX file contains no displayable mesh triangles.");
		return nullptr;
	}

	// メモリ上の一時メッシュを作り、外部テクスチャを適用するまで使う既定のマテリアルを割り当てる。
	UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackageAsObject(), NAME_None, RF_Transient);
	for (const FPolygonGroupID Group : Description.PolygonGroups().GetElementIDs())
	{
		const FName SlotName = Attributes.GetPolygonGroupMaterialSlotNames()[Group];
		FStaticMaterial& StaticMaterial = Mesh->GetStaticMaterials().Emplace_GetRef(
			UMaterial::GetDefaultMaterial(MD_Surface), SlotName);
		StaticMaterial.ImportedMaterialSlotName = SlotName;
		// ランタイムの高速ビルドでは各スロットのストリーミング用UV情報が生成されないため、
		// UStaticMesh::AddMaterialと同じ既定密度で初期化する。
		StaticMaterial.UVChannelData = FMeshUVChannelInfo(1.0f);
	}

	// Gameターゲットで使える高速ビルド経路で描画データを生成する。
	// メッシュ記述の保存とパッケージの変更フラグを無効にし、実行中に使う描画データだけを作る。
	UStaticMesh::FBuildMeshDescriptionsParams BuildParams;
	BuildParams.bFastBuild = true;
	BuildParams.bCommitMeshDescription = false;
	BuildParams.bMarkPackageDirty = false;
	if (!Mesh->BuildFromMeshDescriptions({ &Description }, BuildParams))
	{
		Error = LOCTEXT("BuildFailed", "Could not build render data for the FBX mesh.");
		return nullptr;
	}
	return Mesh;
}
}

UStaticMesh* URuntimeFbxLibrary::LoadRuntimeFbx(const FString& FilePath, FText& Error)
{
	FFbxMaterialGroups Materials;
	return BuildFbxMesh(FilePath, Materials, Error);
}

bool URuntimeFbxLibrary::ApplyRuntimeFbx(const FString& FilePath, UStaticMeshComponent* TargetComponent,
	UMaterialInterface* BaseColorMaterial, FText& Error, FText& TextureWarning)
{
	TextureWarning = FText::GetEmpty();
	if (!IsValid(TargetComponent))
	{
		Error = LOCTEXT("MissingTarget", "Specify a static mesh component to display the FBX.");
		return false;
	}

	FFbxMaterialGroups Materials;
	Materials.FbxDirectory = FPaths::GetPath(FPaths::ConvertRelativePathToFull(FilePath));
	UStaticMesh* Mesh = BuildFbxMesh(FilePath, Materials, Error);
	if (!Mesh)
	{
		return false;
	}
	if (!TargetComponent->SetStaticMesh(Mesh))
	{
		Error = LOCTEXT("CouldNotSetMesh", "Could not assign the FBX mesh to the target component.");
		return false;
	}

	// 差し替え成功時に前のモデルのマテリアルを解除し、今回のFBXに対応する画像を割り当てる。
	TargetComponent->EmptyOverrideMaterials();
	if (!BaseColorMaterial)
	{
		TextureWarning = LOCTEXT("MissingBaseColorMaterial", "No base-color material was supplied.");
		return true;
	}

	const FName ParameterName(TEXT("BaseColorTexture"));
	TMap<FString, UTexture2D*> LoadedTextures;
	const bool bHasFbxReferences = Materials.BaseColorReferences.ContainsByPredicate(
		[](const FFbxBaseColorReference& Reference) { return Reference.bHasReference; });
	FText CompanionWarning;
	// FBX全体に色用画像の参照がない場合に限り、同梱フォルダを検索する。
	const FString CompanionPath = bHasFbxReferences ? FString() : FindCompanionBaseColor(Materials.FbxDirectory, CompanionWarning);
	TArray<FText> SlotWarnings;
	for (int32 SlotIndex = 0; SlotIndex < Materials.BaseColorReferences.Num(); ++SlotIndex)
	{
		const FFbxBaseColorReference& Reference = Materials.BaseColorReferences[SlotIndex];
		FString TexturePath = Reference.Path;
		FText SlotWarning;
		if (!Reference.bHasReference)
		{
			TexturePath = CompanionPath;
			SlotWarning = bHasFbxReferences
				? LOCTEXT("MissingSlotBaseColorReference", "The FBX has no base-color reference for this material.")
				: CompanionWarning;
		}
		else if (TexturePath.IsEmpty())
		{
			SlotWarning = LOCTEXT("UnsupportedBaseColorReference", "The FBX base-color reference is not a relative image file.");
		}

		if (!TexturePath.IsEmpty())
		{
			UTexture2D** ExistingTexture = LoadedTextures.Find(TexturePath);
			UTexture2D* Texture = ExistingTexture ? *ExistingTexture : FImageUtils::ImportFileAsTexture2D(TexturePath);
			if (!ExistingTexture)
			{
				LoadedTextures.Add(TexturePath, Texture);
				UE_CLOG(!Texture, LogRuntimeFbx, Warning, TEXT("Could not load FBX base-color texture: %s"), *TexturePath);
			}
			if (!Texture)
			{
				SlotWarning = FText::Format(LOCTEXT("UnreadableBaseColor", "Could not load the base-color image {0}."),
					FText::FromString(TexturePath));
			}
			else if (UMaterialInstanceDynamic* Material = TargetComponent->CreateDynamicMaterialInstance(SlotIndex, BaseColorMaterial))
			{
				Material->SetTextureParameterValue(ParameterName, Texture);
			}
			else
			{
				SlotWarning = LOCTEXT("CouldNotSetBaseColorMaterial", "Could not assign the base-color material.");
			}
		}
		if (!SlotWarning.IsEmpty())
		{
			SlotWarnings.Add(FText::Format(LOCTEXT("BaseColorSlotWarning", "Material slot {0}: {1}"),
				FText::AsNumber(SlotIndex), SlotWarning));
		}
	}
	TextureWarning = FText::Join(FText::FromString(TEXT("\n")), SlotWarnings);
	return true;
}

#undef LOCTEXT_NAMESPACE
