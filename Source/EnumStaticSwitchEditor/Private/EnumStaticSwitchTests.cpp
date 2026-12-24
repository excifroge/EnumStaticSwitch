// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraphUtilities.h"
#include "Editor.h"
#include "EnumStaticSwitchNaming.h"
#include "EnumStaticSwitchSync.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "IMaterialEditor.h"
#include "MaterialEditingLibrary.h"
#include "MaterialEditor/DEditorScalarParameterValue.h"
#include "MaterialEditor/MaterialEditorInstanceConstant.h"
#include "MaterialEditorActions.h"
#include "MaterialExpressionEnumStaticSwitch.h"
#include "MaterialGraph/MaterialGraph.h"
#include "MaterialGraph/MaterialGraphNode.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "PackageTools.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

namespace EnumStaticSwitchTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	static UPackage* MakePackage(const TCHAR* Name)
	{
		static int32 Counter = 0;
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/EnumStaticSwitch/%s_%d"), Name, ++Counter));
		Package->SetFlags(RF_Transient);
		return Package;
	}

	static UMaterial* MakeMaterial(const TCHAR* Name)
	{
		UMaterial* Material = NewObject<UMaterial>(MakePackage(Name), Name, RF_Public | RF_Standalone | RF_Transactional);
		Material->SetShadingModel(MSM_Unlit);
		return Material;
	}

	static UMaterialInstanceConstant* MakeInstance(UMaterialInterface* Parent, const TCHAR* Name)
	{
		UMaterialInstanceConstant* Instance = NewObject<UMaterialInstanceConstant>(MakePackage(Name), Name, RF_Public | RF_Standalone | RF_Transactional);
		Instance->SetParentEditorOnly(Parent);
		Instance->PostEditChange();
		return Instance;
	}

	static FString Marker(int32 Index) { return FString::Printf(TEXT("ENUM_BRANCH_%02d_END"), Index); }

	/** A custom HLSL node; its text only appears in the generated shader if the node was translated. */
	static UMaterialExpressionCustom* MakeBranch(UMaterial* Material, UMaterialFunction* Function, int32 Index)
	{
		UMaterialExpressionCustom* Custom = CastChecked<UMaterialExpressionCustom>(
			UMaterialEditingLibrary::CreateMaterialExpressionEx(Material, Function, UMaterialExpressionCustom::StaticClass()));
		Custom->Inputs.Empty();
		Custom->OutputType = CMOT_Float3;
		Custom->Code = FString::Printf(TEXT("float3 %s = float3(%d, 0.5, 0.25);\nreturn %s;"), *Marker(Index), Index, *Marker(Index));
		return Custom;
	}

	static UMaterialExpressionEnumStaticSwitch* MakeSwitch(UMaterial* Material, UMaterialFunction* Function, int32 NumOptions, FName Name = TEXT("Mode"), int32 FirstMarker = 0)
	{
		UMaterialExpressionEnumStaticSwitch* Switch = CastChecked<UMaterialExpressionEnumStaticSwitch>(
			UMaterialEditingLibrary::CreateMaterialExpressionEx(Material, Function, UMaterialExpressionEnumStaticSwitch::StaticClass()));
		Switch->SetParameterName(Name);
		TArray<FName> Names;
		for (int32 Index = 0; Index < NumOptions; ++Index)
		{
			Names.Add(*FString::Printf(TEXT("Option %d"), Index));
		}
		Switch->SetOptions(Names);
		for (int32 Index = 0; Index < NumOptions; ++Index)
		{
			Switch->Options[Index].Input.Connect(0, MakeBranch(Material, Function, FirstMarker + Index));
		}
		return Switch;
	}

	static FString GetSource(UMaterialInterface* Material)
	{
		FString Source;
		if (FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform))
		{
			Resource->GetMaterialExpressionSource(Source);
		}
		return Source;
	}

	/** Lists the branches found in the generated shader, e.g. "2" or "0,3". */
	static FString FindBranches(UMaterialInterface* Material, int32 Count)
	{
		const FString Source = GetSource(Material);
		if (Source.IsEmpty())
		{
			return TEXT("translation failed");
		}
		TArray<FString> Found;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (Source.Contains(Marker(Index), ESearchCase::CaseSensitive))
			{
				Found.Add(FString::FromInt(Index));
			}
		}
		return FString::Join(Found, TEXT(","));
	}

	static FString GetErrors(const UMaterialInterface* Material)
	{
		const FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
		const_cast<FMaterialResource*>(Resource)->FinishCompilation();
		return FString::Join(Resource->GetCompileErrors(), TEXT("|"));
	}

	static bool SaveAsset(UObject* Asset)
	{
		UPackage* Package = Asset->GetPackage();
		Package->ClearFlags(RF_Transient);
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		return UPackage::SavePackage(Package, Asset, *FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension()), Args);
	}

	static void Select(UMaterialInstanceConstant* Instance, float Index, FName Name = TEXT("Mode"))
	{
		UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(Instance, Name, Index);
		UMaterialEditingLibrary::UpdateMaterialInstance(Instance);
	}

	static int32 CountStaticSwitches(const UMaterialInterface* Material)
	{
		TArray<FMaterialParameterInfo> Infos;
		TArray<FGuid> Guids;
		Material->GetAllParameterInfoOfType(EMaterialParameterType::StaticSwitch, Infos, Guids);
		return Infos.Num();
	}

	static int32 CountBits(const UMaterial* Material)
	{
		int32 Count = 0;
		for (const UMaterialExpression* Expression : Material->GetExpressions())
		{
			Count += Expression && Expression->IsA<UMaterialExpressionEnumStaticSwitchBit>() ? 1 : 0;
		}
		return Count;
	}
}

using namespace EnumStaticSwitchTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchStripTest, "EnumStaticSwitch.OnlySelectedBranchIsCompiled", TestFlags)
bool FEnumStaticSwitchStripTest::RunTest(const FString&)
{
	constexpr int32 Count = 16;
	UMaterial* Material = MakeMaterial(TEXT("M_Strip"));
	UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, Count);
	TestTrue(TEXT("connect"), UMaterialEditingLibrary::ConnectMaterialProperty(Switch, TEXT(""), MP_EmissiveColor));
	Material->PostEditChange();
	TestEqual(TEXT("material default"), FindBranches(Material, Count), FString(TEXT("0")));

	UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Strip"));
	TestEqual(TEXT("untouched instance"), FindBranches(Instance, Count), FString(TEXT("0")));
	TestFalse(TEXT("untouched instance has no permutation"), static_cast<bool>(Instance->bHasStaticPermutationResource));
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Select(Instance, Index);
		TestEqual(FString::Printf(TEXT("instance option %d"), Index), FindBranches(Instance, Count), FString::FromInt(Index));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchPermutationTest, "EnumStaticSwitch.PermutationsAndInheritance", TestFlags)
bool FEnumStaticSwitchPermutationTest::RunTest(const FString&)
{
	UMaterial* Material = MakeMaterial(TEXT("M_Inherit"));
	UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, 5);
	UMaterialEditingLibrary::ConnectMaterialProperty(Switch, TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();

	UMaterialInstanceConstant* Parent = MakeInstance(Material, TEXT("MI_Parent"));
	Select(Parent, 3);
	UMaterialInstanceConstant* Child = MakeInstance(Parent, TEXT("MI_Child"));
	TestEqual(TEXT("child inherits"), FindBranches(Child, 5), FString(TEXT("3")));
	Select(Child, 1);
	TestEqual(TEXT("child overrides"), FindBranches(Child, 5), FString(TEXT("1")));
	Select(Parent, 4);
	TestEqual(TEXT("child keeps its override"), FindBranches(Child, 5), FString(TEXT("1")));
	Child->ClearParameterValuesEditorOnly();
	Child->PostEditChange();
	TestEqual(TEXT("child inherits again"), FindBranches(Child, 5), FString(TEXT("4")));

	// Same selection, same shader map: the permutation count equals the number of options in use.
	UMaterialInstanceConstant* Twin = MakeInstance(Material, TEXT("MI_Twin"));
	Select(Twin, 4);
	FMaterialShaderMapId A, B;
	Parent->GetMaterialResource(GMaxRHIShaderPlatform)->BuildShaderMapId(A, nullptr);
	Twin->GetMaterialResource(GMaxRHIShaderPlatform)->BuildShaderMapId(B, nullptr);
	TestTrue(TEXT("same option shares the shader map"), A == B);

	// Growing the option list must not disturb existing instances.
	TArray<FName> Names = Switch->GetOptionNames();
	Names.Append({ TEXT("Option 5"), TEXT("Option 6"), TEXT("Option 7"), TEXT("Option 8") });
	Switch->SetOptions(Names, 8);
	for (int32 Index = 5; Index < 9; ++Index)
	{
		Switch->Options[Index].Input.Connect(0, MakeBranch(Material, nullptr, Index));
	}
	Material->PostEditChange();
	TestEqual(TEXT("new default"), FindBranches(Material, 9), FString(TEXT("8")));
	TestEqual(TEXT("instance unaffected by new options"), FindBranches(Twin, 9), FString(TEXT("4")));

	// Removing the selected option falls back to the default.
	Names.SetNum(3);
	Switch->SetOptions(Names, 0);
	Material->PostEditChange();
	TestEqual(TEXT("removed option falls back"), FindBranches(Twin, 9), FString(TEXT("0")));

	// Scripts can store any number. The engine draws the dropdown entry of the truncated value.
	Select(Twin, 1.8f);
	TestEqual(TEXT("fractions are truncated"), FindBranches(Twin, 9), FString(TEXT("1")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchTypesTest, "EnumStaticSwitch.AnyDataType", TestFlags)
bool FEnumStaticSwitchTypesTest::RunTest(const FString&)
{
	// Texture objects
	{
		UMaterial* Material = MakeMaterial(TEXT("M_TextureObject"));
		UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, 2);
		const TCHAR* Paths[] = { TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"), TEXT("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture") };
		UTexture* Textures[2] = {};
		for (int32 Index = 0; Index < 2; ++Index)
		{
			UMaterialExpressionTextureObject* Object = CastChecked<UMaterialExpressionTextureObject>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionTextureObject::StaticClass()));
			Textures[Index] = LoadObject<UTexture>(nullptr, Paths[Index]);
			Object->Texture = Textures[Index];
			Object->AutoSetSampleType();
			Switch->Options[Index].Input.Connect(0, Object);
		}
		UMaterialExpressionTextureSample* Sample = CastChecked<UMaterialExpressionTextureSample>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionTextureSample::StaticClass()));
		Sample->TextureObject.Connect(0, Switch);
		Sample->SamplerType = SAMPLERTYPE_Color;
		UMaterialEditingLibrary::ConnectMaterialProperty(Sample, TEXT("RGB"), MP_EmissiveColor);
		Material->PostEditChange();
		UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_TextureObject"));
		Select(Instance, 1);
		TestFalse(TEXT("texture object translates"), GetSource(Material).IsEmpty());
		TestFalse(TEXT("texture object instance translates"), GetSource(Instance).IsEmpty());
		TestEqual(TEXT("texture object errors"), GetErrors(Instance), FString());

		// There is no neutral texture to fall back to. The message has to name the option.
		AddExpectedMessage(TEXT("has nothing connected"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		Switch->Options[1].Input = FExpressionInput();
		Material->PostEditChange();
		Select(Instance, 1);
		const FString Errors = GetErrors(Instance);
		TestTrue(TEXT("unconnected texture is reported: ") + Errors, Errors.Contains(TEXT("option 'Option 1' has nothing connected")));
	}

	// Material attributes
	{
		UMaterial* Material = MakeMaterial(TEXT("M_Attributes"));
		Material->bUseMaterialAttributes = true;
		UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, 3);
		for (int32 Index = 0; Index < 2; ++Index)
		{
			UMaterialExpressionMakeMaterialAttributes* Make = CastChecked<UMaterialExpressionMakeMaterialAttributes>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionMakeMaterialAttributes::StaticClass()));
			Make->EmissiveColor.Connect(0, MakeBranch(Material, nullptr, Index));
			Switch->Options[Index].Input.Connect(0, Make);
		}
		Switch->Options[2].Input = FExpressionInput();
		TestTrue(TEXT("reports attributes"), Switch->IsResultMaterialAttributes(0));
		Material->GetEditorOnlyData()->MaterialAttributes.Connect(0, Switch);
		Material->PostEditChange();
		UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Attributes"));
		TestEqual(TEXT("attributes default"), FindBranches(Material, 2), FString(TEXT("0")));
		Select(Instance, 1);
		TestEqual(TEXT("attributes option 1"), FindBranches(Instance, 2), FString(TEXT("1")));
		Select(Instance, 2);
		TestEqual(TEXT("unconnected attributes use defaults"), FindBranches(Instance, 2), FString());
	}

	// An unconnected numeric option evaluates to zero.
	{
		UMaterial* Material = MakeMaterial(TEXT("M_Unconnected"));
		UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, 3);
		Switch->Options[1].Input = FExpressionInput();
		UMaterialEditingLibrary::ConnectMaterialProperty(Switch, TEXT(""), MP_EmissiveColor);
		Material->PostEditChange();
		UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Unconnected"));
		Select(Instance, 1);
		TestEqual(TEXT("unconnected option"), FindBranches(Instance, 3), FString());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchGraphTest, "EnumStaticSwitch.SharedNamesRenameAndCopies", TestFlags)
bool FEnumStaticSwitchGraphTest::RunTest(const FString&)
{
	UMaterial* Material = MakeMaterial(TEXT("M_Shared"));
	UMaterialExpressionEnumStaticSwitch* First = MakeSwitch(Material, nullptr, 3, TEXT("Mode"), 0);
	UMaterialExpressionEnumStaticSwitch* Second = MakeSwitch(Material, nullptr, 3, TEXT("Mode"), 3);
	UMaterialEditingLibrary::ConnectMaterialProperty(First, TEXT(""), MP_EmissiveColor);
	UMaterialEditingLibrary::ConnectMaterialProperty(Second, TEXT(""), MP_WorldPositionOffset);
	Material->PostEditChange();
	TestEqual(TEXT("four hidden bits per node"), CountBits(Material), 8);

	UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Shared"));
	Select(Instance, 2);
	TestEqual(TEXT("one dropdown drives both nodes"), FindBranches(Instance, 6), FString(TEXT("2,5")));

	// Editing one node updates the other.
	First->DefaultOption = TEXT("Option 1");
	FPropertyChangedEvent Event(FindFProperty<FProperty>(First->GetClass(), GET_MEMBER_NAME_CHECKED(UMaterialExpressionEnumStaticSwitch, DefaultOption)));
	First->PostEditChangeProperty(Event);
	TestEqual(TEXT("default is shared"), Second->DefaultIndex, 1);

	// The default follows its option when the list is reordered or shortened, and stays in place when it is renamed.
	{
		UMaterialExpressionEnumStaticSwitch* Alone = MakeSwitch(MakeMaterial(TEXT("M_EditOptions")), nullptr, 3);
		FPropertyChangedEvent OptionsEvent(FindFProperty<FProperty>(Alone->GetClass(), GET_MEMBER_NAME_CHECKED(UMaterialExpressionEnumStaticSwitch, Options)));
		Alone->SetOptions(Alone->GetOptionNames(), 1);
		Alone->Options.InsertDefaulted(0);
		Alone->PostEditChangeProperty(OptionsEvent);
		TestEqual(TEXT("default moves with an insertion"), Alone->DefaultIndex, 2);
		TestEqual(TEXT("inserted option gets a name"), Alone->Options[0].Name, FName(TEXT("Key0")));
		Alone->Options.RemoveAt(0, 2);
		Alone->PostEditChangeProperty(OptionsEvent);
		TestEqual(TEXT("default moves with a removal"), Alone->DefaultIndex, 0);
		Alone->Options[0].Name = TEXT("Renamed");
		Alone->PostEditChangeProperty(OptionsEvent);
		TestEqual(TEXT("default stays on a renamed option"), Alone->DefaultIndex, 0);
		TestEqual(TEXT("default takes the new name"), Alone->DefaultOption, FName(TEXT("Renamed")));
	}

	// A node that takes the name of another one joins that parameter; no connection gets lost on either side.
	for (const int32 NumJoining : { 2, 5 })
	{
		UMaterial* Joined = MakeMaterial(TEXT("M_Join"));
		UMaterialExpressionEnumStaticSwitch* Existing = MakeSwitch(Joined, nullptr, 3, TEXT("Mode"), 0);
		UMaterialExpressionEnumStaticSwitch* Joining = MakeSwitch(Joined, nullptr, NumJoining, TEXT("Other"), 3);
		Existing->SetOptions({ TEXT("A"), TEXT("B"), TEXT("C") }, 2);
		Joining->SetEditableName(TEXT("Mode"));
		FPropertyChangedEvent NameEvent(FindFProperty<FProperty>(Joining->GetClass(), GET_MEMBER_NAME_CHECKED(UMaterialExpressionEnumStaticSwitch, ParameterName)));
		Joining->PostEditChangeProperty(NameEvent);
		const FString What = FString::Printf(TEXT("%d options join 3: "), NumJoining);
		TestEqual(What + TEXT("size"), Existing->Options.Num(), FMath::Max(3, NumJoining));
		TestTrue(What + TEXT("same list"), Existing->GetOptionNames() == Joining->GetOptionNames());
		TestEqual(What + TEXT("existing names win"), Joining->Options[0].Name, FName(TEXT("A")));
		TestEqual(What + TEXT("existing default wins"), Joining->DefaultIndex, 2);
		TestTrue(What + TEXT("existing connections"), Existing->Options[2].Input.IsConnected());
		TestTrue(What + TEXT("joining connections"), Joining->Options[NumJoining - 1].Input.IsConnected());
	}

	// The same happens when a node is pasted, which only calls ValidateParameterName. Options match by name first.
	{
		UMaterial* Joined = MakeMaterial(TEXT("M_JoinPasted"));
		UMaterialExpressionEnumStaticSwitch* Existing = MakeSwitch(Joined, nullptr, 2, TEXT("Mode"), 0);
		UMaterialExpressionEnumStaticSwitch* Joining = MakeSwitch(Joined, nullptr, 3, TEXT("Mode"), 2);
		Existing->SetOptions({ TEXT("B"), TEXT("A") });
		Joining->SetOptions({ TEXT("A"), TEXT("B"), TEXT("C") });
		const UMaterialExpression* BranchA = Joining->Options[0].Input.Expression;
		const UMaterialExpression* BranchC = Joining->Options[2].Input.Expression;
		Joining->ValidateParameterName(true);
		const TArray<FName> Expected = { TEXT("B"), TEXT("A"), TEXT("C") };
		TestTrue(TEXT("pasted node takes over the order"), Joining->GetOptionNames() == Expected);
		TestTrue(TEXT("existing node gets the additional option"), Existing->GetOptionNames() == Expected);
		TestTrue(TEXT("connections follow their names"), Joining->Options[1].Input.Expression == BranchA && Joining->Options[2].Input.Expression == BranchC);

		// Two lists that do not fit into one parameter stay separate.
		UMaterialExpressionEnumStaticSwitch* Full = MakeSwitch(Joined, nullptr, EnumStaticSwitch::MaxOptions, TEXT("Full"), 0);
		UMaterialExpressionEnumStaticSwitch* TooMuch = MakeSwitch(Joined, nullptr, 2, TEXT("Full"), 2);
		TooMuch->SetOptions({ TEXT("Extra"), Full->Options[0].Name });
		const UMaterialExpression* BranchExtra = TooMuch->Options[0].Input.Expression;
		const TArray<FName> FullNames = Full->GetOptionNames();
		TooMuch->ValidateParameterName(true);
		TestEqual(TEXT("node with too many options gets another name"), TooMuch->ParameterName, FName(TEXT("Full 2")));
		TestTrue(TEXT("its options and connections are untouched"), TooMuch->Options.Num() == 2 && TooMuch->Options[0].Name == TEXT("Extra") && TooMuch->Options[0].Input.Expression == BranchExtra);
		TestTrue(TEXT("the full node is untouched"), Full->GetOptionNames() == FullNames);
	}

	// A node copied the way scripts and paste do it gets bits of its own instead of borrowing the original's.
	UMaterialExpressionEnumStaticSwitch* Pasted = CastChecked<UMaterialExpressionEnumStaticSwitch>(UMaterialEditingLibrary::DuplicateMaterialExpression(Material, nullptr, First));
	Material->PostEditChange();
	TestTrue(TEXT("copied node has its own guid"), Pasted->ExpressionGUID != First->ExpressionGUID);
	TestEqual(TEXT("copied node owns four more bits"), CountBits(Material), 12);
	Material->GetExpressionCollection().RemoveExpression(Pasted);
	Pasted->MarkAsGarbage();
	Material->PostEditChange();
	TestEqual(TEXT("deleting a node removes its bits"), CountBits(Material), 8);
	TestEqual(TEXT("deleting a node keeps the others working"), FindBranches(Instance, 6), FString(TEXT("2,5")));

	// Duplicating the asset remaps the hidden expressions.
	UMaterial* Copy = DuplicateObject<UMaterial>(Material, MakePackage(TEXT("M_Copy")), TEXT("M_Copy"));
	TestEqual(TEXT("copy keeps its bits"), CountBits(Copy), 8);
	for (UMaterialExpression* Expression : Copy->GetExpressions())
	{
		if (const UMaterialExpressionEnumStaticSwitchBit* Bit = Cast<UMaterialExpressionEnumStaticSwitchBit>(Expression))
		{
			TestTrue(TEXT("bit belongs to the copy"), Bit->Owner && Bit->Owner->GetOuter() == Bit->GetOuter());
			TestTrue(TEXT("bit stays hidden"), Bit->SubgraphExpression == Bit);
		}
	}

	// Renaming keeps the selection of existing instances. The fix-up runs on the next frame, as it does in the editor.
	First->SetEditableName(TEXT("Blend Mode"));
	Second->SetEditableName(TEXT("Blend Mode"));
	Material->PreEditChange(nullptr);
	Material->PostEditChange();
	TStrongObjectPtr<UMaterialInstanceConstant> Kept(Instance);
	TStrongObjectPtr<UMaterial> KeptMaterial(Material);
	const uint64 StartFrame = GFrameCounter;
	AddCommand(new FFunctionLatentCommand([this, Kept, KeptMaterial, StartFrame]()
	{
		if (GFrameCounter < StartFrame + 3)
		{
			return false;
		}
		TestEqual(TEXT("selection survives a rename"), FindBranches(Kept.Get(), 6), FString(TEXT("2,5")));
		TestEqual(TEXT("override moved to the new name"), Kept->ScalarParameterValues.Num(), 1);
		TestEqual(TEXT("override name"), Kept->ScalarParameterValues[0].ParameterInfo.Name, FName(TEXT("Blend Mode")));
		TestEqual(TEXT("no stale bits"), Kept->GetStaticParameters().StaticSwitchParameters.Num(), EnumStaticSwitch::NumBits);
		return true;
	}));
	return true;
}

/** The graph allows loops, and the editor asks for pin types before anything is compiled. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchLoopTest, "EnumStaticSwitch.LoopsAreReported", TestFlags)
bool FEnumStaticSwitchLoopTest::RunTest(const FString&)
{
	UMaterial* Material = MakeMaterial(TEXT("M_Loop"));
	UMaterialExpressionEnumStaticSwitch* First = MakeSwitch(Material, nullptr, 2, TEXT("First"));
	UMaterialExpressionEnumStaticSwitch* Second = MakeSwitch(Material, nullptr, 2, TEXT("Second"));
	First->Options[0].Input.Connect(0, Second);
	First->Options[1].Input = FExpressionInput();
	Second->Options[0].Input.Connect(0, First);
	Second->Options[1].Input = FExpressionInput();
	TestEqual(TEXT("type of a loop"), First->GetOutputValueType(0), MCT_Unknown);
	TestEqual(TEXT("type of a pin in a loop"), First->GetInputValueType(1), MCT_Unknown);
	TestFalse(TEXT("loop is no material attributes"), First->IsResultMaterialAttributes(0));
	TestFalse(TEXT("loop is no Substrate material"), Second->IsResultSubstrateMaterial(0));

	AddExpectedMessage(TEXT("Failed to compile Material|Reentrant"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	UMaterialEditingLibrary::ConnectMaterialProperty(First, TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();
	TestFalse(TEXT("loop is a compile error"), GetErrors(Material).IsEmpty());

	// Without the loop everything works again.
	Second->Options[0].Input.Connect(0, MakeBranch(Material, nullptr, 0));
	Material->PostEditChange();
	TestEqual(TEXT("repaired"), FindBranches(Material, 1), FString(TEXT("0")));
	return true;
}

/** Other parameters may have a name that looks like ours. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchForeignTest, "EnumStaticSwitch.OtherParametersAreLeftAlone", TestFlags)
bool FEnumStaticSwitchForeignTest::RunTest(const FString&)
{
	const FName BitName = EnumStaticSwitch::MakeBitName(TEXT("Mode"), 0);
	UMaterial* Material = MakeMaterial(TEXT("M_Foreign"));
	UMaterialExpressionStaticSwitchParameter* Builtin = CastChecked<UMaterialExpressionStaticSwitchParameter>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionStaticSwitchParameter::StaticClass()));
	Builtin->ParameterName = BitName;
	Builtin->A.Connect(0, MakeBranch(Material, nullptr, 0));
	Builtin->B.Connect(0, MakeBranch(Material, nullptr, 1));
	UMaterialEditingLibrary::ConnectMaterialProperty(Builtin, TEXT(""), MP_EmissiveColor);
	UMaterialExpressionScalarParameter* Scalar = CastChecked<UMaterialExpressionScalarParameter>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass()));
	Scalar->ParameterName = TEXT("Mode");
	UMaterialEditingLibrary::ConnectMaterialProperty(Scalar, TEXT(""), MP_WorldPositionOffset);
	Material->PostEditChange();

	UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Foreign"));
	UMaterialEditingLibrary::SetMaterialInstanceStaticSwitchParameterValue(Instance, BitName, true);
	Select(Instance, 0);
	EnumStaticSwitch::SyncInstance(*Instance, EnumStaticSwitch::ETruth::Bits);
	EnumStaticSwitch::SyncInstance(*Instance, EnumStaticSwitch::ETruth::Dropdown);
	TestEqual(TEXT("static switch parameter keeps its override"), FindBranches(Instance, 2), FString(TEXT("0")));
	TestEqual(TEXT("nothing removed"), Instance->GetStaticParameters().StaticSwitchParameters.Num(), 1);

	// A new node avoids the name of the scalar parameter. Giving it that name on purpose is an error, not a silent mix.
	UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, 2, TEXT("Mode"), 2);
	Switch->ValidateParameterName(false);
	TestEqual(TEXT("new node gets a free name"), Switch->ParameterName, FName(TEXT("Mode 2")));
	AddExpectedMessage(TEXT("also the name of a scalar parameter"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	Switch->SetParameterName(TEXT("Mode"));
	UMaterialEditingLibrary::ConnectMaterialProperty(Switch, TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();
	const FString Errors = GetErrors(Material);
	TestTrue(TEXT("conflict is reported: ") + Errors, Errors.Contains(TEXT("also the name of a scalar parameter")));
	return true;
}

/** Everything that matters has to survive on disk, not only in memory. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchSaveTest, "EnumStaticSwitch.SaveAndReload", TestFlags)
bool FEnumStaticSwitchSaveTest::RunTest(const FString&)
{
	UMaterial* Material = MakeMaterial(TEXT("M_Save"));
	UMaterialEditingLibrary::ConnectMaterialProperty(MakeSwitch(Material, nullptr, 4), TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();
	UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Save"));
	Select(Instance, 2);
	const FString MaterialPath = Material->GetPathName();
	const FString InstancePath = Instance->GetPathName();

	auto Reload = [&](bool bWithMaterial)
	{
		TArray<UPackage*> Packages = { Instance->GetPackage() };
		if (bWithMaterial)
		{
			Packages.Add(Material->GetPackage());
		}
		TestTrue(TEXT("unload"), UPackageTools::UnloadPackages(Packages));
		TestNull(TEXT("unloaded"), FindObject<UObject>(nullptr, *InstancePath));
	};
	auto Load = [&]()
	{
		Instance = LoadObject<UMaterialInstanceConstant>(nullptr, *InstancePath);
		Material = LoadObject<UMaterial>(nullptr, *MaterialPath);
		return TestNotNull(TEXT("loaded instance"), Instance) && TestNotNull(TEXT("loaded material"), Material);
	};

	TestTrue(TEXT("save"), SaveAsset(Material) && SaveAsset(Instance));
	Reload(true);
	if (!Load())
	{
		return false;
	}
	TestEqual(TEXT("selection after loading"), FindBranches(Instance, 4), FString(TEXT("2")));

	// This engine function removes every node without a connection, hidden or not, and tells nobody.
	UMaterialEditingLibrary::DeleteUnusedExpressions(Material);
	TestEqual(TEXT("bits were deleted"), CountBits(Material), 0);
	TestTrue(TEXT("save after the cleanup"), SaveAsset(Material));
	Reload(true);
	if (!Load())
	{
		return false;
	}
	TestEqual(TEXT("bits are back"), CountBits(Material), 4);
	TestEqual(TEXT("selection survives the cleanup"), FindBranches(Instance, 4), FString(TEXT("2")));

	// The parameter is renamed while the instance is not loaded.
	Reload(false);
	for (UMaterialExpression* Expression : Material->GetExpressions())
	{
		if (Expression->IsA<UMaterialExpressionEnumStaticSwitch>())
		{
			Expression->SetEditableName(TEXT("Blend Mode"));
			break;
		}
	}
	Material->PostEditChange();
	TestTrue(TEXT("save after the rename"), SaveAsset(Material));
	if (!Load())
	{
		return false;
	}
	float Value = 0.0f;
	TestTrue(TEXT("new name resolves"), Instance->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Blend Mode")), Value));
	TestEqual(TEXT("dropdown after a rename"), Value, 2.0f);
	TestEqual(TEXT("selection after a rename"), FindBranches(Instance, 4), FString(TEXT("2")));

	Reload(true);
	IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(TEXT("/Temp/EnumStaticSwitch")), false, true);
	return true;
}

/** The node takes over the name of a scalar parameter that instances already override. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchReplaceScalarTest, "EnumStaticSwitch.ReplacesScalarParameter", TestFlags)
bool FEnumStaticSwitchReplaceScalarTest::RunTest(const FString&)
{
	UMaterial* Material = MakeMaterial(TEXT("M_Replace"));
	UMaterialExpressionScalarParameter* Scalar = CastChecked<UMaterialExpressionScalarParameter>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass()));
	Scalar->ParameterName = TEXT("Mode");
	UMaterialEditingLibrary::ConnectMaterialProperty(Scalar, TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();
	TStrongObjectPtr<UMaterialInstanceConstant> Instance(MakeInstance(Material, TEXT("MI_Replace")));
	Select(Instance.Get(), 2);
	TestFalse(TEXT("an ordinary scalar is none of our business"), EnumStaticSwitch::UsesEnumStaticSwitch(*Instance));

	UMaterialEditingLibrary::DeleteMaterialExpression(Material, Scalar);
	UMaterialEditingLibrary::ConnectMaterialProperty(MakeSwitch(Material, nullptr, 4), TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();

	const uint64 StartFrame = GFrameCounter;
	AddCommand(new FFunctionLatentCommand([this, Instance, StartFrame]()
	{
		if (GFrameCounter < StartFrame + 3)
		{
			return false;
		}
		TestEqual(TEXT("shader matches the value the dropdown shows"), FindBranches(Instance.Get(), 4), FString(TEXT("2")));
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchFunctionTest, "EnumStaticSwitch.InsideMaterialFunction", TestFlags)
bool FEnumStaticSwitchFunctionTest::RunTest(const FString&)
{
	UMaterialFunction* Function = NewObject<UMaterialFunction>(MakePackage(TEXT("MF_Switch")), TEXT("MF_Switch"), RF_Public | RF_Standalone | RF_Transactional);
	UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(nullptr, Function, 4);
	UMaterialExpressionFunctionOutput* Output = CastChecked<UMaterialExpressionFunctionOutput>(UMaterialEditingLibrary::CreateMaterialExpressionInFunction(Function, UMaterialExpressionFunctionOutput::StaticClass()));
	Output->A.Connect(0, Switch);
	Function->PostEditChange();

	UMaterial* Material = MakeMaterial(TEXT("M_Function"));
	UMaterialExpressionMaterialFunctionCall* Call = CastChecked<UMaterialExpressionMaterialFunctionCall>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionMaterialFunctionCall::StaticClass()));
	Call->SetMaterialFunction(Function);
	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Call);
	Material->PostEditChange();

	UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Function"));
	TestEqual(TEXT("function default"), FindBranches(Material, 4), FString(TEXT("0")));
	Select(Instance, 3);
	TestEqual(TEXT("function option 3"), FindBranches(Instance, 4), FString(TEXT("3")));

	// Rename inside the function and update it the way the material editor's Apply does.
	Switch->SetEditableName(TEXT("Blend Mode"));
	UMaterialEditingLibrary::UpdateMaterialFunction(Function, nullptr);
	TStrongObjectPtr<UMaterialInstanceConstant> Kept(Instance);
	const uint64 StartFrame = GFrameCounter;
	AddCommand(new FFunctionLatentCommand([this, Kept, StartFrame]()
	{
		if (GFrameCounter < StartFrame + 3)
		{
			return false;
		}
		TestEqual(TEXT("selection survives a rename inside the function"), FindBranches(Kept.Get(), 4), FString(TEXT("3")));
		float Value = 0.0f;
		TestTrue(TEXT("new name resolves"), Kept->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Blend Mode")), Value));
		TestEqual(TEXT("dropdown value follows"), Value, 3.0f);
		return true;
	}));
	return true;
}

/** Apply in the editor of a material function copies the expressions back into the asset. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchFunctionEditorTest, "EnumStaticSwitch.MaterialFunctionEditorApply", TestFlags)
bool FEnumStaticSwitchFunctionEditorTest::RunTest(const FString&)
{
	UMaterialFunction* Function = NewObject<UMaterialFunction>(MakePackage(TEXT("MF_Apply")), TEXT("MF_Apply"), RF_Public | RF_Standalone | RF_Transactional);
	UMaterialExpressionFunctionOutput* Output = CastChecked<UMaterialExpressionFunctionOutput>(UMaterialEditingLibrary::CreateMaterialExpressionInFunction(Function, UMaterialExpressionFunctionOutput::StaticClass()));
	Output->A.Connect(0, MakeSwitch(nullptr, Function, 4));
	Function->PostEditChange();

	UMaterial* Material = MakeMaterial(TEXT("M_FunctionApply"));
	UMaterialExpressionMaterialFunctionCall* Call = CastChecked<UMaterialExpressionMaterialFunctionCall>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionMaterialFunctionCall::StaticClass()));
	Call->SetMaterialFunction(Function);
	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Call);
	Material->PostEditChange();
	TStrongObjectPtr<UMaterialInstanceConstant> Instance(MakeInstance(Material, TEXT("MI_FunctionApply")));
	Select(Instance.Get(), 3);

	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	Editors->OpenEditorForAsset(Function);
	IMaterialEditor* Editor = static_cast<IMaterialEditor*>(Editors->FindEditorForAsset(Function, false));
	if (!TestNotNull(TEXT("function editor"), Editor))
	{
		return false;
	}
	UMaterial* Preview = CastChecked<UMaterial>(Editor->GetMaterialInterface());
	TestEqual(TEXT("bits in the preview copy"), CountBits(Preview), 4);
	for (UMaterialExpression* Expression : Preview->GetExpressions())
	{
		if (UMaterialExpressionEnumStaticSwitch* Switch = Cast<UMaterialExpressionEnumStaticSwitch>(Expression))
		{
			Switch->Modify();
			Switch->SetEditableName(TEXT("Blend Mode"));
		}
	}
	Editor->UpdateMaterialAfterGraphChange();
	Editor->MarkMaterialDirty();
	TestTrue(TEXT("apply"), Editor->GetToolkitCommands()->ExecuteAction(FMaterialEditorCommands::Get().Apply.ToSharedRef()));

	const uint64 StartFrame = GFrameCounter;
	AddCommand(new FFunctionLatentCommand([this, Instance, Editors, StartFrame, Call = TStrongObjectPtr<UMaterialExpressionMaterialFunctionCall>(Call)]()
	{
		if (GFrameCounter < StartFrame + 3)
		{
			return false;
		}
		// Apply replaced the function object; the call node refers to the new one.
		const UMaterialFunctionInterface* AppliedFunction = Call->MaterialFunction;
		TestEqual(TEXT("applied function registers the bits"), CountStaticSwitches(Instance.Get()), 4);
		for (const UMaterialExpression* Expression : AppliedFunction->GetExpressions())
		{
			TestTrue(TEXT("every expression belongs to the applied function"), Expression && Expression->GetOuter() == AppliedFunction);
		}
		TestEqual(TEXT("selection survives Apply"), FindBranches(Instance.Get(), 4), FString(TEXT("3")));
		Select(Instance.Get(), 2, TEXT("Blend Mode"));
		TestEqual(TEXT("selection still works after Apply"), FindBranches(Instance.Get(), 4), FString(TEXT("2")));
		Editors->CloseAllAssetEditors();
		return true;
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchNewTranslatorTest, "EnumStaticSwitch.NewMaterialTranslator", TestFlags)
bool FEnumStaticSwitchNewTranslatorTest::RunTest(const FString&)
{
#if ENUM_STATIC_SWITCH_NEW_TRANSLATOR
	// The new translator is still a prototype in 5.9 and off by default.
	const IConsoleVariable* Enable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Material.Translator.EnableNew"));
	if (!Enable || Enable->GetInt() == 0)
	{
		AddInfo(TEXT("SKIPPED: run with -dpcvars=r.Material.Translator.EnableNew=1 to cover the new translator"));
		return true;
	}

	UMaterial* Material = MakeMaterial(TEXT("M_NewTranslator"));
	Material->bEnableNewHLSLGeneratorOverridden = true;
	Material->bEnableNewHLSLGenerator = true;
	UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, 4);
	UMaterialEditingLibrary::ConnectMaterialProperty(Switch, TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();
	TestTrue(TEXT("new translator active"), Material->IsUsingNewHLSLGenerator());

	UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_NewTranslator"));
	for (int32 Index = 0; Index < 4; ++Index)
	{
		Select(Instance, Index);
		FMaterialResource* Resource = Instance->GetMaterialResource(GMaxRHIShaderPlatform);
		Resource->FinishCompilation();
		TestEqual(FString::Printf(TEXT("no errors for option %d"), Index), FString::Join(Resource->GetCompileErrors(), TEXT("|")), FString());
		TestEqual(FString::Printf(TEXT("option %d"), Index), FindBranches(Instance, 4), FString::FromInt(Index));
	}
#else
	AddInfo(TEXT("SKIPPED: plugins cannot support the new translator before 5.9"));
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchInstanceEditorTest, "EnumStaticSwitch.InstanceEditorDropdown", TestFlags)
bool FEnumStaticSwitchInstanceEditorTest::RunTest(const FString&)
{
	UMaterial* Material = MakeMaterial(TEXT("M_Editor"));
	UMaterialExpressionEnumStaticSwitch* Switch = MakeSwitch(Material, nullptr, 5);
	UMaterialEditingLibrary::ConnectMaterialProperty(Switch, TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();
	UMaterialInstanceConstant* Instance = MakeInstance(Material, TEXT("MI_Editor"));

	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!TestTrue(TEXT("instance editor opens"), Editors->OpenEditorForAsset(Instance)))
	{
		return false;
	}

	UMaterialEditorInstanceConstant* Editor = nullptr;
	for (TObjectIterator<UMaterialEditorInstanceConstant> It; It; ++It)
	{
		Editor = It->SourceInstance == Instance ? *It : Editor;
	}
	UDEditorScalarParameterValue* Dropdown = nullptr;
	if (TestNotNull(TEXT("editor object"), Editor))
	{
		for (FEditorParameterGroup& Group : Editor->ParameterGroups)
		{
			for (UDEditorParameterValue* Parameter : Group.Parameters)
			{
				if (Parameter->ParameterInfo.Name == TEXT("Mode"))
				{
					Dropdown = Cast<UDEditorScalarParameterValue>(Parameter);
				}
			}
		}
		for (const FMaterialParameterInfo& Visible : Editor->VisibleExpressions)
		{
			FName Name;
			int32 Bit;
			TestFalse(TEXT("hidden bits are not listed"), EnumStaticSwitch::ParseBitName(Visible.Name, Name, Bit));
		}
	}
	if (TestNotNull(TEXT("dropdown parameter"), Dropdown))
	{
		TestTrue(TEXT("entries come from the node"), Dropdown->Enumeration.LoadSynchronous() == Switch);

		// The engine announces modifications once per frame, so the later edits also cover the fallback path.
		for (const int32 Index : { 3, 1, 4, 0, 2 })
		{
			Dropdown->bOverride = true;
			Dropdown->ParameterValue = Index;
			Editor->PostEditChange();
			TestEqual(FString::Printf(TEXT("dropdown option %d"), Index), FindBranches(Instance, 5), FString::FromInt(Index));
		}
		Dropdown->bOverride = false;
		Editor->PostEditChange();
		TestEqual(TEXT("override switched off"), FindBranches(Instance, 5), FString(TEXT("0")));
	}
	Editors->CloseAllEditorsForAsset(Instance);
	return true;
}

/** Edits the option list in a real material editor. Every connection has to stay with its option. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchEditOptionsTest, "EnumStaticSwitch.ConnectionsFollowOptions", TestFlags)
bool FEnumStaticSwitchEditOptionsTest::RunTest(const FString&)
{
	// Two nodes with the same name: the second one has to follow the edits of the first.
	UMaterial* Material = MakeMaterial(TEXT("M_EditOptions"));
	UMaterialEditingLibrary::ConnectMaterialProperty(MakeSwitch(Material, nullptr, 4, TEXT("Mode"), 0), TEXT(""), MP_EmissiveColor);
	UMaterialEditingLibrary::ConnectMaterialProperty(MakeSwitch(Material, nullptr, 4, TEXT("Mode"), 4), TEXT(""), MP_WorldPositionOffset);
	Material->PostEditChange();
	TStrongObjectPtr<UMaterialInstanceConstant> Instance(MakeInstance(Material, TEXT("MI_EditOptions")));
	Select(Instance.Get(), 2);

	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	Editors->OpenEditorForAsset(Material);
	IMaterialEditor* Editor = static_cast<IMaterialEditor*>(Editors->FindEditorForAsset(Material, false));
	if (!TestNotNull(TEXT("material editor"), Editor))
	{
		return false;
	}
	TArray<UMaterialExpressionEnumStaticSwitch*> Switches;
	for (UMaterialExpression* Expression : CastChecked<UMaterial>(Editor->GetMaterialInterface())->GetExpressions())
	{
		if (UMaterialExpressionEnumStaticSwitch* Switch = Cast<UMaterialExpressionEnumStaticSwitch>(Expression))
		{
			Switches.Add(Switch);
		}
	}
	if (!TestEqual(TEXT("two nodes"), Switches.Num(), 2))
	{
		return false;
	}

	// Lists for each option the branch it leads to, first as stored in the expression, then as drawn in the graph.
	auto Describe = [](const UMaterialExpressionEnumStaticSwitch* Switch)
	{
		auto GetBranch = [](const UMaterialExpression* Expression)
		{
			const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expression);
			for (int32 Index = 0; Custom && Index < 8; ++Index)
			{
				if (Custom->Code.Contains(Marker(Index)))
				{
					return FString::FromInt(Index % 4);
				}
			}
			return FString(TEXT("-"));
		};
		FString Stored, Drawn;
		for (const FEnumStaticSwitchOption& Option : Switch->Options)
		{
			Stored += GetBranch(Option.Input.Expression);
		}
		for (const UEdGraphPin* Pin : Switch->GraphNode->Pins)
		{
			if (Pin->Direction == EGPD_Input)
			{
				Drawn += Pin->LinkedTo.IsEmpty() ? TEXT("-") : TEXT("");
				for (const UEdGraphPin* Link : Pin->LinkedTo)
				{
					Drawn += GetBranch(CastChecked<UMaterialGraphNode>(Link->GetOwningNode())->MaterialExpression);
				}
			}
		}
		return Stored + TEXT(" ") + Drawn;
	};
	auto Check = [&](const FString& What, const FString& Expected)
	{
		Editor->UpdateMaterialAfterGraphChange();
		for (int32 Index = 0; Index < 2; ++Index)
		{
			TestEqual(FString::Printf(TEXT("%s, node %d"), *What, Index), Describe(Switches[Index]), Expected + TEXT(" ") + Expected);
		}
		TestTrue(What + TEXT(", same list"), Switches[0]->GetOptionNames() == Switches[1]->GetOptionNames());
	};
	auto Edit = [&](const FString& What, const FString& Expected, TFunctionRef<void(TArray<FEnumStaticSwitchOption>&)> Change)
	{
		FProperty* Property = FindFProperty<FProperty>(UMaterialExpressionEnumStaticSwitch::StaticClass(), GET_MEMBER_NAME_CHECKED(UMaterialExpressionEnumStaticSwitch, Options));
		GEditor->BeginTransaction(FText::FromString(What));
		Switches[0]->PreEditChange(Property);
		Change(Switches[0]->Options);
		FPropertyChangedEvent Event(Property);
		Switches[0]->PostEditChangeProperty(Event);
		Editor->UpdateMaterialAfterGraphChange();
		GEditor->EndTransaction();
		Check(What, Expected);
	};
	auto TryEdit = [&](const FString& What, const FString& Expected, TFunctionRef<void(TArray<FEnumStaticSwitchOption>&)> Change)
	{
		Edit(What, Expected, Change);
		GEditor->UndoTransaction();
		Check(TEXT("undo ") + What, TEXT("0123"));
		GEditor->RedoTransaction();
		Check(TEXT("redo ") + What, Expected);
		GEditor->UndoTransaction();
		Check(TEXT("second undo ") + What, TEXT("0123"));
	};

	Check(TEXT("before"), TEXT("0123"));
	TryEdit(TEXT("remove first"), TEXT("123"), [](TArray<FEnumStaticSwitchOption>& Options) { Options.RemoveAt(0); });
	TryEdit(TEXT("remove last"), TEXT("012"), [](TArray<FEnumStaticSwitchOption>& Options) { Options.RemoveAt(3); });
	TryEdit(TEXT("insert"), TEXT("0-123"), [](TArray<FEnumStaticSwitchOption>& Options) { Options.InsertDefaulted(1); });
	TryEdit(TEXT("append"), TEXT("0123-"), [](TArray<FEnumStaticSwitchOption>& Options) { Options.AddDefaulted(); });
	TryEdit(TEXT("reorder"), TEXT("3120"), [](TArray<FEnumStaticSwitchOption>& Options) { Options.Swap(0, 3); });
	TryEdit(TEXT("rename"), TEXT("0123"), [](TArray<FEnumStaticSwitchOption>& Options) { Options[1].Name = TEXT("Renamed"); });
	Edit(TEXT("remove second"), TEXT("023"), [](TArray<FEnumStaticSwitchOption>& Options) { Options.RemoveAt(1); });

	Editor->MarkMaterialDirty();
	TestTrue(TEXT("apply"), Editor->GetToolkitCommands()->ExecuteAction(FMaterialEditorCommands::Get().Apply.ToSharedRef()));
	const uint64 StartFrame = GFrameCounter;
	AddCommand(new FFunctionLatentCommand([this, Instance, Editors, StartFrame]()
	{
		if (GFrameCounter < StartFrame + 3)
		{
			return false;
		}
		TestEqual(TEXT("the third option leads to the last branch"), FindBranches(Instance.Get(), 8), FString(TEXT("3,7")));
		Editors->CloseAllAssetEditors();
		return true;
	}));
	return true;
}

/** Paste, undo, rename and Apply in a real material editor while the instance editor is open next to it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnumStaticSwitchMaterialEditorTest, "EnumStaticSwitch.MaterialEditorRoundTrip", TestFlags)
bool FEnumStaticSwitchMaterialEditorTest::RunTest(const FString&)
{
	UMaterial* Material = MakeMaterial(TEXT("M_RoundTrip"));
	UMaterialEditingLibrary::ConnectMaterialProperty(MakeSwitch(Material, nullptr, 4), TEXT(""), MP_EmissiveColor);
	Material->PostEditChange();
	TStrongObjectPtr<UMaterialInstanceConstant> Instance(MakeInstance(Material, TEXT("MI_RoundTrip")));
	Select(Instance.Get(), 2);
	// The engine only updates direct children of a material after a rename.
	TStrongObjectPtr<UMaterialInstanceConstant> Child(MakeInstance(Instance.Get(), TEXT("MI_RoundTripChild")));
	Select(Child.Get(), 3);

	UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	Editors->OpenEditorForAsset(Material);
	Editors->OpenEditorForAsset(Instance.Get());
	IMaterialEditor* Editor = static_cast<IMaterialEditor*>(Editors->FindEditorForAsset(Material, false));
	if (!TestNotNull(TEXT("material editor"), Editor))
	{
		return false;
	}

	// The editor works on a copy of the material.
	UMaterial* Preview = CastChecked<UMaterial>(Editor->GetMaterialInterface());
	UMaterialGraphNode* SwitchNode = nullptr;
	for (UEdGraphNode* Node : Preview->MaterialGraph->Nodes)
	{
		if (UMaterialGraphNode* MaterialNode = Cast<UMaterialGraphNode>(Node))
		{
			TestFalse(TEXT("hidden bits are not drawn"), MaterialNode->MaterialExpression->IsA<UMaterialExpressionEnumStaticSwitchBit>());
			SwitchNode = MaterialNode->MaterialExpression->IsA<UMaterialExpressionEnumStaticSwitch>() ? MaterialNode : SwitchNode;
		}
	}
	if (!TestNotNull(TEXT("switch node"), SwitchNode))
	{
		return false;
	}
	TestEqual(TEXT("one pin per option"), SwitchNode->GetAllPins().FilterByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Input; }).Num(), 4);
	TestEqual(TEXT("bits in the preview copy"), CountBits(Preview), 4);
	TestEqual(TEXT("bits are not listed in the Parameters panel"), CountStaticSwitches(Preview), 0);
	TestEqual(TEXT("bits are parameters of the asset"), CountStaticSwitches(Material), 4);

	// Copy and paste. Same calls as FMaterialEditor::PasteNodesHere, without touching the clipboard.
	GEditor->BeginTransaction(INVTEXT("Paste enum switch"));
	Preview->Modify();
	Preview->GetEditorOnlyData()->Modify();
	Preview->MaterialGraph->Modify();
	FString Text;
	SwitchNode->PrepareForCopying();
	FEdGraphUtilities::ExportNodesToText({ SwitchNode }, Text);
	SwitchNode->PostCopyNode();
	TSet<UEdGraphNode*> PastedNodes;
	FEdGraphUtilities::ImportNodesFromText(Preview->MaterialGraph, Text, PastedNodes);
	TestEqual(TEXT("one node pasted"), PastedNodes.Num(), 1);
	for (UEdGraphNode* Node : PastedNodes)
	{
		UMaterialExpression* Expression = CastChecked<UMaterialGraphNode>(Node)->MaterialExpression;
		Expression->Material = Preview;
		Expression->Function = nullptr;
		Expression->SubgraphExpression = Preview->MaterialGraph->SubgraphExpression;
		Expression->ValidateParameterName();
		Preview->GetExpressionCollection().AddExpression(Expression);
		Expression->PostCopyNode({ Expression });
		TestEqual(TEXT("pasted node keeps the name"), Expression->GetParameterName(), FName(TEXT("Mode")));
	}
	Editor->UpdateMaterialAfterGraphChange();
	GEditor->EndTransaction();
	TestEqual(TEXT("pasted node has its own bits"), CountBits(Preview), 8);
	for (const UMaterialExpression* Expression : Preview->GetExpressions())
	{
		if (const UMaterialExpressionEnumStaticSwitchBit* Bit = Cast<UMaterialExpressionEnumStaticSwitchBit>(Expression))
		{
			TestTrue(TEXT("bit lives in the material, not in a graph node"), Bit->GetOuter() == Bit->Owner->GetOuter() && !Bit->GetTypedOuter<UEdGraph>());
		}
	}

	GEditor->UndoTransaction();
	Editor->UpdateMaterialAfterGraphChange();
	TestEqual(TEXT("undo removes the pasted bits"), CountBits(Preview), 4);
	GEditor->RedoTransaction();
	Editor->UpdateMaterialAfterGraphChange();
	TestEqual(TEXT("redo restores them"), CountBits(Preview), 8);
	GEditor->UndoTransaction();
	Editor->UpdateMaterialAfterGraphChange();
	TestEqual(TEXT("second undo"), CountBits(Preview), 4);

	// The options were extended between copy and paste: the pasted node takes over the current list.
	auto FindSwitchNode = [Preview]()
	{
		UMaterialGraphNode* Found = nullptr;
		for (UEdGraphNode* Node : Preview->MaterialGraph->Nodes)
		{
			UMaterialGraphNode* MaterialNode = Cast<UMaterialGraphNode>(Node);
			Found = MaterialNode && MaterialNode->MaterialExpression->IsA<UMaterialExpressionEnumStaticSwitch>() ? MaterialNode : Found;
		}
		return Found;
	};
	auto CountInputs = [](const UEdGraphNode* Node)
	{
		return Node->GetAllPins().FilterByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Input; }).Num();
	};
	GEditor->BeginTransaction(INVTEXT("Extend and paste"));
	Preview->Modify();
	Preview->GetEditorOnlyData()->Modify();
	Preview->MaterialGraph->Modify();
	{
		UMaterialExpressionEnumStaticSwitch* Original = CastChecked<UMaterialExpressionEnumStaticSwitch>(FindSwitchNode()->MaterialExpression);
		Original->Modify();
		TArray<FName> Names = Original->GetOptionNames();
		Names.Add(TEXT("Added"));
		Original->SetOptions(Names);
		SwitchNode = FindSwitchNode();
		TSet<UEdGraphNode*> LatePasted;
		FEdGraphUtilities::ImportNodesFromText(Preview->MaterialGraph, Text, LatePasted);
		for (UEdGraphNode* Node : LatePasted)
		{
			UMaterialExpression* Expression = CastChecked<UMaterialGraphNode>(Node)->MaterialExpression;
			Expression->Material = Preview;
			Expression->Function = nullptr;
			Expression->SubgraphExpression = Preview->MaterialGraph->SubgraphExpression;
			Expression->ValidateParameterName();
			Preview->GetExpressionCollection().AddExpression(Expression);
			Expression->PostCopyNode({ Expression });
			TestEqual(TEXT("late paste takes over the options"), CastChecked<UMaterialExpressionEnumStaticSwitch>(Expression)->Options.Num(), 5);
			TestEqual(TEXT("late paste shows a pin for each"), CountInputs(Node), 5);
		}
	}
	TestEqual(TEXT("late paste leaves the original alone"), CountInputs(SwitchNode), 5);
	Editor->UpdateMaterialAfterGraphChange();
	GEditor->EndTransaction();
	GEditor->UndoTransaction();
	Editor->UpdateMaterialAfterGraphChange();
	TestEqual(TEXT("undo of the late paste"), CountBits(Preview), 4);
	TestEqual(TEXT("undo restores the options"), CountInputs(FindSwitchNode()), 4);

	// Rename in the graph, then press Apply.
	SwitchNode = FindSwitchNode();
	SwitchNode->OnRenameNode(TEXT("Blend Mode"));
	Editor->UpdateMaterialAfterGraphChange();
	Editor->MarkMaterialDirty();
	TestTrue(TEXT("apply"), Editor->GetToolkitCommands()->ExecuteAction(FMaterialEditorCommands::Get().Apply.ToSharedRef()));

	const FString MaterialPath = Material->GetPathName();
	const uint64 StartFrame = GFrameCounter;
	AddCommand(new FFunctionLatentCommand([this, Instance, MaterialPath, StartFrame, Editors, Child]()
	{
		if (GFrameCounter < StartFrame + 3)
		{
			return false;
		}
		UMaterial* Applied = FindObject<UMaterial>(nullptr, *MaterialPath);
		if (TestNotNull(TEXT("applied material"), Applied))
		{
			TestEqual(TEXT("applied material has the bits"), CountBits(Applied), 4);
			TestEqual(TEXT("applied material registers the bits"), CountStaticSwitches(Applied), 4);
			TestTrue(TEXT("instance uses the applied material"), Instance->Parent == Applied);
		}
		TestEqual(TEXT("child of the instance keeps its own option"), FindBranches(Child.Get(), 4), FString(TEXT("3")));
		TestEqual(TEXT("instance keeps its option after rename and Apply"), FindBranches(Instance.Get(), 4), FString(TEXT("2")));

		bool bFoundInEditor = false;
		for (TObjectIterator<UMaterialEditorInstanceConstant> It; It; ++It)
		{
			if (It->SourceInstance != Instance.Get())
			{
				continue;
			}
			for (const FEditorParameterGroup& Group : It->ParameterGroups)
			{
				for (const UDEditorParameterValue* Parameter : Group.Parameters)
				{
					const UDEditorScalarParameterValue* Dropdown = Cast<UDEditorScalarParameterValue>(Parameter);
					if (Dropdown && Dropdown->ParameterInfo.Name == TEXT("Blend Mode"))
					{
						bFoundInEditor = true;
						TestTrue(TEXT("open instance editor still shows the override"), static_cast<bool>(Dropdown->bOverride));
						TestEqual(TEXT("open instance editor still shows the option"), FMath::RoundToInt32(Dropdown->ParameterValue), 2);
					}
				}
			}
		}
		TestTrue(TEXT("open instance editor picked up the new name"), bFoundInEditor);
		Editors->CloseAllAssetEditors();
		return true;
	}));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
