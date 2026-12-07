# UE-FlowHMRCamera

用于 Unreal Engine 的**仅编辑器**插件：把 FlowHMR 导出的外部相机数据（`camera.json`）导入 UE，存成相机 Take 资产，再烘焙成 Level Sequence 和 Camera Animation Sequence。

打包后的游戏不需要这个插件。

## 环境要求

- Unreal Engine 5.8
- 需要启用的引擎插件（`.uplugin` 里已声明）：`TemplateSequence`、`SequencerScripting`

## 安装

把仓库克隆到项目的 `Plugins/` 目录，然后重新生成项目文件并编译：

```
cd <YourProject>/Plugins
git clone https://github.com/Lazarus-glhf/UE-FlowHMRCamera.git FlowHMRCamera
```

如果项目只在编辑器里用这个插件，可以在 `.uproject` 里给它加上 `"TargetAllowList": ["Editor"]`。

## 流程

1. **导入**：把 `camera.json` 拖进内容浏览器，或用下面的 commandlet。会生成一个 `UFlowHMRCameraTake` 资产，支持重新导入。如果 `camera.json` 同目录或上一级目录有 `pairing.json`，会从里面读取 job id。
   拖入或用 Import 按钮导入时会先弹出导入窗口：可以修改资产名（默认是 `CT_<camera.json 所在目录名>`，目录名里的点号等非法字符会换成 `_`），设置帧范围和镜头分类阈值，窗口里也会显示文件的总帧数、帧率、分辨率和镜头数。点 Import 时会先按所选配置解析文件，帧范围不合法会直接在窗口里提示。名字和已有 Take 重名时窗口会提示将被覆盖；和其它类型的资产重名则不能导入。
   - 一次选中多个文件导入时，每个文件都会弹一次窗口。分类阈值会沿用上一个文件的选择，帧范围每个文件重新开始。同一批里两个文件默认名相同时，后一个会自动加上 `_2`、`_3` 等后缀。在任意一个窗口里点 Cancel（或按 Esc）会取消整批剩下的文件，这和引擎自带的 FBX 导入一致。
   - 自动化导入（`bAutomated` 的导入任务、commandlet、无人值守运行）不弹窗，资产名用引擎按文件名定的名字（通常是 `camera`），配置用工厂上设置的 `ImportOptions`。如果那里已有其它类型的同名资产，导入会报错返回（旧版本在这种情况下会崩溃）。
   - 注意：引擎在弹出导入窗口之前，会先按文件名 `camera` 检查目标目录。如果目录里已有叫 `camera` 的资产（例如旧版本导入的 Take），引擎会先问是否覆盖它：选"否"会直接取消这次导入；选"是"再在窗口里改名，原来的 `camera` 不会被覆盖。如果那个 `camera` 是其它类型的资产，引擎会问是否替换，选"是"会在窗口出现前就把它删掉，即使随后在窗口里改了名也一样。插件无法在这一步之前介入，遇到这种情况请先把旧的 `camera` 资产改名。
2. **Take 资产**：按镜头（shot）保存相机关键帧和镜头参数。自己写运行时代码时，可以通过 `GetNumShots` / `GetShotKeys` / `GetKeyTransform` / `GetKeyLens` / `SampleAtFrame` 读取数据。
3. **烘焙**（`UFlowHMRCameraBakeLibrary`，Blueprint 也能调用）：
   - `BakeLevelSequence(Asset)`：每个镜头一台 CineCamera，每个镜头一个 camera cut section，所以切镜头的位置在 Sequencer 里能分开看。
   - `BakeCameraAnimationSequence(Assets)`：每个运动或变焦镜头一个 Camera Animation Sequence，存的是相机空间里相对该镜头第一帧的运动。

坐标转换：FlowHMR 的 `(x, y, z)` 对应 UE 的 `(x, z, y) * 100`（米转厘米），结果和 UE 原生导入 FlowHMR `camera.fbx` 一致。

## Commandlet

```
UnrealEditor-Cmd.exe <Project>.uproject -run=FlowHMRCameraImport "-Json=<path/camera.json>" [-Dest=/Game/FlowHMR]
    [-Name=<base name>] [-FrameStart=0] [-FrameEnd=-1] [-NoLevelSequence] [-NoCameraAnims] [-CameraAnimFocal]
```

生成 `<Dest>/CT_<Name>`（Take）、`<Dest>/LS_<Name>`（Level Sequence）和 `<Dest>/CAS_<Name>_Shot<id>`（相机动画）。不传 `-Name` 时，`<Name>` 取 `camera.json` 所在的目录名，点号等非法字符会换成 `_`（例如 `take.v2` 得到 `take_v2`；旧版本会截成 `take`），不管文件本身叫什么。同一个镜头 id 出现在多段时，名字后面会加上 `_F<起始帧>`。已有同名资产只会在新资产烘焙成功后才被替换。任何资产导入、烘焙或保存失败时，commandlet 返回 1。

重跑 commandlet 时，如果已有同名的 `CT_<Name>`，它的 `SensorWidth` 和分类阈值会保留，帧范围则以命令行参数为准。

`camera.json` 里的 `fps` 必须在 1–1000 之间。23.98、29.97、59.94 这类 NTSC 帧率会按 N×1000/1001 精确烘焙。`image_size_hw` 必须是两个正数。`-FrameStart` 必须落在文件的帧范围内。`-FrameEnd=-1` 或超出末尾时表示"到末尾"，小于 -1 会报错。

PowerShell 5.1 下要给参数加引号，否则 `-Json=a.b` 会在点号处被拆开。

## 许可证

[Apache License 2.0](LICENSE)
