// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"
#include "MaterialExpressionIO.h"
#include "Materials/MaterialEnumeration.h"
#include "Materials/MaterialExpressionParameter.h"
#include "MaterialValueType.h"
#include "Misc/EngineVersionComparison.h"
#include "MaterialExpressionEnumStaticSwitch.generated.h"

#if UE_VERSION_OLDER_THAN(5, 8, 0)
#error Enum Static Switch needs Unreal Engine 5.8 or newer.
#endif

/** The emitter of the experimental new material translator is only exported to plugins since 5.9. */
#define ENUM_STATIC_SWITCH_NEW_TRANSLATOR (!UE_VERSION_OLDER_THAN(5, 9, 0))

class UMaterialExpressionEnumStaticSwitch;
struct FMaterialExpressionCollection;

/** One entry of the dropdown and the input pin that belongs to it. */
USTRUCT()
struct FEnumStaticSwitchOption
{
	GENERATED_BODY()

	/** Shown on the pin and in the material instance dropdown. */
	UPROPERTY(EditAnywhere, Category = "Option")
	FName Name;

	UPROPERTY()
	FExpressionInput Input;
};

/**
 * Hidden companion of the switch node. The engine registers one parameter per expression, so each bit
 * of the selected index needs an expression of its own. Never shown in the graph or in the node palette.
 */
UCLASS(MinimalAPI, collapsecategories, hidecategories = Object, meta = (Private))
class UMaterialExpressionEnumStaticSwitchBit : public UMaterialExpressionParameter
{
	GENERATED_BODY()

public:
	UMaterialExpressionEnumStaticSwitchBit(const FObjectInitializer& ObjectInitializer);

	UPROPERTY()
	TObjectPtr<UMaterialExpressionEnumStaticSwitch> Owner;

	UPROPERTY()
	int32 BitIndex = 0;

	virtual bool IsAllowedIn(const UObject* MaterialOrFunction) const override { return false; }

#if WITH_EDITOR
	virtual int32 Compile(FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void Build(MIR::FEmitter& Emitter) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual EMaterialValueType GetOutputValueType(int32 OutputIndex) override { return MCT_StaticBool; }
	virtual bool IsStaticExpression() const override { return true; }
	virtual bool GetParameterValue(FMaterialParameterMetadata& OutMeta) const override;
	virtual bool MatchesSearchQuery(const TCHAR* SearchQuery) override { return false; }
	virtual bool CanRenameNode() const override { return false; }
	virtual FString GetEditableName() const override { return ParameterName.ToString(); }
	virtual void SetEditableName(const FString& NewName) override {}
	virtual void ValidateParameterName(const bool bAllowDuplicateName) override {}
#endif
};

/**
 * Static switch with any number of named options (2 to 16).
 *
 * - Material instances show one dropdown for it.
 * - Only the selected input is translated; the others never reach the shader.
 * - Inputs can be numeric values, texture objects, material attributes or Substrate data.
 * - Nodes that share a parameter name are driven by the same dropdown.
 */
UCLASS(MinimalAPI, collapsecategories, hidecategories = Object, meta = (DisplayName = "Static Switch (Enum)", MIR_OnDemandInputRequest))
class UMaterialExpressionEnumStaticSwitch : public UMaterialExpressionParameter, public IMaterialEnumerationProvider
{
	GENERATED_BODY()

public:
	UMaterialExpressionEnumStaticSwitch(const FObjectInitializer& ObjectInitializer);

	/** The dropdown entries, top to bottom. Material instances store the position, so append new options at the end. */
	UPROPERTY(EditAnywhere, Category = MaterialExpressionParameter, meta = (TitleProperty = "Name"))
	TArray<FEnumStaticSwitchOption> Options;

	/** Used by the material itself and by instances that do not override the parameter. */
	UPROPERTY(EditAnywhere, Category = MaterialExpressionParameter, meta = (GetOptions = "GetOptionNames"))
	FName DefaultOption;

	UPROPERTY()
	int32 DefaultIndex = 0;

	UFUNCTION()
	ENUMSTATICSWITCH_API TArray<FName> GetOptionNames() const;

	//~ Begin IMaterialEnumerationProvider
	virtual bool ResolveValue(FName EntryName, int32& OutValue, int32 DefaultValue = 0) const override;
	virtual void ForEachEntry(TFunctionRef<void(FName Name, int32 Value)> Iterator) const override;
	//~ End IMaterialEnumerationProvider

#if WITH_EDITOR
	/** Replaces the option list. A connection follows the name of its option; a renamed option keeps the connection of its position. */
	UFUNCTION(BlueprintCallable, Category = "Material Editing")
	ENUMSTATICSWITCH_API void SetOptions(const TArray<FName>& Names, int32 InDefaultIndex = 0);

	/** Creates or repairs the hidden static bools. Safe to call at any time in the editor. Returns true if some were missing. */
	ENUMSTATICSWITCH_API bool EnsureStaticBits();

	/** Gives every switch node in a material or function its hidden bools and removes those whose node is gone. Returns true if something changed. */
	static ENUMSTATICSWITCH_API bool RepairCollection(FMaterialExpressionCollection& Collection);

	//~ Begin UObject
	using Super::PreEditChange;
	virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
	//~ End UObject

	//~ Begin UMaterialExpression
	virtual int32 Compile(FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void Build(MIR::FEmitter& Emitter) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual FText GetCreationName() const override;
	virtual FText GetKeywords() const override;
	virtual FExpressionInput* GetInput(int32 InputIndex) override;
	virtual FName GetInputName(int32 InputIndex) const override;
	virtual bool IsInputConnectionRequired(int32 InputIndex) const override { return false; }
	virtual EMaterialValueType GetInputValueType(int32 InputIndex) override;
	virtual EMaterialValueType GetOutputValueType(int32 OutputIndex) override;
	virtual bool IsStaticExpression() const override { return true; }
	virtual bool IsResultMaterialAttributes(int32 OutputIndex) override;
	virtual bool IsResultSubstrateMaterial(int32 OutputIndex) override;
	virtual void GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex) override;
	virtual FSubstrateOperator* SubstrateGenerateMaterialTopologyTree(FSubstrateTranslatorDataInterface& SubstrateTranslatorData, UMaterialExpression* Parent, int32 OutputIndex) override;
	virtual bool GetParameterValue(FMaterialParameterMetadata& OutMeta) const override;
	virtual bool SetParameterValue(const FName& Name, const FMaterialParameterMetadata& Meta, EMaterialExpressionSetParameterValueFlags Flags) override;
	virtual bool MatchesSearchQuery(const TCHAR* SearchQuery) override;
	virtual FString GetEditableName() const override;
	virtual void SetEditableName(const FString& NewName) override;
	virtual void SetParameterName(const FName& Name) override;
	virtual void ValidateParameterName(const bool bAllowDuplicateName) override;
	//~ End UMaterialExpression
#endif

private:
	UPROPERTY()
	TArray<TObjectPtr<UMaterialExpressionEnumStaticSwitchBit>> StaticBits;

#if WITH_EDITOR
	FMaterialExpressionCollection* FindCollection(UObject*& OutAsset) const;
	void SanitizeOptions();
	TArray<UMaterialExpressionEnumStaticSwitch*> FindNodesWithSameName() const;
	void PropagateToNodesWithSameName();
	void JoinNodesWithSameName();
	bool IsNameOfScalarParameter(FName Name) const;
	void RefreshGraphNode(const TArray<FName>& OldNames);
	int32 ResolveIndex(FMaterialCompiler* Compiler) const;
#if ENUM_STATIC_SWITCH_NEW_TRANSLATOR
	int32 ResolveIndexMIR(MIR::FEmitter& Emitter, bool bInGraph) const;
#endif
	EMaterialValueType FindConnectedType(int32 SkipIndex) const;

	/** Option names when an edit was announced, to find out afterwards which option moved where. */
	TArray<FName> NamesBeforeEdit;
#endif
};
