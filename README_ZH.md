# Enum Static Switch：Unreal Engine 材质的多选项静态开关

[![license](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)
[![unreal](https://img.shields.io/badge/Unreal%20Engine-5.8%2B-green.svg)](#环境要求)

**文档** ([English](README.md), [日本語](README_JA.md), [中文](README_ZH.md))

<p align="center">
  <img width="100%" src="Docs/Images/dropdown.webp" alt="在材质实例里用下拉框切换选项"><br>
</p>

*Enum Static Switch* 是一个 Unreal Engine 插件，为材质编辑器添加一个有 2–16 路输入的静态开关节点。在材质实例里，它显示为一个下拉框。

引擎自带的静态开关只有 True 和 False 两路，选项一多就要把开关一层层套起来，材质实例里也会多出一排勾选框。这个节点把它们合成一个参数。

**核心特点**

* **一个参数，一个下拉框**：选项的数量和名字由你决定，每个选项对应节点上的一个输入引脚
* **只编译选中的一路**：其他输入不会进入 Shader，和自带的静态开关一样没有运行时开销
* **不限于数值**：输入也可以是纹理对象 (Texture Object) 或材质属性 (Material Attributes)
* **不修改引擎**：直接装进工程，打包后的游戏不依赖这个插件

> **AI-Friendly**：我准备了一份面向 AI 的交接文档 [AGENTS.md](AGENTS.md)（英文），说明代码的结构、设计思路和注意事项。想自己修改这个插件时，可以先让你的 AI 阅读它。

## 安装

#### 环境要求

* Unreal Engine 5.8 或更新的版本（已在 5.8 和 5.9 上测试），Windows
* Visual Studio 2022 或 2026，并安装“使用 C++ 的游戏开发”工作负载。插件以源代码的形式提供，第一次打开工程时需要编译一次

#### 步骤

1. 点击本页面的 **Code > Download ZIP**，解压。
2. 把解压出来的文件夹改名为 `EnumStaticSwitch`，放进工程的 `Plugins` 文件夹（没有就新建一个）。放好以后是这样：

   ```
   你的工程/
   ├─ 你的工程.uproject
   └─ Plugins/
      └─ EnumStaticSwitch/
         ├─ EnumStaticSwitch.uplugin
         └─ Source/
   ```

3. 打开工程。编辑器提示缺少模块、询问是否重新编译时，选择 **Yes**。纯蓝图工程也可以这样安装。

## 使用方法

<p align="center">
  <img width="80%" src="Docs/Images/node.png" alt="材质编辑器里的 Static Switch (Enum) 节点"><br>
</p>

1. 在材质编辑器里右键，搜索 `Static Switch (Enum)` 并添加节点。
2. 选中节点，在细节 (Details) 面板里设置：

   | 属性 | 说明 |
   |---|---|
   | Parameter Name | 材质实例里显示的参数名 |
   | Options | 选项列表，点 **+** 添加，每一项的 Name 就是选项的名字。每个选项对应一个输入引脚 |
   | Default Option | 默认选中的选项 |
   | Group / Sort Priority | 参数在材质实例里的分组和顺序，和其他参数相同 |

3. 连接各个输入，把节点的输出接到材质里，点击 **Apply**。
4. 在内容浏览器里右键这个材质，创建材质实例并打开。勾选参数左侧的复选框，从下拉框里选择。

同一张材质图里的几个节点使用相同的 Parameter Name 时，它们共用一个下拉框和一份选项列表。

## 注意事项

* **只能在编辑器里切换。** 和自带的静态开关一样，运行时不能切换，用蓝图修改这个参数不会改变结果。
* **每种用到的组合都会编译一套 Shader。** 一个材质里有多个开关时，请留意组合的数量。
* **新选项请加在列表末尾。** 材质实例记录的是选项的序号。在中间插入、删除或调整顺序后，请检查已有的材质实例，它们可能对应到别的选项。只改名字没有影响。
* **参数名不要和 Scalar Parameter 重复。** 同一个材质里两者重名时，节点会报编译错误。
* **所有编辑这些材质的人都需要安装插件。** 在没有安装插件的工程里打开材质时，这个节点和它的连线会丢失。这时请不要保存材质，否则无法恢复。
* 在材质实例里打开 **Show Inactive** 时，会看到名字里带 `__EnumSwitchBit` 的勾选框。它们由插件自动控制，不需要手动修改。
* 使用引擎的实验性新材质翻译器时，需要 Unreal Engine 5.9 或更新的版本。
* 支持 Substrate 和 Material Layers。使用 Material Layers 时，每一层都有自己的下拉框。Material Layers 不能输出 Substrate 材质，这是引擎本身的限制。
* 尚未在 Windows 以外的平台上测试。

## 许可证

本项目以 [MIT License](LICENSE) 发布。

Unreal 和 Unreal Engine 是 Epic Games, Inc. 在美国及其他国家和地区的商标或注册商标。本项目是独立开发的插件，与 Epic Games 没有从属或合作关系。
