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

生成 `<Dest>/CT_<Name>`（Take）、`<Dest>/LS_<Name>`（Level Sequence）和 `<Dest>/CAS_<Name>_Shot<id>`（相机动画）。同一个镜头 id 出现在多段时，名字后面会加上 `_F<起始帧>`。已有同名资产只会在新资产烘焙成功后才被替换。任何资产导入、烘焙或保存失败时，commandlet 返回 1。

重跑 commandlet 时，如果已有同名的 `CT_<Name>`，它的 `SensorWidth` 和分类阈值会保留，帧范围则以命令行参数为准。

`camera.json` 里的 `fps` 必须在 1–1000 之间。23.98、29.97、59.94 这类 NTSC 帧率会按 N×1000/1001 精确烘焙。`image_size_hw` 必须是两个正数。`-FrameStart` 必须落在文件的帧范围内。`-FrameEnd=-1` 或超出末尾时表示"到末尾"，小于 -1 会报错。

PowerShell 5.1 下要给参数加引号，否则 `-Json=a.b` 会在点号处被拆开。

## 许可证

[Apache License 2.0](LICENSE)
