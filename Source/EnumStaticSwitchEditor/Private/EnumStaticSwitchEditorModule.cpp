// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

#include "Containers/Ticker.h"
#include "EnumStaticSwitchSync.h"
#include "MaterialEditingLibrary.h"
#include "MaterialExpressionEnumStaticSwitch.h"
#include "MaterialEditor/DEditorScalarParameterValue.h"
#include "MaterialEditor/MaterialEditorInstanceConstant.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"

class FEnumStaticSwitchEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		ModifiedHandle = FCoreUObjectDelegates::OnObjectModified.AddRaw(this, &FEnumStaticSwitchEditorModule::OnObjectModified);
		PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FEnumStaticSwitchEditorModule::OnObjectPropertyChanged);
		AssetLoadedHandle = FCoreUObjectDelegates::OnAssetLoaded.AddRaw(this, &FEnumStaticSwitchEditorModule::OnAssetLoaded);
		PreSaveHandle = FCoreUObjectDelegates::OnObjectPreSave.AddRaw(this, &FEnumStaticSwitchEditorModule::OnObjectPreSave);
	}

	virtual void ShutdownModule() override
	{
		FCoreUObjectDelegates::OnObjectModified.Remove(ModifiedHandle);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
		FCoreUObjectDelegates::OnAssetLoaded.Remove(AssetLoadedHandle);
		FCoreUObjectDelegates::OnObjectPreSave.Remove(PreSaveHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(DeferredSyncHandle);
	}

private:
	/**
	 * The instance editor announces the change on the source instance before it writes its values back,
	 * so updating the bits here results in a single recompile. The engine sends this at most once per
	 * object and frame, which is why OnObjectPropertyChanged covers the remaining cases.
	 */
	void OnObjectModified(UObject* Object)
	{
		if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Object))
		{
			SyncOpenEditors(*Instance);
		}
	}

	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
	{
		if (bSyncing)
		{
			return;
		}
		if (const UDEditorScalarParameterValue* Scalar = Cast<UDEditorScalarParameterValue>(Object))
		{
			if (UMaterialEditorInstanceConstant* Editor = Scalar->GetTypedOuter<UMaterialEditorInstanceConstant>())
			{
				EnumStaticSwitch::SyncEditorParameters(*Editor);
			}
		}
		else if (UMaterialInstance* Instance = Cast<UMaterialInstance>(Object))
		{
			// Dynamic instances cannot own static permutations.
			if (Instance->IsA<UMaterialInstanceConstant>())
			{
				TGuardValue<bool> Guard(bSyncing, true);
				SyncOpenEditors(*Instance);

				// The editor of a function or layer instance works on a temporary material instance and replaces it after every
				// change. It moves the values over by guid, which the engine only fills in for its own scalar parameter node.
				// The bits arrive, the dropdown value does not. The deferred pass adds the guid in the function instance itself.
				const UMaterial* Material = Instance->GetMaterial();
				const bool bEditsFunctionInstance = Material && Material->bIsFunctionPreviewMaterial;
				EnumStaticSwitch::SyncInstance(*Instance, bEditsFunctionInstance ? EnumStaticSwitch::ETruth::Bits : EnumStaticSwitch::ETruth::Dropdown);
				if (bEditsFunctionInstance)
				{
					ScheduleDeferredSync();
				}
			}
		}
		else if (Object && (Object->IsA<UMaterial>() || Object->IsA<UMaterialFunction>()))
		{
			// This notification precedes the update of the material's parameter list. That makes it the right moment to
			// add hidden bits a node may lack, whichever way it was created, but too early to look at the instances.
			RepairNodes(*Object);
			if (Object->GetPackage() != GetTransientPackage()) // The working copy of an open editor has no instances
			{
				ScheduleDeferredSync();
			}
		}
	}

	/** Returns true if hidden bits were missing or left over. */
	static bool RepairNodes(UObject& MaterialOrFunction)
	{
		if (UMaterial* Material = Cast<UMaterial>(&MaterialOrFunction))
		{
			return UMaterialExpressionEnumStaticSwitch::RepairCollection(Material->GetExpressionCollection());
		}
		if (UMaterialFunction* Function = Cast<UMaterialFunction>(&MaterialOrFunction))
		{
			return UMaterialExpressionEnumStaticSwitch::RepairCollection(Function->GetExpressionCollection());
		}
		return false;
	}

	/**
	 * Scripts can change a material without any notification. UMaterialEditingLibrary::DeleteUnusedExpressions even takes the
	 * hidden bits for unused nodes. A material saved without them would lose the selection of its instances.
	 */
	void OnObjectPreSave(UObject* Object, FObjectPreSaveContext Context)
	{
		if (Context.IsCooking() || !RepairNodes(*Object))
		{
			return;
		}
		if (UMaterial* Material = Cast<UMaterial>(Object))
		{
			Material->UpdateCachedExpressionData();
		}
	}

	/** Covers instances that were not loaded when the material changed. */
	void OnAssetLoaded(UObject* Object)
	{
		if (UMaterialFunctionInstance* FunctionInstance = Cast<UMaterialFunctionInstance>(Object))
		{
			// The materials that use it have to be updated as well, which has to wait until everything is loaded.
			if (EnumStaticSwitch::UsesEnumStaticSwitch(*FunctionInstance))
			{
				ScheduleDeferredSync();
			}
			return;
		}
		UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(Object);
		if (Instance && EnumStaticSwitch::UsesEnumStaticSwitch(*Instance))
		{
			TGuardValue<bool> Guard(bSyncing, true);
			EnumStaticSwitch::SyncInstance(*Instance, EnumStaticSwitch::ETruth::Bits);
		}
	}

	void ScheduleDeferredSync()
	{
		if (!DeferredSyncHandle.IsValid())
		{
			DeferredSyncHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FEnumStaticSwitchEditorModule::SyncLoadedInstances));
		}
	}

	bool SyncLoadedInstances(float)
	{
		DeferredSyncHandle.Reset();
		TGuardValue<bool> Guard(bSyncing, true);

		// First, because material instances inherit from them. Updating one recompiles materials, so collect them beforehand.
		TArray<UMaterialFunctionInstance*> ChangedFunctionInstances;
		for (TObjectIterator<UMaterialFunctionInstance> It; It; ++It)
		{
			if (IsValid(*It) && EnumStaticSwitch::SyncFunctionInstance(**It))
			{
				ChangedFunctionInstances.Add(*It);
			}
		}
		for (UMaterialFunctionInstance* FunctionInstance : ChangedFunctionInstances)
		{
			UMaterialEditingLibrary::UpdateMaterialFunction(FunctionInstance, nullptr);
		}

		TSet<UMaterial*> ChangedMaterials;
		for (TObjectIterator<UMaterialInstanceConstant> It; It; ++It)
		{
			if (IsValid(*It) && EnumStaticSwitch::UsesEnumStaticSwitch(**It) && EnumStaticSwitch::SyncInstance(**It, EnumStaticSwitch::ETruth::Bits))
			{
				It->MarkPackageDirty();
				ChangedMaterials.Add(It->GetMaterial());
			}
		}
		// Open instance editors still show the values they collected before the rename.
		for (UMaterial* Material : ChangedMaterials)
		{
			UMaterialEditingLibrary::RebuildMaterialInstanceEditors(Material);
		}
		return false;
	}

	static void SyncOpenEditors(const UMaterialInstance& Instance)
	{
		for (TObjectIterator<UMaterialEditorInstanceConstant> It; It; ++It)
		{
			if (It->SourceInstance == &Instance)
			{
				EnumStaticSwitch::SyncEditorParameters(**It);
			}
		}
	}

	FDelegateHandle ModifiedHandle;
	FDelegateHandle PropertyChangedHandle;
	FDelegateHandle AssetLoadedHandle;
	FDelegateHandle PreSaveHandle;
	FTSTicker::FDelegateHandle DeferredSyncHandle;
	bool bSyncing = false;
};

IMPLEMENT_MODULE(FEnumStaticSwitchEditorModule, EnumStaticSwitchEditor)
