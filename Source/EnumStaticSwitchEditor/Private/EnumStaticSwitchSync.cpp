// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

#include "EnumStaticSwitchSync.h"

#include "EnumStaticSwitchNaming.h"
#include "MaterialExpressionEnumStaticSwitch.h"
#include "MaterialEditor/DEditorScalarParameterValue.h"
#include "MaterialEditor/DEditorStaticSwitchParameterValue.h"
#include "MaterialEditor/MaterialEditorInstanceConstant.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialParameters.h"
#include "StaticParameterSet.h"

namespace EnumStaticSwitch
{
	/** True if the entries of a dropdown come from a switch node. Names alone prove nothing: any parameter can end in the bit suffix. */
	static bool IsSwitchNode(const TSoftObjectPtr<UObject>& Enumeration)
	{
		const UObject* Object = Enumeration.Get();
		return Object && Object->IsA<UMaterialExpressionEnumStaticSwitch>();
	}

	/** Name of the dropdown parameter in the same layer or blend as the given bit. */
	static bool FindSwitchOfBit(const FMaterialParameterInfo& BitInfo, FMaterialParameterInfo& OutSwitchInfo, int32& OutBitIndex)
	{
		FName SwitchName;
		if (!ParseBitName(BitInfo.Name, SwitchName, OutBitIndex))
		{
			return false;
		}
		OutSwitchInfo = BitInfo;
		OutSwitchInfo.Name = SwitchName;
		return true;
	}

	bool SyncEditorParameters(UMaterialEditorInstanceConstant& EditorInstance)
	{
		TMap<FMaterialParameterInfo, const UDEditorScalarParameterValue*> Scalars;
		TArray<UDEditorStaticSwitchParameterValue*> Bits;
		for (FEditorParameterGroup& Group : EditorInstance.ParameterGroups)
		{
			for (UDEditorParameterValue* Parameter : Group.Parameters)
			{
				if (const UDEditorScalarParameterValue* Scalar = Cast<UDEditorScalarParameterValue>(Parameter))
				{
					if (IsSwitchNode(Scalar->Enumeration))
					{
						Scalars.Add(Scalar->ParameterInfo, Scalar);
					}
				}
				else if (UDEditorStaticSwitchParameterValue* Switch = Cast<UDEditorStaticSwitchParameterValue>(Parameter))
				{
					Bits.Add(Switch);
				}
			}
		}

		bool bChanged = false;
		for (UDEditorStaticSwitchParameterValue* Bit : Bits)
		{
			FMaterialParameterInfo SwitchInfo;
			int32 BitIndex = 0;
			if (!FindSwitchOfBit(Bit->ParameterInfo, SwitchInfo, BitIndex))
			{
				continue;
			}
			const UDEditorScalarParameterValue* const* Scalar = Scalars.Find(SwitchInfo);
			if (!Scalar)
			{
				continue;
			}
			const bool bOverride = (*Scalar)->bOverride;
			const bool bValue = GetBit(ToIndex((*Scalar)->ParameterValue), BitIndex);
			if (static_cast<bool>(Bit->bOverride) != bOverride || static_cast<bool>(Bit->ParameterValue) != bValue)
			{
				Bit->bOverride = bOverride;
				Bit->ParameterValue = bValue;
				bChanged = true;
			}
		}
		return bChanged;
	}

	/** Current name and expression guid of every parameter of one type, taken from the material rather than the instance. */
	static TMap<FMaterialParameterInfo, FGuid> GetParameterGuids(const UMaterialInstance& Instance, EMaterialParameterType Type)
	{
		TArray<FMaterialParameterInfo> Infos;
		TArray<FGuid> Guids;
		Instance.GetAllParameterInfoOfType(Type, Infos, Guids);
		TMap<FMaterialParameterInfo, FGuid> Result;
		for (int32 Index = 0; Index < Infos.Num(); ++Index)
		{
			Result.Add(Infos[Index], Guids[Index]);
		}
		return Result;
	}

	/** The scalar parameters that belong to switch nodes. */
	static TMap<FMaterialParameterInfo, FGuid> GetDropdowns(const UMaterialInstance& Instance)
	{
		TMap<FMaterialParameterInfo, FMaterialParameterMetadata> Metadata; // Has the enumeration, but not the guid
		Instance.GetAllParametersOfType(EMaterialParameterType::Scalar, Metadata);
		TMap<FMaterialParameterInfo, FGuid> Result = GetParameterGuids(Instance, EMaterialParameterType::Scalar);
		for (auto It = Result.CreateIterator(); It; ++It)
		{
			const FMaterialParameterMetadata* Meta = Metadata.Find(It.Key());
			if (!Meta || !IsSwitchNode(Meta->ScalarEnumeration))
			{
				It.RemoveCurrent();
			}
		}
		return Result;
	}

	/** Moves an override to the parameter's current name if the expression it belongs to was renamed. */
	template <typename ParameterType>
	static bool FollowRename(ParameterType& Override, const TMap<FMaterialParameterInfo, FGuid>& Current, const TArray<ParameterType>& AllOverrides)
	{
		if (Current.Contains(Override.ParameterInfo) || !Override.ExpressionGUID.IsValid())
		{
			return false;
		}
		for (const TPair<FMaterialParameterInfo, FGuid>& Pair : Current)
		{
			if (Pair.Value == Override.ExpressionGUID
				&& Pair.Key.Association == Override.ParameterInfo.Association
				&& Pair.Key.Index == Override.ParameterInfo.Index
				&& !AllOverrides.ContainsByPredicate([&Pair](const ParameterType& Other) { return Other.ParameterInfo == Pair.Key; }))
			{
				Override.ParameterInfo = Pair.Key;
				return true;
			}
		}
		return false;
	}

	static bool ContainsBits(const TArray<FStaticSwitchParameter>& Parameters)
	{
		return Parameters.ContainsByPredicate([](const FStaticSwitchParameter& Parameter)
		{
			FName SwitchName;
			int32 BitIndex = 0;
			return ParseBitName(Parameter.ParameterInfo.Name, SwitchName, BitIndex);
		});
	}

	/** The switch nodes and all static bool parameters of a function and of the functions called inside it. */
	static void GetFunctionParameters(UMaterialFunction& BaseFunction, TMap<FMaterialParameterInfo, FGuid>& Dropdowns, TMap<FMaterialParameterInfo, FGuid>& Switches)
	{
		TArray<UMaterialFunctionInterface*> Functions;
		BaseFunction.GetDependentFunctions(Functions);
		Functions.AddUnique(&BaseFunction);
		for (UMaterialFunctionInterface* Function : Functions)
		{
			for (UMaterialExpression* Expression : Function->GetExpressions())
			{
				FMaterialParameterMetadata Meta;
				if (!Expression || !Expression->GetParameterValue(Meta))
				{
					continue;
				}
				if (Expression->IsA<UMaterialExpressionEnumStaticSwitch>())
				{
					Dropdowns.Add(FMaterialParameterInfo(Expression->GetParameterName()), Expression->GetParameterExpressionId());
				}
				else if (Meta.Value.Type == EMaterialParameterType::StaticSwitch)
				{
					Switches.Add(FMaterialParameterInfo(Expression->GetParameterName()), Expression->GetParameterExpressionId());
				}
			}
		}
	}

	bool UsesEnumStaticSwitch(UMaterialFunctionInstance& Instance)
	{
		if (ContainsBits(Instance.StaticSwitchParameterValues))
		{
			return true;
		}
		// A script or a node that replaced a scalar parameter leaves a dropdown value without bits.
		UMaterialFunction* BaseFunction = Instance.ScalarParameterValues.IsEmpty() ? nullptr : Instance.GetBaseFunction();
		if (!BaseFunction)
		{
			return false;
		}
		TMap<FMaterialParameterInfo, FGuid> Dropdowns;
		TMap<FMaterialParameterInfo, FGuid> Switches;
		GetFunctionParameters(*BaseFunction, Dropdowns, Switches);
		return !Dropdowns.IsEmpty();
	}

	bool UsesEnumStaticSwitch(const UMaterialInstance& Instance)
	{
		if (ContainsBits(Instance.GetStaticParameters().StaticSwitchParameters))
		{
			return true;
		}
		if (!Instance.Parent || Instance.ScalarParameterValues.IsEmpty())
		{
			return false;
		}
		// The node may have replaced a scalar parameter of the same name. The instance then has a value but no bits.
		TArray<FMaterialParameterInfo> Infos;
		TArray<FGuid> Guids;
		Instance.GetAllParameterInfoOfType(EMaterialParameterType::StaticSwitch, Infos, Guids);
		return Infos.ContainsByPredicate([](const FMaterialParameterInfo& Info)
		{
			FName SwitchName;
			int32 BitIndex = 0;
			return ParseBitName(Info.Name, SwitchName, BitIndex);
		});
	}

	/**
	 * Brings the stored dropdown values and bits of one instance in step. Dropdowns and Switches hold the scalar parameters
	 * of the switch nodes and all static bool parameters the parent has.
	 */
	static bool SyncOverrides(TArray<FScalarParameterValue>& Values, TArray<FStaticSwitchParameter>& Bits,
		const TMap<FMaterialParameterInfo, FGuid>& Dropdowns, const TMap<FMaterialParameterInfo, FGuid>& Switches, ETruth Truth)
	{
		bool bChanged = false;

		auto IsBit = [](const FMaterialParameterInfo& Info)
		{
			FMaterialParameterInfo SwitchInfo;
			int32 BitIndex = 0;
			return FindSwitchOfBit(Info, SwitchInfo, BitIndex);
		};
		auto FindBit = [&Bits](const FMaterialParameterInfo& Info)
		{
			return Bits.FindByPredicate([&Info](const FStaticSwitchParameter& Bit) { return Bit.ParameterInfo == Info; });
		};
		auto FindValue = [&Values](const FMaterialParameterInfo& Info)
		{
			return Values.FindByPredicate([&Info](const FScalarParameterValue& Value) { return Value.ParameterInfo == Info; });
		};
		auto MakeBitInfo = [](const FMaterialParameterInfo& SwitchInfo, int32 BitIndex)
		{
			FMaterialParameterInfo Info = SwitchInfo;
			Info.Name = MakeBitName(SwitchInfo.Name, BitIndex);
			return Info;
		};

		for (FStaticSwitchParameter& Bit : Bits)
		{
			bChanged |= IsBit(Bit.ParameterInfo) && FollowRename(Bit, Switches, Bits);
		}

		for (const TPair<FMaterialParameterInfo, FGuid>& Dropdown : Dropdowns)
		{
			if (!FindValue(Dropdown.Key))
			{
				for (FScalarParameterValue& Value : Values)
				{
					bChanged |= Value.ExpressionGUID == Dropdown.Value && FollowRename(Value, Dropdowns, Values);
				}
			}

			if (!FindValue(Dropdown.Key) && Truth == ETruth::Bits)
			{
				int32 Index = 0;
				bool bComplete = true;
				for (int32 BitIndex = 0; BitIndex < NumBits; ++BitIndex)
				{
					const FStaticSwitchParameter* Bit = FindBit(MakeBitInfo(Dropdown.Key, BitIndex));
					bComplete &= Bit != nullptr;
					Index |= Bit && Bit->Value ? (1 << BitIndex) : 0;
				}
				if (bComplete)
				{
					FScalarParameterValue& Value = Values.AddDefaulted_GetRef();
					Value.ParameterInfo = Dropdown.Key;
					Value.ParameterValue = Index;
					bChanged = true;
				}
			}

			FScalarParameterValue* Value = FindValue(Dropdown.Key);
			if (!Value)
			{
				continue;
			}
			Value->ExpressionGUID = Dropdown.Value;

			for (int32 BitIndex = 0; BitIndex < NumBits; ++BitIndex)
			{
				const FMaterialParameterInfo BitInfo = MakeBitInfo(Dropdown.Key, BitIndex);
				const FGuid* BitGuid = Switches.Find(BitInfo);
				if (!BitGuid)
				{
					continue;
				}
				const bool bValue = GetBit(ToIndex(Value->ParameterValue), BitIndex);
				FStaticSwitchParameter* Bit = FindBit(BitInfo);
				if (!Bit)
				{
					Bits.Emplace(BitInfo, bValue, true, *BitGuid);
					bChanged = true;
					continue;
				}
				Bit->ExpressionGUID = *BitGuid;
				if (Bit->Value != bValue)
				{
					Bit->Value = bValue;
					bChanged = true;
				}
			}
		}

		// The override was switched off, or the node is gone. In the second case the only evidence is the complete set of
		// names; a static switch parameter that happens to use one of them is not ours to remove.
		TSet<FMaterialParameterInfo> Leftovers;
		for (const FStaticSwitchParameter& Bit : Bits)
		{
			FMaterialParameterInfo SwitchInfo;
			int32 BitIndex = 0;
			if (FindSwitchOfBit(Bit.ParameterInfo, SwitchInfo, BitIndex))
			{
				bool bAllUnknown = true;
				for (int32 Other = 0; Other < NumBits; ++Other)
				{
					const FMaterialParameterInfo OtherInfo = MakeBitInfo(SwitchInfo, Other);
					bAllUnknown &= FindBit(OtherInfo) && !Switches.Contains(OtherInfo);
				}
				if (Dropdowns.Contains(SwitchInfo) ? !FindValue(SwitchInfo) : bAllUnknown)
				{
					Leftovers.Add(Bit.ParameterInfo);
				}
			}
		}
		bChanged |= Bits.RemoveAll([&Leftovers](const FStaticSwitchParameter& Bit) { return Leftovers.Contains(Bit.ParameterInfo); }) > 0;
		return bChanged;
	}

	bool SyncInstance(UMaterialInstance& Instance, ETruth Truth)
	{
		if (!Instance.Parent || !UsesEnumStaticSwitch(Instance))
		{
			return false;
		}

		const TMap<FMaterialParameterInfo, FGuid> Switches = GetParameterGuids(Instance, EMaterialParameterType::StaticSwitch);
		FStaticParameterSet Parameters = Instance.GetStaticParameters();
		if (!SyncOverrides(Instance.ScalarParameterValues, Parameters.StaticSwitchParameters, GetDropdowns(Instance), Switches, Truth))
		{
			return false;
		}
		Instance.UpdateStaticPermutation(Parameters);
		return true;
	}

	bool SyncFunctionInstance(UMaterialFunctionInstance& Instance)
	{
		UMaterialFunction* BaseFunction = Instance.GetBaseFunction();
		if (!BaseFunction || (Instance.ScalarParameterValues.IsEmpty() && Instance.StaticSwitchParameterValues.IsEmpty()))
		{
			return false;
		}

		// A function instance also stores values for the functions called inside its function.
		TMap<FMaterialParameterInfo, FGuid> Dropdowns;
		TMap<FMaterialParameterInfo, FGuid> Switches;
		GetFunctionParameters(*BaseFunction, Dropdowns, Switches);
		return !Dropdowns.IsEmpty() && SyncOverrides(Instance.ScalarParameterValues, Instance.StaticSwitchParameterValues, Dropdowns, Switches, ETruth::Bits);
	}
}
