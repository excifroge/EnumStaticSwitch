# Enum Static Switch: A Multi-Option Static Switch for Unreal Engine Materials

[![license](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)
[![unreal](https://img.shields.io/badge/Unreal%20Engine-5.8%2B-green.svg)](#requirements)

**Documentation** ([English](README.md), [日本語](README_JA.md), [中文](README_ZH.md))

<p align="center">
  <img width="100%" src="Docs/Images/dropdown.webp" alt="Selecting an option from a dropdown in a Material Instance"><br>
</p>

*Enum Static Switch* is an Unreal Engine plugin that adds a static switch node with 2–16 inputs to the Material Editor. In Material Instances, it appears as a dropdown.

The engine's built-in static switch has just two inputs: True and False. More options mean nesting switches and adding more checkboxes to Material Instances. This node combines them into a single parameter.

**Features**

* **One parameter, one dropdown**: Choose the number and names of the options. Each option has its own input pin
* **Only the selected branch is compiled**: Other inputs are excluded from the shader, with no runtime overhead, just like the built-in static switch
* **More than numeric values**: Inputs can also be Texture Objects or Material Attributes
* **No engine changes**: Install it directly in your project. Packaged games do not depend on the plugin

> **AI-Friendly**: I've included an English [AGENTS.md](AGENTS.md) with the code structure, design rationale, and things to watch for. If you want to modify the plugin, have your AI read it first.

## Installation

#### Requirements

* Unreal Engine 5.8 or later (tested on 5.8 and 5.9), Windows
* Visual Studio 2022 or 2026 with the “Game development with C++” workload. The plugin is distributed as source code and needs to be compiled the first time you open the project

#### Steps

1. Click **Code > Download ZIP** on this page and extract the archive.
2. Rename the extracted folder to `EnumStaticSwitch` and place it in your project's `Plugins` folder (create it if needed). The resulting layout should be:

   ```
   YourProject/
   ├─ YourProject.uproject
   └─ Plugins/
      └─ EnumStaticSwitch/
         ├─ EnumStaticSwitch.uplugin
         └─ Source/
   ```

3. Open the project. When the editor reports missing modules and asks whether to rebuild them, choose **Yes**. This also works for Blueprint-only projects.

## Usage

<p align="center">
  <img width="80%" src="Docs/Images/node.png" alt="The Static Switch (Enum) node in the Material Editor"><br>
</p>

1. Right-click in the Material Editor, search for `Static Switch (Enum)`, and add the node.
2. Select the node and configure it in the Details panel:

   | Property | Description |
   |---|---|
   | Parameter Name | The parameter name shown in Material Instances |
   | Options | The option list. Click **+** to add an entry; its Name is the option's name. Each option has its own input pin |
   | Default Option | The option selected by default |
   | Group / Sort Priority | The parameter's group and sort order in Material Instances, as with other parameters |

3. Connect the inputs, wire the node's output into your material, and click **Apply**.
4. Right-click the material in the Content Browser, create a Material Instance, and open it. Check the box to the left of the parameter, then choose an option from the dropdown.

Nodes with the same Parameter Name in the same material graph share one dropdown and one option list.

## Notes

* **Selections can only be changed in the editor.** Like the built-in static switch, this cannot be switched at runtime. Changing the parameter through Blueprints at runtime has no effect.
* **A set of shaders is compiled for each combination in use.** Keep the number of combinations in mind when using multiple switches in one material.
* **Append new options to the end of the list.** Material Instances store the option index. After inserting, deleting, or reordering entries, check existing Material Instances: they may now select a different option. Renaming options does not affect their selections.
* **Do not use the same parameter name as a Scalar Parameter.** If both share a name in the same material, the node reports a compile error.
* **Everyone editing these materials needs the plugin installed.** Opening a material in a project without the plugin removes this node and its connections. Do not save the material in that state, or the loss will be permanent.
* Enabling **Show Inactive** in a Material Instance reveals checkboxes with `__EnumSwitchBit` in their names. The plugin controls them automatically; you do not need to edit them.
* Using the engine's experimental new material translator requires Unreal Engine 5.9 or later.
* Substrate and Material Layers are supported. With Material Layers, each layer has its own dropdown. Material Layers cannot output Substrate materials; this is a limit of the engine itself.
* Platforms other than Windows have not been tested.

## License

This project is released under the [MIT License](LICENSE).

Unreal and Unreal Engine are trademarks or registered trademarks of Epic Games, Inc. in the United States and other countries. This plugin is independently developed and has no affiliation or partnership with Epic Games.
