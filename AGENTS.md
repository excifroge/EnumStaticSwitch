# Enum Static Switch: Handoff Notes for AI Assistants

This file is written for an AI coding assistant that has been asked to explain, change or extend this
plugin. It gives the background that is not obvious from reading one file at a time: why the design has two
halves, which names are contracts, what the engine does that will surprise you, and how to check your work.
The user manual is [README.md](README.md); what it says is not repeated here.

## 1. What this project is

An Unreal Engine editor plugin that adds one material expression, `Static Switch (Enum)`: 2 to 16 named inputs,
one dropdown in material instances, and only the selected input is translated into the shader.

Goals, in order of priority:

1. No engine changes. The plugin only uses exported engine API, so it works with an engine installed from the launcher.
2. The selection is static: the other branches never reach the shader.
3. The artist sees one ordinary parameter. Nothing about the implementation should show up in normal use.
4. Existing material instances survive edits of the material: appending options, renaming options, renaming the parameter.
5. One source tree for every supported engine version (5.8 and newer).

## 2. Repository map

The repository root is the plugin folder. It is meant to be cloned into `<Project>/Plugins/EnumStaticSwitch`.

| Path | What it is |
|---|---|
| `EnumStaticSwitch.uplugin` | Plugin descriptor, holds the version number |
| `Source/EnumStaticSwitch/` | The material expressions. Module type `UncookedOnly` (never part of a packaged game), loading phase `PreDefault` |
| `Source/EnumStaticSwitchEditor/` | Editor side: keeps material instances consistent, and the automation tests |
| `Config/FilterPlugin.ini` | Extra files that `BuildPlugin` copies into a packaged plugin |
| `README.md`, `README_JA.md`, `README_ZH.md`, `Docs/` | User manual in three languages and its images |

`Binaries/` and `Intermediate/` are generated and ignored by git.

## 3. Architecture in one page

The engine has no static enum parameter. The static parameters that a material instance can override are bools
(besides component masks and material layers). Each combination of their values is one shader permutation, shared by all instances
that use the same combination. The engine does have a scalar
parameter that can be displayed as a dropdown (`FMaterialParameterMetadata::ScalarEnumeration`), but a scalar
is a runtime value. The plugin combines the two:

```
UMaterialExpressionEnumStaticSwitch            the visible node
  registers a SCALAR parameter "<Name>"        value = option index, drawn as a dropdown
  owns 4 UMaterialExpressionEnumStaticSwitchBit   hidden expressions
    register STATIC SWITCH parameters "<Name>__EnumSwitchBit0..3"   the index in binary, decides the permutation

FEnumStaticSwitchEditorModule                  listens to editor events
  EnumStaticSwitch::SyncEditorParameters       copies dropdown -> bits inside an open instance editor
  EnumStaticSwitch::SyncInstance               makes both halves of a material instance agree
  EnumStaticSwitch::SyncFunctionInstance       the same for the instances of functions, layers and blends
```

Why four separate hidden expressions: the engine collects one parameter per expression, so a node cannot register
its bits itself. Why always four, even for two options: the set of static parameters then never changes, and
appending options later leaves existing instances untouched.

One typical operation, the user picks an entry in the instance editor:

1. The engine writes the new value into a `UDEditorScalarParameterValue` and calls `Modify` on the source instance.
2. `FEnumStaticSwitchEditorModule::OnObjectModified` calls `SyncEditorParameters`, which writes the bits into the
   `UDEditorStaticSwitchParameterValue` objects of the same editor.
3. The engine copies all of these values back to the instance and recompiles once, with the right permutation.
4. `UMaterialExpressionEnumStaticSwitch::Compile` calls `ResolveIndex`, which asks the compiler for the four static
   bools, and translates only `Options[Index].Input`.

`OnObjectPropertyChanged` covers what step 2 misses: the engine sends `OnObjectModified` at most once per object and frame,
and scripts edit instances without any editor window.

### Which half wins

`EnumStaticSwitch::ETruth` decides what happens when the halves of an instance disagree:

- `ETruth::Dropdown`: a user or a script edited the instance. The scalar value decides, the bits follow. An instance
  without a scalar override loses its bits.
- `ETruth::Bits`: the material changed or the instance was just loaded. If the scalar override is missing but the
  complete set of bits is there, the scalar is rebuilt from the bits. The reason is renaming: the engine moves
  static parameters to the new name by itself, but not scalar parameters.

If a scalar override exists, its value is used in both modes.

`SyncFunctionInstance` always works like `ETruth::Bits`. The reason is the editor of function, layer and blend instances: it edits a
temporary material instance and replaces it after every change (`RebuildMaterialInstanceEditor`). It carries the values over by
`ExpressionGUID`, which the engine only fills in for its own scalar parameter node. The bits arrive, the scalar does not, so
`OnObjectPropertyChanged` uses `ETruth::Bits` for these temporary instances (`bIsFunctionPreviewMaterial`), and the deferred pass writes the
missing value and guid into the function instance. Do not "simplify" this to `ETruth::Dropdown`: the selection would be lost as soon as it is made.

`SyncInstance` recognises a dropdown by its metadata: `ScalarEnumeration` points to a `UMaterialExpressionEnumStaticSwitch`. The names
alone are only used as a quick filter (`UsesEnumStaticSwitch`), because users can give any parameter a name that ends in the bit suffix.
`SyncInstance` changes the instance in memory and recompiles it, but does not mark the package dirty. `SyncLoadedInstances` does,
`OnAssetLoaded` does not: loading an asset should not ask the user to save it. (Function instances are the exception, see section 10.)

## 4. Contracts: names and data that saved files depend on

Changing any of these breaks materials and instances that users have already saved.

| Name | Where | Used by |
|---|---|---|
| `__EnumSwitchBit` suffix, digit 0 to 3 | `EnumStaticSwitch::GetBitSuffix`, `MakeBitName`, `ParseBitName` | Static parameter names stored in every instance that overrides the switch. Do not use the suffix for anything else |
| `EnumStaticSwitch::NumBits` (4) | `EnumStaticSwitchNaming.h` | Number of static parameters per node, and the limit of 16 options |
| Bit order: bit N of the option index | `EnumStaticSwitch::GetBit` | The meaning of the stored bools |
| `UMaterialExpressionEnumStaticSwitch`, `UMaterialExpressionEnumStaticSwitchBit` | Class names | Serialized in materials. Renaming needs a `CoreRedirects` entry |
| `Options`, `DefaultIndex`, `DefaultOption`, `StaticBits`, `Owner`, `BitIndex`, `FEnumStaticSwitchOption::Name`, `FEnumStaticSwitchOption::Input` | `UPROPERTY` names | Serialized in materials. The same applies |
| Module name `EnumStaticSwitch` | `.uplugin`, `Build.cs` | Part of the class path `/Script/EnumStaticSwitch.<Class>` |
| `ExpressionGUID` of the node and of its bits | Inherited from the engine | How an instance finds a parameter after it was renamed (`FollowRename`) |

An instance stores the option **index**, never the option name. Consequences: renaming an option is free, appending is
free, but after inserting, removing or reordering an existing override can point to a different option. Instances that do not override the parameter follow the default,
which `PostEditChangeProperty` looks up by name after an edit; only if the default option itself was removed does its position decide.
If an instance holds an index that no longer exists, the dropdown shows `None` and `ResolveIndex` uses `DefaultIndex`. The stored value is
kept, so the override becomes effective again if the list grows back. `ToIndex` truncates fractions, as the dropdown of the engine does, and
clamps to 0 to 15, so a script that writes -1 gets the first option and not the default.

Names in the interface that differ from the code: the node is called `Static Switch (Enum)` in the node palette
(`GetCreationName`), its caption is `Static Switch (<default option>)` (`GetCaption`).

## 5. Module guide

**`EnumStaticSwitchNaming.h`** holds the naming and bit helpers, shared by both modules.

**`MaterialExpressionEnumStaticSwitch.h/.cpp`**

- *Options*: `SanitizeOptions` enforces 2 to 16 entries with unique, non-empty names. `SetOptions` is the scripting
  entry point (`set_options` in editor Python).
- *Connections*: `MatchOptions` decides which connection belongs to which option after the list changed: the name counts, and
  a name that did not exist before is a renamed option if the option at the same position is gone. `SetOptions` applies this to the
  expression inputs, `RefreshGraphNode` to the pins of an open graph. Both have to agree, because the material editor copies the
  pins back into the expression.
- *Hidden bits*: `EnsureStaticBits` creates or repairs the four bits of one node and can be called at any time in the editor.
  `RepairCollection` does it for a whole material or function and removes bits whose node was deleted.
  `FindCollection` finds the list a node belongs to; read its comments before touching it, the answer depends on
  whether the node lives in a material, a function, the preview copy inside an open editor, or is being pasted.
- *Shared names*: nodes with the same parameter name in the same material or function share options, default, group and
  sort priority. When a property is edited, `PropagateToNodesWithSameName` copies them from the edited node to the others.
  When a node is renamed to a name in use or pasted, the existing node wins: `JoinNodesWithSameName` changes only the newcomer and
  appends the options of the newcomer that have no counterpart, then the caller passes the merged list on with
  `PropagateToNodesWithSameName`. If the merged list would exceed the maximum, the newcomer gets another name instead. Neither reaches into material functions.
- *Translation*: `Compile` is the classic translator, `Build` the experimental new one (section 6). Keep them in step. An option without a
  connection yields 0 for numeric types and default attributes for material attributes; for other types it is a compile error.
  A plain value next to material attributes drives the base color in `Compile`, like in the built-in static switch; `Build` has no special case for this.
- *Name conflicts*: a scalar parameter with the same name in the same material would share value and dropdown with the node, because the
  engine keeps one entry per type and name. The editor calls `ValidateParameterName(false)` for new nodes, which picks a free name; with `true` (paste)
  the name is kept. `Compile` and `Build` report a conflict that remains.
- *Types*: `GetOutputValueType` reports the type of the first connected option, `GetInputValueType` that of the first connected option other
  than the one asked about. One option with material attributes makes the whole node return material attributes; for Substrate all
  connected options have to be Substrate. The node does not check that the options have the same type. All functions that ask the
  connected nodes start with an `FLoopGuard`, because the graph lets users build loops.
- *Parameter*: `GetParameterValue` returns the index and the node itself as `ScalarEnumeration` (`IMaterialEnumerationProvider`),
  which is what makes the engine draw a dropdown. `ForEachEntry` supplies its entries, `ResolveValue` finds the index of an entry. `PostEditChangeProperty`
  also uses `ResolveValue` to look up `DefaultOption`, so entries that are displayed differently from the option names need a separate lookup there.

**`EnumStaticSwitchEditorModule.cpp`** subscribes to `OnObjectModified`, `OnObjectPropertyChanged`, `OnAssetLoaded` and `OnObjectPreSave`.
A change of a material or function repairs the nodes at once and synchronises the loaded instances on the next tick
(`ScheduleDeferredSync`), because the notification arrives before the engine has updated the parameter list.
Saving a material or function repairs the nodes once more, for scripts that change a material without a notification.
`bSyncing` prevents the plugin from reacting to its own edits.

**`EnumStaticSwitchSync.cpp`** contains the sync functions and `FollowRename`, which moves an override to the new
parameter name by comparing expression GUIDs. It does so only if no parameter has the old name any more, the layer association is the same
and the new name has no override yet. Static parameters are written through `UMaterialInstance::UpdateStaticPermutation`,
and only when something changed, because it recompiles the instance.
`SyncOverrides` is the part that material instances and function instances share. `SyncFunctionInstance` only changes the stored values; the caller
has to call `UMaterialEditingLibrary::UpdateMaterialFunction` afterwards, so that the materials using the instance are recompiled. It collects the parameters from
the base function and all functions called inside it.

### Using the node from a script

`SetOptions` and `SetParameterName` change one node and nothing else. A complete edit in editor Python looks like this:

```python
import unreal

library = unreal.MaterialEditingLibrary
node = library.create_material_expression(material, unreal.MaterialExpressionEnumStaticSwitch, -400, 0)
node.set_editor_property("parameter_name", "Color Style")
node.set_options(["Fire", "Ice", "Lightning"], 0)                       # names, default index; once for each node with this name
library.connect_material_expressions(source, "", node, "Ice")           # the input is called like the option
library.connect_material_property(node, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
library.recompile_material(material)                                    # updates the parameter list and the instances
library.set_material_instance_scalar_parameter_value(instance, "Color Style", 1)   # the option index
library.update_material_instance(instance)
```

To read a selection, combine the index with the option names of the node. The value may be inherited from a parent instance or from the default of the node:

```python
names = [str(option.get_editor_property("name")) for option in node.get_editor_property("options")]
index = int(library.get_material_instance_scalar_parameter_value(instance, "Color Style"))
selected = names[index] if 0 <= index < len(names) else None            # None: the default option is used
```

## 6. Engine behaviour that will surprise you

Observed in 5.8 and 5.9.

- **Hidden expressions stay hidden through `SubgraphExpression`.** The graph only draws expressions whose `SubgraphExpression`
  matches the graph. Each bit points at itself, which matches no graph. Do not "fix" this to null: the bits would appear in the graph.
- **Bits are not connected to anything**, so the instance editor treats them as inactive and does not list them. The *Show Inactive* button of
  the instance editor lists them anyway; this is a known cosmetic limit without a hook to avoid it. The *Parameters* panel of the material
  editor would list them too. It works on a copy of the material in the transient package, where the bits do not register themselves (`GetParameterValue`).
- **The Layer Parameters panel shows a heading for every parameter group**, even if all of its parameters are hidden. The bits therefore report the group of
  their switch or, in a layer or blend, the default group of scalar parameters (`UMaterialExpressionEnumStaticSwitchBit::GetParameterValue`). They must not do the
  latter elsewhere: the engine tells groups apart by name only, and one global parameter moves a whole group, with the parameters of all layers, to the details.
  An ordinary function does not know that a layer calls it, so a switch without a group in such a function still causes an empty "Static Switch Parameter Values" heading.
- **The editor of a function or layer instance rebuilds its whole panel after every change.** An open dropdown closes as soon as the keyboard moves the selection.
  This is the engine's behaviour for every parameter with a dropdown.
- **Rebuilding a node's pins can merge connections.** `UEdGraphNode::ReconstructNode` finds the new pin by name, then by index. After an option was
  removed, two old pins can end up on one new pin, and only the first connection survives. `RefreshGraphNode` therefore connects the pins again.
  Do not replace it with `UMaterialGraphNode::RecreateAndLinkNode`: that relinks the whole graph from the expressions, which would drop the
  connections of nodes that are being pasted.
- **The new material translator** (`r.Material.Translator.EnableNew`, off by default) exports its emitter to plugins only since 5.9.
  `ENUM_STATIC_SWITCH_NEW_TRANSLATOR` guards everything that needs it. In 5.8 `Build` calls the base class, which reports the
  expression as unsupported. This macro is the only version difference in the plugin.
- **Parameters in material layers have an association and an index** (`FMaterialParameterInfo`). The classic translator adds them by itself
  in `StaticBoolParameter`. The new one does not tell plugins which layer it is translating, so `FindCurrentLayer` creates a parameter value that is never
  used and reads the layer from it. `SubstrateGenerateMaterialTopologyTree` runs before anything can be emitted and therefore only looks at global parameters.
- **A pasted node first belongs to its graph node**, not to the material, and still points at the bits of the original.
  `EnsureStaticBits` therefore checks the owner and the outer of each bit before it reuses it.
- **Pasting and undo call `PostEditChangeProperty` without naming a property.** For a pasted node this happens while it still has the options it was
  copied with. Reacting to it by updating the other nodes would overwrite them with outdated options, so `PostEditChangeProperty` propagates
  only named property changes. A pasted node joins the existing ones through `ValidateParameterName`, which the editor calls later.
- **A renamed parameter updates only the direct child instances** in the engine. `SyncLoadedInstances` and `OnAssetLoaded` take care of the rest.
- **Dynamic material instances cannot own static permutations.** Setting the scalar at runtime changes nothing; this is intended.
- **Material functions**: while a function is open in the editor, its expressions belong to the function but are listed in the preview material,
  and their `Material` points to that preview material. The bits have to be created inside the function, or Apply leaves them behind.

Approaches that were rejected: nesting the engine's static switches (N-1 checkboxes instead of one dropdown), and a scalar parameter with
runtime comparisons (all branches stay in the shader, and texture objects or material attributes cannot be selected that way).

## 7. Tests

`Source/EnumStaticSwitchEditor/Private/EnumStaticSwitchTests.cpp` holds automation tests that build their own materials; no
project content is needed, and nothing is left behind (`SaveAndReload` and `FunctionInstanceReload` write to the `Saved` folder of the project and clean up). They need a GPU, since they translate and compile real shaders. Build the editor target of a project that contains the plugin, then run:

```
UnrealEditor-Cmd.exe <Project>.uproject -ExecCmds="Automation RunTests EnumStaticSwitch;Quit" -TestExit="Automation Test Queue Empty" -unattended -nopause -nosplash -RenderOffScreen -log
```

To run one test, use its full name, for example `Automation RunTests EnumStaticSwitch.InsideMaterialFunction`. Results are the lines
`Test Completed. Result={...}` in the log.

| Test | Covers |
|---|---|
| `OnlySelectedBranchIsCompiled` | 16 options; the generated shader contains exactly the selected branch |
| `BrokenOptionOnlyMattersWhenSelected` | HLSL that does not compile in one option; also proves that `GetErrors` runs the shader compiler |
| `PermutationsAndInheritance` | Parent and child instances, shared shader maps, adding and removing options |
| `AnyDataType` | Texture objects, material attributes, unconnected options |
| `SharedNamesRenameAndCopies` | Nodes that share a name, a node that joins an existing name, the default option after list edits, duplicating, deleting, renaming |
| `ConnectionsFollowOptions` | Removing, inserting, reordering and renaming options in a real material editor, with undo and redo, for two nodes that share a name |
| `LoopsAreReported` | Two switches connected in a circle give a compile error and nothing worse |
| `OtherParametersAreLeftAlone` | Parameters of other nodes with names that look like ours |
| `ReplacesScalarParameter` | Instances that already override a scalar parameter with the name of the new node |
| `SaveAndReload` | Assets saved, unloaded and loaded again; the parameter renamed while the instance is not loaded |
| `InsideMaterialFunction` | A node inside a function, rename included |
| `MaterialFunctionEditorApply` | Editing and applying the function in a real function editor |
| `FunctionInstanceReload` | A function instance and the material that uses it are not loaded while the parameter is renamed; the same with an instance that has a dropdown value but no bits |
| `FunctionAndLayerInstances` | Picking an option in the editors of a function instance and a layer instance, Apply, override on and off, renaming |
| `MaterialLayers` | A separate selection for each layer and blend, a function nested in a layer, child instances, adding, moving and removing layers |
| `MaterialLayersEditor` | The objects behind the Layer Parameters panel, parameter groups included |
| `Substrate` | Skipped (and reported as passed) unless Substrate is on. Each option against the same graph without the switch and against static switches of the engine |
| `NewMaterialTranslator` | Skipped (and reported as passed) unless the editor runs with `-dpcvars=r.Material.Translator.EnableNew=1` on 5.9 or newer |
| `InstanceEditorDropdown` | The objects behind the instance editor, override on and off |
| `MaterialEditorRoundTrip` | Paste (also of an outdated copy), undo, redo, rename and Apply in a real material editor with an instance editor open |

The tests recognise a branch by a marker text in a Custom node (`MakeBranch`, `FindBranches`): the marker appears in the generated HLSL only if the branch was translated.
Some checks run a few frames later through latent commands, because the instance update is deferred. The engine broadcasts `OnObjectModified` once per object
and frame, so a test that plays two user actions has to give each one a frame of its own.

`GetErrors` draws a thumbnail before it reads the errors: the editor compiles the shaders of a material only when something is drawn with them. Without it, a test only
covers the translation.

The console variable for the new translator only permits it; each material still has to opt in. The tests do this with `UseNewTranslator`. A test that does not call it runs with
the classic translator, whatever the arguments are.

Substrate is a project setting that is read at startup. These arguments turn it on for one run, without changing the project (format 1 is the adaptive GBuffer, 0 the blendable one):

```
-ini:Engine:[/Script/Engine.RendererSettings]:r.Substrate=True,[/Script/Engine.RendererSettings]:r.Substrate.ProjectGBufferFormat=1
```

After a change, run the tests on every supported engine version, without Substrate and with both of its GBuffer formats, on 5.9 also with the new translator, and package once with
`RunUAT BuildPlugin -Plugin=<...>/EnumStaticSwitch.uplugin -Package=<output folder> -StrictIncludes`. The test build uses unity files and can hide a missing include.

## 8. How to make common changes

- **Add a property to the node.** Add the `UPROPERTY`, decide whether nodes with the same name must share it (`PropagateToNodesWithSameName`), and describe it in all three READMEs.
- **More than 16 options.** Raising `NumBits` is not enough: saved materials and instances have four bits. `SyncInstance` adds a missing bit only if the scalar override is
  present and the material already registers the new bit, but `OnAssetLoaded` synchronises instances without repairing the nodes of their materials first.
  An instance that has only its bits (after a rename) no longer counts as complete and would lose its selection. Handle these cases
  and test with assets saved by the old version, loaded and unloaded. Several tests expect four bits per node.
- **Support a new engine version.** Build, run the tests, then look for changed signatures in the overridden `UMaterialExpression` functions. Keep version checks in
  `MaterialExpressionEnumStaticSwitch.h` in the form of named macros.
- **Rename a serialized class or property.** Add a `CoreRedirects` entry and test with assets saved before the change. Redirects do not help with the
  bit suffix: it is part of parameter names that instances store as values, so changing it needs code that still reads the old names.
- **Release a version.** Update `Version` and `VersionName` in `EnumStaticSwitch.uplugin`.

## 9. Conventions

- Tabs, Unreal naming, comments in English that explain why rather than what.
- Every source file starts with the licence line. The project is MIT licensed.
- Do not copy engine source into this repository; it is covered by the Unreal Engine EULA.
- `README_JA.md` and `README_ZH.md` say the same as `README.md`. Change all three together.
- This document is part of a change: update it when the code it describes changes.

## 10. Known limits

- Not tested: platforms other than Windows.
- Not tested: cooking a function instance that has not been saved since a parameter was renamed. Such an instance is repaired one tick after loading, which may be too
  late for the cooker. Loading and saving it in the editor first avoids the question.
- Material layers cannot output Substrate data. This is a limit of the engine (`UMaterialExpressionMaterialAttributeLayers::IsResultSubstrateMaterial`), not of the node.
- Substrate: `GatherSubstrateMaterialInfo` collects the shading models of all options, because it runs before the selection is known. A material that mixes lit and unlit
  options therefore keeps the lit shading model in `PixelMaterialInputs.ShadingModel` even while an unlit option is selected. The static switches of the engine do the same.
- In 5.9 a layered material does not compile if Substrate and the new material translator are both on, with or without this plugin (missing member `SubstrateFrontMaterial0`).
  The layer tests check this with a material that contains only engine nodes, and skip the shader compilation while it is the case.
- With Substrate and the new material translator in 5.9, a switch between a BSDF and a Substrate operator such as `Vertical Layer` does not compile ("Invalid SubstrateSlabBSDF
  operator and BSDF indices"). `UpdateSubstrateNodeIdentifierStack` in the engine only follows a fixed list of operator nodes, so the static switches of the engine fail in the
  same way. A switch that goes straight to *Front Material* works, also from inside a function, and the classic translator, which is the default, has no such limit.
- `UMaterialEditingLibrary::ClearAllMaterialInstanceParameters` removes the scalar but not the static parameters. Without a following
  `UpdateMaterialInstance` the selection comes back when the instance is loaded.
- An instance that was not loaded while the parameter was renamed is repaired in memory when it is loaded, not on disk. It is stored in the new form the next time it is saved.
  A function instance is repaired one tick after loading, because the materials that use it have to be recompiled too, and is marked as changed.
- Two nodes with the same parameter name but different option lists, one in a material and one in a function used by it, are not detected.
- Without the plugin the engine drops the nodes and their connections when it loads a material. Saving the material in that state makes the loss permanent.
- Every combination of options in use is one shader permutation. The plugin does nothing to limit their number.
