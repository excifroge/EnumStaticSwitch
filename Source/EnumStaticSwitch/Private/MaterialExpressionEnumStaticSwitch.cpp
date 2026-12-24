// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

#include "MaterialExpressionEnumStaticSwitch.h"

#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EnumStaticSwitchNaming.h"
#include "MaterialCompiler.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialParameters.h"
#include "StaticParameterSet.h"

#if WITH_EDITOR && ENUM_STATIC_SWITCH_NEW_TRANSLATOR
#include "Materials/MIR/MIREmitter.h"
#include "Materials/MaterialAggregate.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialExpressionEnumStaticSwitch)

#define LOCTEXT_NAMESPACE "EnumStaticSwitch"

//
// UMaterialExpressionEnumStaticSwitchBit
//

UMaterialExpressionEnumStaticSwitchBit::UMaterialExpressionEnumStaticSwitchBit(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bIsParameterExpression = true;
#if WITH_EDITORONLY_DATA
	bHidePreviewWindow = true;
#endif
}

#if WITH_EDITOR

int32 UMaterialExpressionEnumStaticSwitchBit::Compile(FMaterialCompiler* Compiler, int32 OutputIndex)
{
	const int32 Index = IsValid(Owner) ? Owner->DefaultIndex : 0;
	return Compiler->StaticBoolParameter(ParameterName, EnumStaticSwitch::GetBit(Index, BitIndex));
}

void UMaterialExpressionEnumStaticSwitchBit::Build(MIR::FEmitter& Emitter)
{
#if ENUM_STATIC_SWITCH_NEW_TRANSLATOR
	Emitter.Output(0, Emitter.ConstantBool(EnumStaticSwitch::GetBit(IsValid(Owner) ? Owner->DefaultIndex : 0, BitIndex)));
#else
	UMaterialExpression::Build(Emitter); // Reports the expression as unsupported
#endif
}

void UMaterialExpressionEnumStaticSwitchBit::GetCaption(TArray<FString>& OutCaptions) const
{
	OutCaptions.Add(ParameterName.ToString());
}

bool UMaterialExpressionEnumStaticSwitchBit::GetParameterValue(FMaterialParameterMetadata& OutMeta) const
{
	// The owner may have been deleted from the graph; in that case this expression is inert.
	if (!IsValid(Owner))
	{
		return false;
	}
	// An open material editor works on a copy in the transient package. Only instances need the bits, and they refer
	// to the real asset. Registering them for the copy would list them in the Parameters panel of the editor.
	if (GetPackage() == GetTransientPackage())
	{
		return false;
	}

	Super::GetParameterValue(OutMeta);
	OutMeta.Value = EnumStaticSwitch::GetBit(Owner->DefaultIndex, BitIndex);
	// The Layer Parameters panel shows a heading for every group, even if all of its parameters are hidden, so share the group
	// of the dropdown. Without a group of its own the engine puts the dropdown of a layer or blend under this default name.
	// Global parameters have other default names and must not use this one: the engine tells groups apart by name only, and one
	// global parameter moves the whole group, with the parameters of all layers, to the details.
	OutMeta.Group = Owner->Group;
	UMaterialFunction* OuterFunction = GetTypedOuter<UMaterialFunction>(); // The member "Function" is not always filled in
	if (OutMeta.Group.IsNone() && OuterFunction && OuterFunction->GetMaterialFunctionUsage() != EMaterialFunctionUsage::Default)
	{
		OutMeta.Group = TEXT("Scalar Parameter Values");
	}
	return true;
}

#endif // WITH_EDITOR

//
// UMaterialExpressionEnumStaticSwitch
//

UMaterialExpressionEnumStaticSwitch::UMaterialExpressionEnumStaticSwitch(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ParameterName = TEXT("Mode");
	bIsParameterExpression = true;

	Options.SetNum(EnumStaticSwitch::MinOptions);
	Options[0].Name = TEXT("Key0");
	Options[1].Name = TEXT("Key1");
	DefaultOption = Options[0].Name;

#if WITH_EDITORONLY_DATA
	MenuCategories.Add(LOCTEXT("ParametersCategory", "Parameters"));
	MenuCategories.Add(LOCTEXT("UtilityCategory", "Utility"));
	Outputs.Reset();
	Outputs.Add(FExpressionOutput(TEXT("")));
#endif
}

TArray<FName> UMaterialExpressionEnumStaticSwitch::GetOptionNames() const
{
	TArray<FName> Names;
	for (const FEnumStaticSwitchOption& Option : Options)
	{
		Names.Add(Option.Name);
	}
	return Names;
}

bool UMaterialExpressionEnumStaticSwitch::ResolveValue(FName EntryName, int32& OutValue, int32 DefaultValue) const
{
	const int32 Index = Options.IndexOfByPredicate([EntryName](const FEnumStaticSwitchOption& Option) { return Option.Name == EntryName; });
	OutValue = Index == INDEX_NONE ? DefaultValue : Index;
	return Index != INDEX_NONE;
}

void UMaterialExpressionEnumStaticSwitch::ForEachEntry(TFunctionRef<void(FName Name, int32 Value)> Iterator) const
{
	for (int32 Index = 0; Index < Options.Num(); ++Index)
	{
		Iterator(Options[Index].Name, Index);
	}
}

#if WITH_EDITOR

namespace
{
	EMaterialValueType GetConnectedValueType(const FExpressionInput& Input)
	{
		const FExpressionInput Traced = Input.GetTracedInput();
		if (!Traced.Expression)
		{
			return MCT_Unknown;
		}
		if (Traced.Expression->IsResultMaterialAttributes(Traced.OutputIndex))
		{
			return MCT_MaterialAttributes;
		}
		if (Traced.Expression->IsResultSubstrateMaterial(Traced.OutputIndex))
		{
			return MCT_Substrate;
		}
		return Traced.Expression->GetOutputValueType(Traced.OutputIndex);
	}

	/**
	 * Questions about types are passed on to the connected nodes, which may be switches again. The graph only warns about
	 * loops, it does not prevent them, so every function that asks its inputs has to stop when it meets itself.
	 */
	struct FLoopGuard
	{
		explicit FLoopGuard(const UMaterialExpression* Node) : bLoop(GetStack().Contains(Node)) { GetStack().Push(Node); }
		~FLoopGuard() { GetStack().Pop(EAllowShrinking::No); }

		const bool bLoop;

	private:
		static TArray<const UMaterialExpression*>& GetStack()
		{
			static thread_local TArray<const UMaterialExpression*> Stack;
			return Stack;
		}
	};

	/**
	 * For each new option the index of the old option whose connection it takes over, or INDEX_NONE. The name decides. A name
	 * that did not exist before belongs to a renamed option if the option at the same position is gone, otherwise it is new.
	 */
	TArray<int32> MatchOptions(const TArray<FName>& OldNames, const TArray<FName>& NewNames)
	{
		TArray<int32> Result;
		for (int32 Index = 0; Index < NewNames.Num(); ++Index)
		{
			int32 OldIndex = OldNames.IndexOfByKey(NewNames[Index]);
			if (OldIndex == INDEX_NONE && OldNames.IsValidIndex(Index) && !NewNames.Contains(OldNames[Index]))
			{
				OldIndex = Index;
			}
			Result.Add(OldIndex);
		}
		return Result;
	}
}

//
// Options
//

void UMaterialExpressionEnumStaticSwitch::SanitizeOptions()
{
	if (Options.Num() > EnumStaticSwitch::MaxOptions)
	{
		Options.SetNum(EnumStaticSwitch::MaxOptions);
	}
	while (Options.Num() < EnumStaticSwitch::MinOptions)
	{
		Options.AddDefaulted();
	}

	TSet<FName> Used;
	for (int32 Index = 0; Index < Options.Num(); ++Index)
	{
		FName Name = Options[Index].Name;
		if (Name.IsNone())
		{
			Name = FName(*FString::Printf(TEXT("Key%d"), Index));
		}
		const FString Base = Name.ToString();
		for (int32 Suffix = 2; Used.Contains(Name); ++Suffix)
		{
			Name = FName(*FString::Printf(TEXT("%s (%d)"), *Base, Suffix));
		}
		Used.Add(Name);
		Options[Index].Name = Name;
	}

	DefaultIndex = FMath::Clamp(DefaultIndex, 0, Options.Num() - 1);
	DefaultOption = Options[DefaultIndex].Name;
}

void UMaterialExpressionEnumStaticSwitch::SetOptions(const TArray<FName>& Names, int32 InDefaultIndex)
{
	const TArray<FName> OldNames = GetOptionNames();
	const TArray<FEnumStaticSwitchOption> OldOptions = Options;
	Options.Reset();
	for (const FName Name : Names)
	{
		Options.AddDefaulted_GetRef().Name = Name;
	}
	DefaultIndex = InDefaultIndex;
	SanitizeOptions();

	const TArray<int32> Matches = MatchOptions(OldNames, GetOptionNames());
	for (int32 Index = 0; Index < Options.Num(); ++Index)
	{
		if (Matches[Index] != INDEX_NONE)
		{
			Options[Index].Input = OldOptions[Matches[Index]].Input;
		}
	}
	EnsureStaticBits();
	RefreshGraphNode(OldNames);
}

/** Rebuilds the pins after the option list changed. OldNames is the list the current pins were made for. */
void UMaterialExpressionEnumStaticSwitch::RefreshGraphNode(const TArray<FName>& OldNames)
{
	if (!GraphNode)
	{
		return;
	}
	TArray<TArray<UEdGraphPin*>> OldLinks;
	OldLinks.SetNum(OldNames.Num());
	for (const UEdGraphPin* Pin : GraphNode->Pins)
	{
		if (Pin->Direction == EGPD_Input && OldLinks.IsValidIndex(Pin->SourceIndex))
		{
			OldLinks[Pin->SourceIndex] = Pin->LinkedTo;
		}
	}

	GraphNode->ReconstructNode();

	// ReconstructNode looks for each old pin by name and then by position. After an option was removed, two old pins can
	// end up on the same new pin, so the connections are made again here.
	const TArray<int32> Matches = MatchOptions(OldNames, GetOptionNames());
	for (UEdGraphPin* Pin : GraphNode->Pins)
	{
		if (Pin->Direction == EGPD_Input && Matches.IsValidIndex(Pin->SourceIndex))
		{
			Pin->BreakAllPinLinks();
			if (OldLinks.IsValidIndex(Matches[Pin->SourceIndex]))
			{
				for (UEdGraphPin* Link : OldLinks[Matches[Pin->SourceIndex]])
				{
					Pin->MakeLinkTo(Link);
				}
			}
		}
	}
}

//
// Hidden static bools
//

FMaterialExpressionCollection* UMaterialExpressionEnumStaticSwitch::FindCollection(UObject*& OutAsset) const
{
	// The outer comes first: in the editor of a function only Material is set, to the preview material, and nodes created
	// by scripts inside a function have neither pointer. While a node is being pasted it temporarily belongs to its graph
	// node; then the pointers decide, and the next repair corrects the outer of the bits.
	UMaterialFunction* OuterFunction = GetTypedOuter<UMaterialFunction>();
	UMaterialFunction* OwningFunction = OuterFunction ? OuterFunction : Function.Get();
	UMaterial* OwningMaterial = Material || OwningFunction ? Material.Get() : GetTypedOuter<UMaterial>();
	OutAsset = OwningFunction ? static_cast<UObject*>(OwningFunction) : OwningMaterial;

	// While a function is being edited its expressions belong to the function but are listed in the preview material.
	if (OwningMaterial)
	{
		return &OwningMaterial->GetExpressionCollection();
	}
	return OwningFunction ? &OwningFunction->GetExpressionCollection() : nullptr;
}

bool UMaterialExpressionEnumStaticSwitch::EnsureStaticBits()
{
	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return false;
	}
	UObject* Asset = nullptr;
	FMaterialExpressionCollection* Collection = FindCollection(Asset);
	if (!Collection)
	{
		return false;
	}

	bool bChanged = false;
	bool bIsCopy = false;
	StaticBits.SetNum(EnumStaticSwitch::NumBits);
	for (int32 BitIndex = 0; BitIndex < EnumStaticSwitch::NumBits; ++BitIndex)
	{
		TObjectPtr<UMaterialExpressionEnumStaticSwitchBit>& Bit = StaticBits[BitIndex];

		// A copied node still points at the bits of the original.
		const bool bBorrowed = IsValid(Bit) && Bit->Owner && Bit->Owner != this;
		if (bBorrowed || !IsValid(Bit) || Bit->GetOuter() != Asset)
		{
			bIsCopy |= bBorrowed;
			Bit = NewObject<UMaterialExpressionEnumStaticSwitchBit>(Asset, NAME_None, RF_Transactional);
			Bit->UpdateParameterGuid(true, false);
			Bit->UpdateMaterialExpressionGuid(true, false);
		}

		Bit->Owner = this;
		Bit->BitIndex = BitIndex;
		Bit->ParameterName = EnumStaticSwitch::MakeBitName(ParameterName, BitIndex);
		Bit->Material = Material;
		Bit->Function = Function;
		// The graph only draws expressions whose subgraph matches its own. No graph belongs to the bit itself.
		Bit->SubgraphExpression = Bit;

		if (!Collection->Expressions.Contains(Bit))
		{
			Collection->AddExpression(Bit);
			bChanged = true;
		}
	}
	if (bIsCopy)
	{
		// Instances recognise a renamed parameter by its guid. The editor renews it when a node is pasted, scripts do not.
		UpdateParameterGuid(true, false);
	}
	return bChanged;
}

bool UMaterialExpressionEnumStaticSwitch::RepairCollection(FMaterialExpressionCollection& Collection)
{
	TSet<const UMaterialExpression*> Members;
	TArray<UMaterialExpressionEnumStaticSwitch*> Nodes;
	for (UMaterialExpression* Expression : Collection.Expressions)
	{
		Members.Add(Expression);
		if (UMaterialExpressionEnumStaticSwitch* Node = Cast<UMaterialExpressionEnumStaticSwitch>(Expression))
		{
			Nodes.Add(Node);
		}
	}

	// Deleting a node in the graph leaves its hidden bits behind.
	TArray<UMaterialExpression*> Orphans;
	for (UMaterialExpression* Expression : Collection.Expressions)
	{
		const UMaterialExpressionEnumStaticSwitchBit* Bit = Cast<UMaterialExpressionEnumStaticSwitchBit>(Expression);
		if (Bit && (!IsValid(Bit->Owner) || !Members.Contains(Bit->Owner) || !Bit->Owner->StaticBits.Contains(Bit)))
		{
			Orphans.Add(Expression);
		}
	}
	for (UMaterialExpression* Orphan : Orphans)
	{
		Collection.RemoveExpression(Orphan);
	}

	bool bChanged = !Orphans.IsEmpty();
	for (UMaterialExpressionEnumStaticSwitch* Node : Nodes)
	{
		bChanged |= Node->EnsureStaticBits();
	}
	return bChanged;
}

//
// Nodes that share a parameter name
//

TArray<UMaterialExpressionEnumStaticSwitch*> UMaterialExpressionEnumStaticSwitch::FindNodesWithSameName() const
{
	TArray<UMaterialExpressionEnumStaticSwitch*> Others;
	UObject* Asset = nullptr;
	if (const FMaterialExpressionCollection* Collection = FindCollection(Asset))
	{
		for (UMaterialExpression* Expression : Collection->Expressions)
		{
			UMaterialExpressionEnumStaticSwitch* Other = Cast<UMaterialExpressionEnumStaticSwitch>(Expression);
			if (Other && Other != this && Other->ParameterName == ParameterName)
			{
				Others.Add(Other);
			}
		}
	}
	return Others;
}

/**
 * Called when this node was renamed or pasted. If the name is already in use, the existing parameter decides. Options of
 * this node that have no counterpart are added at the end, so that no connection is lost. If there is no room for them,
 * this node gets a name of its own instead. The caller has to pass the result on to the other nodes.
 */
void UMaterialExpressionEnumStaticSwitch::JoinNodesWithSameName()
{
	const TArray<UMaterialExpressionEnumStaticSwitch*> Others = FindNodesWithSameName();
	if (Others.IsEmpty())
	{
		return;
	}

	const UMaterialExpressionEnumStaticSwitch& Existing = *Others[0];
	const TArray<FName> OwnNames = GetOptionNames();
	TArray<FName> Names = Existing.GetOptionNames();
	const TArray<int32> Matches = MatchOptions(OwnNames, Names);
	for (int32 Index = 0; Index < OwnNames.Num(); ++Index)
	{
		if (!Matches.Contains(Index))
		{
			Names.Add(OwnNames[Index]);
		}
	}
	if (Names.Num() > EnumStaticSwitch::MaxOptions)
	{
		ValidateParameterName(false);
		return;
	}

	Group = Existing.Group;
	SortPriority = Existing.SortPriority;
	if (Names == OwnNames)
	{
		DefaultIndex = Existing.DefaultIndex;
		DefaultOption = Options[DefaultIndex].Name;
		return;
	}
	SetOptions(Names, Existing.DefaultIndex);
}

/** The engine keeps one entry per type and name, so a scalar parameter with the same name would share value and dropdown. */
bool UMaterialExpressionEnumStaticSwitch::IsNameOfScalarParameter(FName Name) const
{
	UObject* Asset = nullptr;
	const FMaterialExpressionCollection* Collection = FindCollection(Asset);
	return Collection && Collection->Expressions.ContainsByPredicate([Name](const UMaterialExpression* Expression)
	{
		FMaterialParameterMetadata Meta;
		return Expression && !Expression->IsA<ThisClass>() && Expression->GetParameterName() == Name
			&& Expression->GetParameterValue(Meta) && Meta.Value.Type == EMaterialParameterType::Scalar;
	});
}

/** Called when a property of this node was edited: the other nodes follow. */
void UMaterialExpressionEnumStaticSwitch::PropagateToNodesWithSameName()
{
	for (UMaterialExpressionEnumStaticSwitch* Other : FindNodesWithSameName())
	{
		if (Other->GetOptionNames() == GetOptionNames() && Other->DefaultIndex == DefaultIndex && Other->Group == Group && Other->SortPriority == SortPriority)
		{
			continue;
		}
		Other->Modify();
		Other->Group = Group;
		Other->SortPriority = SortPriority;
		Other->SetOptions(GetOptionNames(), DefaultIndex);
	}
}

//
// UObject
//

void UMaterialExpressionEnumStaticSwitch::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);
	NamesBeforeEdit = GetOptionNames();
}

void UMaterialExpressionEnumStaticSwitch::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName Member = PropertyChangedEvent.GetMemberPropertyName();
	const TArray<FName> OldNames = NamesBeforeEdit.IsEmpty() ? GetOptionNames() : MoveTemp(NamesBeforeEdit);
	NamesBeforeEdit.Reset();
	if (Member == GET_MEMBER_NAME_CHECKED(ThisClass, ParameterName))
	{
		JoinNodesWithSameName();
	}
	if (!Options.IsValidIndex(DefaultIndex) || Options[DefaultIndex].Name != DefaultOption)
	{
		// Either another default was picked or the list was reordered. A renamed option is not found and keeps its position.
		ResolveValue(DefaultOption, DefaultIndex, DefaultIndex);
	}

	SanitizeOptions();
	EnsureStaticBits();
	if (Member == GET_MEMBER_NAME_CHECKED(ThisClass, Options))
	{
		RefreshGraphNode(OldNames);
	}
	if (!Member.IsNone())
	{
		// Pasting and undo also end up here, without naming a property. The state of a pasted copy may be outdated.
		PropagateToNodesWithSameName();
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UMaterialExpressionEnumStaticSwitch::PostEditUndo()
{
	Super::PostEditUndo();
	EnsureStaticBits();
}

//
// Translation
//

int32 UMaterialExpressionEnumStaticSwitch::ResolveIndex(FMaterialCompiler* Compiler) const
{
	int32 Index = 0;
	for (int32 BitIndex = 0; BitIndex < EnumStaticSwitch::NumBits; ++BitIndex)
	{
		bool bSucceeded = false;
		const int32 Code = Compiler->StaticBoolParameter(EnumStaticSwitch::MakeBitName(ParameterName, BitIndex), EnumStaticSwitch::GetBit(DefaultIndex, BitIndex));
		const bool bValue = Compiler->GetStaticBoolValue(Code, bSucceeded);
		if (!bSucceeded)
		{
			return INDEX_NONE;
		}
		Index |= bValue ? (1 << BitIndex) : 0;
	}
	// An instance may still hold an option that was removed from the node.
	return Options.IsValidIndex(Index) ? Index : DefaultIndex;
}

#if ENUM_STATIC_SWITCH_NEW_TRANSLATOR
/**
 * The material layer or blend that is being translated. The engine has no function plugins could ask, but a parameter value
 * knows where it belongs. This one is never used, so it does not reach the shader.
 */
static FMaterialParameterInfo FindCurrentLayer(MIR::FEmitter& Emitter, FName ParameterName)
{
	FMaterialParameterInfo Info(ParameterName);
	const MIR::FValueRef Probe = Emitter.NamedPrimitiveUniform(ParameterName, Emitter.ConstantFloat(0.0f));
	if (const MIR::FPrimitiveUniform* Uniform = Probe.IsValid() ? Probe->As<MIR::FPrimitiveUniform>() : nullptr)
	{
		Info.Association = Uniform->Association;
		Info.Index = Uniform->LayerIndex;
	}
	return Info;
}

int32 UMaterialExpressionEnumStaticSwitch::ResolveIndexMIR(MIR::FEmitter& Emitter, bool bInGraph) const
{
	const FStaticParameterSet* StaticParameters = Emitter.GetStaticParameterSet();
	FMaterialParameterInfo Info(ParameterName);
	if (bInGraph && StaticParameters && StaticParameters->StaticSwitchParameters.ContainsByPredicate(
		[](const FStaticSwitchParameter& It) { return It.ParameterInfo.Association != EMaterialParameterAssociation::GlobalParameter; }))
	{
		Info = FindCurrentLayer(Emitter, ParameterName);
	}

	int32 Index = 0;
	for (int32 BitIndex = 0; BitIndex < EnumStaticSwitch::NumBits; ++BitIndex)
	{
		Info.Name = EnumStaticSwitch::MakeBitName(ParameterName, BitIndex);
		const FStaticSwitchParameter* Parameter = StaticParameters ? StaticParameters->StaticSwitchParameters.FindByPredicate(
			[&Info](const FStaticSwitchParameter& It) { return It.ParameterInfo == Info; }) : nullptr;
		const bool bValue = Parameter ? Parameter->Value : EnumStaticSwitch::GetBit(DefaultIndex, BitIndex);
		Index |= bValue ? (1 << BitIndex) : 0;
	}
	return Options.IsValidIndex(Index) ? Index : DefaultIndex;
}
#endif

int32 UMaterialExpressionEnumStaticSwitch::Compile(FMaterialCompiler* Compiler, int32 OutputIndex)
{
	if (IsNameOfScalarParameter(ParameterName))
	{
		return Compiler->Errorf(TEXT("'%s' is also the name of a scalar parameter. Rename one of them."), *ParameterName.ToString());
	}
	const int32 Index = ResolveIndex(Compiler);
	if (!Options.IsValidIndex(Index))
	{
		return INDEX_NONE;
	}

	FExpressionInput& Input = Options[Index].Input;
	const FExpressionInput Traced = Input.GetTracedInput();

	if (IsResultMaterialAttributes(OutputIndex))
	{
		// Attributes are translated one at a time. Options without attributes use each attribute's default;
		// a plain value still drives the base color, which is how the built-in static switch treats it.
		const FGuid AttributeID = Compiler->GetMaterialAttribute();
		const bool bHasAttributes = Traced.IsConnected() && Traced.Expression->IsResultMaterialAttributes(Traced.OutputIndex);
		const bool bValueForBaseColor = Traced.IsConnected() && FMaterialAttributeDefinitionMap::GetProperty(AttributeID) == MP_BaseColor;
		if (!bHasAttributes && !bValueForBaseColor)
		{
			return AttributeID.IsValid() ? FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, AttributeID) : Compiler->DefaultMaterialAttributes();
		}
	}

	if (!Traced.IsConnected())
	{
		const EMaterialValueType OtherType = FindConnectedType(Index);
		if (OtherType == MCT_Unknown || (OtherType & MCT_Numeric) != 0)
		{
			return Compiler->Constant(0.0f);
		}
		return Compiler->Errorf(TEXT("%s: option '%s' has nothing connected"), *ParameterName.ToString(), *Options[Index].Name.ToString());
	}
	return Input.Compile(Compiler);
}

void UMaterialExpressionEnumStaticSwitch::Build(MIR::FEmitter& Emitter)
{
#if !ENUM_STATIC_SWITCH_NEW_TRANSLATOR
	UMaterialExpression::Build(Emitter); // Reports the expression as unsupported
#else
	if (IsNameOfScalarParameter(ParameterName))
	{
		Emitter.Error(FString::Printf(TEXT("'%s' is also the name of a scalar parameter. Rename one of them."), *ParameterName.ToString()));
		return;
	}
	const int32 Index = ResolveIndexMIR(Emitter, true);
	if (!Options.IsValidIndex(Index))
	{
		return;
	}

	FExpressionInput& Input = Options[Index].Input;
	if (Input.GetTracedInput().IsConnected())
	{
		Emitter.Output(0, Emitter.Input(&Input));
	}
	else if (IsResultMaterialAttributes(0))
	{
		Emitter.Output(0, Emitter.Aggregate(MaterialAttributesAggregate::Get()));
	}
	else if (const EMaterialValueType OtherType = FindConnectedType(Index); OtherType == MCT_Unknown || (OtherType & MCT_Numeric) != 0)
	{
		Emitter.Output(0, Emitter.ConstantFloat(0.0f));
	}
	else
	{
		Emitter.Error(FString::Printf(TEXT("%s: option '%s' has nothing connected"), *ParameterName.ToString(), *Options[Index].Name.ToString()));
	}
#endif
}

//
// Pins and types
//

FExpressionInput* UMaterialExpressionEnumStaticSwitch::GetInput(int32 InputIndex)
{
	return Options.IsValidIndex(InputIndex) ? &Options[InputIndex].Input : nullptr;
}

FName UMaterialExpressionEnumStaticSwitch::GetInputName(int32 InputIndex) const
{
	return Options.IsValidIndex(InputIndex) ? Options[InputIndex].Name : NAME_None;
}

EMaterialValueType UMaterialExpressionEnumStaticSwitch::FindConnectedType(int32 SkipIndex) const
{
	const FLoopGuard Guard(this);
	for (int32 Index = 0; Index < Options.Num(); ++Index)
	{
		if (Index != SkipIndex && !Guard.bLoop)
		{
			const EMaterialValueType Type = GetConnectedValueType(Options[Index].Input);
			if (Type != MCT_Unknown)
			{
				return Type;
			}
		}
	}
	return MCT_Unknown;
}

EMaterialValueType UMaterialExpressionEnumStaticSwitch::GetInputValueType(int32 InputIndex)
{
	return FindConnectedType(InputIndex);
}

EMaterialValueType UMaterialExpressionEnumStaticSwitch::GetOutputValueType(int32 OutputIndex)
{
	return FindConnectedType(INDEX_NONE);
}

bool UMaterialExpressionEnumStaticSwitch::IsResultMaterialAttributes(int32 OutputIndex)
{
	const FLoopGuard Guard(this);
	if (Guard.bLoop)
	{
		return false;
	}
	for (const FEnumStaticSwitchOption& Option : Options)
	{
		const FExpressionInput Traced = Option.Input.GetTracedInput();
		if (Traced.Expression && Traced.Expression->IsResultMaterialAttributes(Traced.OutputIndex))
		{
			return true;
		}
	}
	return false;
}

bool UMaterialExpressionEnumStaticSwitch::IsResultSubstrateMaterial(int32 OutputIndex)
{
	const FLoopGuard Guard(this);
	if (Guard.bLoop)
	{
		return false;
	}
	bool bAnyConnected = false;
	for (const FEnumStaticSwitchOption& Option : Options)
	{
		const FExpressionInput Traced = Option.Input.GetTracedInput();
		if (Traced.Expression)
		{
			if (!Traced.Expression->IsResultSubstrateMaterial(Traced.OutputIndex))
			{
				return false;
			}
			bAnyConnected = true;
		}
	}
	return bAnyConnected;
}

void UMaterialExpressionEnumStaticSwitch::GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex)
{
	const FLoopGuard Guard(this);
	if (Guard.bLoop)
	{
		return;
	}
	// The selection is not known here, so report every option like the built-in static switch does.
	for (const FEnumStaticSwitchOption& Option : Options)
	{
		const FExpressionInput Traced = Option.Input.GetTracedInput();
		if (Traced.Expression)
		{
			Traced.Expression->GatherSubstrateMaterialInfo(SubstrateMaterialInfo, Traced.OutputIndex);
		}
	}
}

FSubstrateOperator* UMaterialExpressionEnumStaticSwitch::SubstrateGenerateMaterialTopologyTree(FSubstrateTranslatorDataInterface& SubstrateTranslatorData, UMaterialExpression* Parent, int32 OutputIndex)
{
	int32 Index = INDEX_NONE;
	if (FMaterialCompiler* Compiler = SubstrateTranslatorData.GetCompilerLegacy())
	{
		Index = ResolveIndex(Compiler);
	}
#if ENUM_STATIC_SWITCH_NEW_TRANSLATOR
	else if (MIR::FEmitter* Emitter = SubstrateTranslatorData.GetCompilerNew())
	{
		// Runs before the graph is translated, when nothing can be emitted yet. Material layers cannot output Substrate data.
		Index = ResolveIndexMIR(*Emitter, false);
	}
#endif

	if (!Options.IsValidIndex(Index) || !Options[Index].Input.Expression)
	{
		return nullptr;
	}
	const FLoopGuard Guard(this);
	if (Guard.bLoop)
	{
		return nullptr;
	}
	const FExpressionInput& Input = Options[Index].Input;
	return Input.Expression->SubstrateGenerateMaterialTopologyTree(SubstrateTranslatorData, Parent, Input.OutputIndex);
}

//
// Parameter
//

bool UMaterialExpressionEnumStaticSwitch::GetParameterValue(FMaterialParameterMetadata& OutMeta) const
{
	Super::GetParameterValue(OutMeta);
	OutMeta.Value = static_cast<float>(DefaultIndex);
	// This node provides the entries of the dropdown itself.
	OutMeta.ScalarEnumeration = const_cast<UMaterialExpressionEnumStaticSwitch*>(this);
	return true;
}

bool UMaterialExpressionEnumStaticSwitch::SetParameterValue(const FName& Name, const FMaterialParameterMetadata& Meta, EMaterialExpressionSetParameterValueFlags Flags)
{
	if (Name != ParameterName || Meta.Value.Type != EMaterialParameterType::Scalar)
	{
		return false;
	}

	const int32 NewIndex = FMath::Clamp(EnumStaticSwitch::ToIndex(Meta.Value.AsScalar()), 0, Options.Num() - 1);
	if (NewIndex != DefaultIndex)
	{
		DefaultIndex = NewIndex;
		DefaultOption = Options[NewIndex].Name;
		if (EnumHasAnyFlags(Flags, EMaterialExpressionSetParameterValueFlags::SendPostEditChangeProperty))
		{
			FPropertyChangedEvent Event(FindFProperty<FProperty>(GetClass(), GET_MEMBER_NAME_CHECKED(ThisClass, DefaultOption)));
			PostEditChangeProperty(Event);
		}
	}
	if (EnumHasAnyFlags(Flags, EMaterialExpressionSetParameterValueFlags::AssignGroupAndSortPriority))
	{
		Group = Meta.Group;
		SortPriority = Meta.SortPriority;
	}
	return true;
}

void UMaterialExpressionEnumStaticSwitch::GetCaption(TArray<FString>& OutCaptions) const
{
	OutCaptions.Add(FString::Printf(TEXT("Static Switch (%s)"), *DefaultOption.ToString()));
	OutCaptions.Add(FString::Printf(TEXT("'%s'"), *ParameterName.ToString()));
}

FText UMaterialExpressionEnumStaticSwitch::GetCreationName() const
{
	return LOCTEXT("CreationName", "Static Switch (Enum)");
}

FText UMaterialExpressionEnumStaticSwitch::GetKeywords() const
{
	return LOCTEXT("Keywords", "keyword enum static switch parameter dropdown multi branch");
}

bool UMaterialExpressionEnumStaticSwitch::MatchesSearchQuery(const TCHAR* SearchQuery)
{
	return ParameterName.ToString().Contains(SearchQuery) || UMaterialExpression::MatchesSearchQuery(SearchQuery);
}

FString UMaterialExpressionEnumStaticSwitch::GetEditableName() const
{
	return ParameterName.ToString();
}

void UMaterialExpressionEnumStaticSwitch::SetEditableName(const FString& NewName)
{
	SetParameterName(*NewName);
}

void UMaterialExpressionEnumStaticSwitch::SetParameterName(const FName& Name)
{
	ParameterName = Name;
	EnsureStaticBits();
}

void UMaterialExpressionEnumStaticSwitch::ValidateParameterName(const bool bAllowDuplicateName)
{
	const FString Base = ParameterName.IsNone() ? FString(TEXT("Mode")) : ParameterName.ToString();
	FName Candidate(*Base);

	UObject* Asset = nullptr;
	const FMaterialExpressionCollection* Collection = FindCollection(Asset);
	if (!bAllowDuplicateName && Collection)
	{
		auto IsTaken = [this, Collection](FName Name)
		{
			return IsNameOfScalarParameter(Name) || Collection->Expressions.ContainsByPredicate([this, Name](const UMaterialExpression* Expression)
			{
				const UMaterialExpressionEnumStaticSwitch* Other = Cast<UMaterialExpressionEnumStaticSwitch>(Expression);
				return Other && Other != this && Other->ParameterName == Name;
			});
		};
		for (int32 Suffix = 2; IsTaken(Candidate); ++Suffix)
		{
			Candidate = FName(*FString::Printf(TEXT("%s %d"), *Base, Suffix));
		}
	}

	ParameterName = Candidate;
	SanitizeOptions();
	JoinNodesWithSameName();
	EnsureStaticBits();
	PropagateToNodesWithSameName();
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
