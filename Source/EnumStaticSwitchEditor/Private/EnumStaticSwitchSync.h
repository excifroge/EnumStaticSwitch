// Copyright (c) 2026 Excifroge. Licensed under the MIT License.

#pragma once

#include "CoreMinimal.h"

class UMaterialEditorInstanceConstant;
class UMaterialFunctionInstance;
class UMaterialInstance;

/** Keeps the hidden static bools of an enum static switch in step with its dropdown value. */
namespace EnumStaticSwitch
{
	/** Updates the values an open material instance editor is about to write back. Returns true if something changed. */
	bool SyncEditorParameters(UMaterialEditorInstanceConstant& EditorInstance);

	/** Which side wins when an instance stores the dropdown value but not the bits, or the other way round. */
	enum class ETruth
	{
		/** The user or a script edited the instance: the dropdown value decides. */
		Dropdown,
		/**
		 * The material changed or the instance was just loaded. After a rename the engine moves the bits to the new
		 * name but loses track of the dropdown value, so the bits decide.
		 */
		Bits
	};

	/** Updates a material instance directly and recompiles it if the selection changed. Returns true if something changed. */
	bool SyncInstance(UMaterialInstance& Instance, ETruth Truth);

	/**
	 * The same for a material function instance, which includes material layer and blend instances. The bits decide.
	 * Does not recompile the materials that use it: if this returns true, call UMaterialEditingLibrary::UpdateMaterialFunction.
	 */
	bool SyncFunctionInstance(UMaterialFunctionInstance& Instance);

	/** A quick look at names. False means that there is nothing to synchronise. Cheap enough to call for every loaded instance. */
	bool UsesEnumStaticSwitch(const UMaterialInstance& Instance);
	/** The same for a function instance. Looks into the function only if the instance has scalar values but no bits. */
	bool UsesEnumStaticSwitch(UMaterialFunctionInstance& Instance);
}
