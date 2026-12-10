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

1. **导入**：把 `camera.json` 拖进内容浏览器，或用内容浏览器的 Import 按钮。会生成一个 `UFlowHMRCameraTake` 资产，支持重新导入。如果 `camera.json` 同目录或上一级目录有 `pairing.json`，会从里面读取 job id。
   拖入或用 Import 按钮导入时会先弹出导入窗口：可以修改资产名（默认是 `CT_<camera.json 所在目录名>`，目录名里的点号等非法字符会换成 `_`），选择导入范围。窗口上方会显示文件的帧率、总帧数、时长、分辨率和镜头数。名字和已有 Take 重名时窗口会提示将被覆盖；和其它类型的资产重名则不能导入。文件无法解析时，窗口会显示原因，不能导入。
   - **导入范围**：默认是整个文件，起始帧为 0，结束帧为最后一帧。可以切换"按帧"或"按时间"输入：
     - 按帧：起始帧和结束帧都是 camera.json 帧号，两端都包含在内。
     - 按时间：单位是秒，从 camera.json 第 0 帧开始计时，结束时间指最后一帧结束的时刻（例如 30 fps 下 0–10 秒是 300 帧）。输入的时间会取整到最近的帧。秒只是输入方式，Take 里保存的仍然是帧号。
     - 输入框会限制在文件范围内。起始超过结束时，另一端会跟着移动，范围不会为空。"全部"按钮恢复为整个文件。范围下方会同时显示对应的帧号、帧数、秒数和时长。
     - 结束帧选到最后一帧时，Take 的导入选项里记录为 -1（到末尾），这样 camera.json 变长后重新导入也会导到末尾。
     - 如果 `source_track_start` 不为 0，窗口会提示 camera.json 第 0 帧对应 30 fps 源视频的哪一帧。
   - 一次选中多个文件导入时，每个文件都会弹一次窗口，导入范围每个文件都从整个文件开始。同一批里两个文件默认名相同时，后一个会自动加上 `_2`、`_3` 等后缀。在任意一个窗口里点"取消"（或按 Esc）会取消整批剩下的文件，这和引擎自带的 FBX 导入一致。
   - `camera.json` 里的 `fps` 必须在 1–1000 之间，23.98、29.97、59.94 这类 NTSC 帧率会按 N×1000/1001 精确烘焙。`image_size_hw` 必须是两个正数。起始帧必须落在文件的帧范围内；结束帧填 -1 或超出末尾时表示"到末尾"，小于 -1 会报错。
   - 自动化导入（`bAutomated` 的导入任务、在 commandlet 中或无人值守运行）不弹窗，资产名用引擎按文件名定的名字（通常是 `camera`），配置用工厂上设置的 `ImportOptions`。如果那里已有其它类型的同名资产，导入会报错返回（旧版本在这种情况下会崩溃）。
   - 注意：引擎在弹出导入窗口之前，会先按文件名 `camera` 检查目标目录。如果目录里已有叫 `camera` 的资产（例如旧版本导入的 Take），引擎会先问是否覆盖它：选"否"会直接取消这次导入；选"是"再在窗口里改名，原来的 `camera` 不会被覆盖。如果那个 `camera` 是其它类型的资产，引擎会问是否替换，选"是"会在窗口出现前就把它删掉，即使随后在窗口里改了名也一样。插件无法在这一步之前介入，遇到这种情况请先把旧的 `camera` 资产改名。
2. **Take 资产**：按镜头（shot）保存相机关键帧和镜头参数。自己写运行时代码时，可以通过 `GetNumShots` / `GetShotKeys` / `GetKeyTransform` / `GetKeyLens` / `SampleAtFrame` 读取数据。`GetShotKeys`、`SampleAtFrame`、`SampleAtTime` 多了一个 `Data` 参数：默认读处理后的数据，传 `Original` 读导入的原始数据。
3. **处理（非破坏式）**：见下面的"数据处理"。
4. **烘焙**（`UFlowHMRCameraBakeLibrary`，Blueprint 也能调用），用的是处理后的数据：
   - `BakeLevelSequence(Asset)`：每个镜头一台 CineCamera，每个镜头一个 camera cut section，所以切镜头的位置在 Sequencer 里能分开看。
   - `BakeCameraAnimationSequence(Assets)`：每个有相机数据的镜头一个 Camera Animation Sequence（静止镜头也导出），存的是相机空间里相对该镜头第一帧的运动。
   - 两者都会减少关键帧（`KeyReduction`），见下面的"减少关键帧"。
   - 生成资产用 `BakeLevelSequenceAsset` / `BakeCameraAnimationSequenceAssets`。相机动画命名为 `<前缀>_Shot<id>`，同一个镜头 id 出现在多段时再加上 `_F<起始帧>`。已有同名资产只会在新资产烘焙成功后才被替换。这两个函数都不会保存资产，需要自己保存。
   - 在编辑器里批量导出、做右键菜单，用 `UFlowHMRCameraTakeTools`，见下面的"编辑器导出工具"。
   - 接口变化：`BakeCameraAnimationSequence(Assets)` 末尾新增了 `KeyReduction` 参数，`bBakeFocalLength` 也不再有默认值。C++ 和 Python 调用时这两个参数都要传；Blueprint 节点的 `KeyReduction` 可以不连，不连时用默认设置。
   - 接口变化：移除了镜头分类。`EFlowHMRShotKind`、`FFlowHMRCameraShot::Kind`、`FFlowHMRCameraShotChanges::Kind`、`FlowHMR::ClassifyShot` 以及 `ImportOptions` 里的三个分类阈值（`MovingTranslationThreshold`、`MovingRotationThreshold`、`ZoomFocalThreshold`）都已删除。判断镜头有没有相机数据改用 `Keys` 是否为空（C++ 里是 `HasCamera()`）。旧 Take 资产可以直接加载，保存时会去掉这些字段。

## 数据处理

Take 的 `Shots` 始终是从 `camera.json` 导入的原始数据，处理不会修改它。处理结果由 Take 的 `Processing > Edits` 列表从原始数据算出来，烘焙和采样默认都用处理结果。

- **Edits 按顺序叠加**，后面的覆盖前面的。每个 Edit 都可以设置：
  - `Channels`：改哪些数据，可多选位置（Location）、旋转（Rotation）、FOV（即像素焦距 Fx/Fy）。
  - `FirstFrame` / `LastFrame`：帧范围，用 track-relative 帧号，和 `camera.json`、`Shots` 里的帧号一致。`LastFrame = -1` 表示到结尾。
  - `ShotIds`：只处理这些镜头 id。留空表示帧范围内的所有镜头。
  - `BlendFrames`：帧范围的起点或终点落在镜头中间时，在范围内用这么多帧渐入渐出，避免接缝。落在切镜头处的边界不做过渡。
  - `bEnabled`：关掉后保留在列表里，但不起作用。
- **Smooth (Filter Jitter)**：过滤抖动。每一帧取同一镜头内（不跨切镜头）附近帧的高斯加权局部线性拟合，匀速运动能保留，镜头首尾也不会被往内拉。旋转按四元数处理，不在欧拉角上做；FOV 对 Fx 过滤，Fy 按相同比例缩放。`SmoothingFrames` 是高斯的标准差（帧），越大越平滑，同时也会抹掉更多真实运动。
- **Restore Original**：把它的范围和通道恢复成原始数据，覆盖列表里它前面的 Edit。想还原某段数据，可以在列表末尾加一个 Restore Original；想撤掉某个 Edit 的全部效果，直接关掉或删除它。
- **查看改动**：`Processing > Shot Changes` 逐镜头列出改动的关键帧数，以及位置（cm）、旋转（°）、Fx（像素）的最大变化。修改 Edits 后会自动更新。
- Edits 在重新导入、拖入同名文件覆盖已有 Take 时都会保留，并作用在新导入的数据上。帧范围用的是帧号而不是镜头序号，所以改了导入范围也不会错位；超出新范围的部分不起作用。
- 从 Python 或 C++ 直接改 `Edits` 后，要调用 `RefreshProcessedShots`。在编辑器面板里修改、撤销、加载、导入时会自动刷新，烘焙前也会刷新。

## 减少关键帧

原始数据每帧一个关键帧。烘焙时会删掉"用前后保留下来的关键帧线性插值就能还原"的关键帧，包括重复帧、静止段和匀速段。每个通道单独处理，误差有上限：每个原始帧上，烘焙曲线和原始值的差都不超过容差。每个镜头的首帧和末帧总会保留。

| 选项 | 默认 | 单位 |
|---|---|---|
| `bReduceKeys` | 开 | |
| `LocationTolerance` | 0.1 | cm，X/Y/Z 每个通道 |
| `RotationTolerance` | 0.05 | 度，Roll/Pitch/Yaw 每个通道 |
| `FocalLengthTolerance` | 0.01 | mm |

保留下来的关键帧都是线性插值。原始数据抖动明显时，容差比抖动小就删不掉多少，建议先用 Smooth 过滤，再烘焙。

坐标转换：FlowHMR 的 `(x, y, z)` 对应 UE 的 `(x, z, y) * 100`（米转厘米），结果和 UE 原生导入 FlowHMR `camera.fbx` 一致。

## 编辑器导出工具

导出由**导出器**完成，每种资产一个导出器类（`UFlowHMRCameraTakeExporter` 的子类）。目录、命名、校验、替换确认、保存和通知由 `UFlowHMRCameraTakeTools` 统一处理。

内置导出器：

| 导出器 | 资产 | 默认资产名 | 设置 |
|---|---|---|---|
| `UFlowHMRLevelSequenceExporter`（关卡序列） | 每个 Take 一个 Level Sequence；或主序列加每个有相机数据的镜头一个子序列 | `LS_{Name}`；子序列 `LS_{Name}_Shot{ShotId}{DupSuffix}` | 序列结构、子序列资产名、烘焙选项 |
| `UFlowHMRCameraAnimationExporter`（相机动画） | 每个有相机数据的镜头一个 Camera Animation Sequence | `CAS_{Name}_Shot{ShotId}{DupSuffix}` | 烘焙焦距、关键帧精简 |

关卡序列的**序列结构**：

- **单个序列**（默认）：每个镜头一台 CineCamera 和一段 camera cut，都在同一个序列里。
- **主序列 + 镜头子序列**：每个有相机数据的镜头烘焙成一个子序列（一台 CineCamera 加一段铺满全长的 camera cut，帧 0 为镜头首帧）；主序列覆盖整个 Take，用 Shot 轨道按镜头位置排列子序列。没有相机数据的镜头不生成子序列，主序列在该段留空，与源数据一致（“缺失镜头沿用上一相机”不生效）。任一子序列生成失败时不生成主序列。重新导出不会删除镜头变化后不再使用的旧子序列。

所有导出器都有**输出目录**（留空为 Take 所在目录）和**资产名**模板。模板占位符：

| 占位符 | 含义 |
|---|---|
| `{Name}` | Take 名去掉 `CT_` 前缀（没有前缀时为整个名字） |
| `{Take}` | 完整 Take 名 |
| `{ShotId}` | 三位镜头 id |
| `{ShotStart}` | 镜头起始帧 |
| `{DupSuffix}` | 镜头 id 重复出现时为 `_F<起始帧>`，否则为空 |

镜头占位符只能用于按镜头导出的资产。未知占位符、展开后不合法的名字、同一 Take 内重名都会在导出前报错。

`UFlowHMRCameraTakeTools`（Blueprint 和 Python 都能调用，分类 `FlowHMR|Camera|Tools`）：

| 函数 | 作用 |
|---|---|
| `ExportTakesInEditor(Assets, ExporterClass)` | 右键菜单用。弹出导出窗口：选择导出类型、编辑设置、可选导出后保存；然后检查全部目标（有无法写入的或两个 Take 写同一资产时一个都不导出），需要替换时只确认一次，导出并弹出通知。`ExporterClass` 是默认选中的类型，可留空 |
| `PreviewExport(Take, Exporter, Outputs, Error)` | 预览每个导出项的位置和状态：新建、替换或无法写入。通过资产注册表查找，未加载的资产也能查到 |
| `ExportTake(Take, Exporter)` | 导出一个 Take，不弹窗、不保存；有无法写入的导出项时整个不导出 |
| `FilterTakes` / `GetExportBaseName` / `GetExportFolder` / `SaveAssets` | 挑出 Take、`{Name}`、实际输出目录、保存（需要时先签出） |

失败详情在 Output Log（`LogFlowHMRCameraTakeTools`、`LogFlowHMRCameraTakeExporter`、`LogFlowHMRCameraBake`）。相机动画导出不会删除旧资产：改了导入帧范围后重新导入，Take 里已经没有的镜头之前导出的资产需要手动清理。

Python 示例：

```python
exporter = unreal.new_object(unreal.FlowHMRCameraAnimationExporter)
exporter.set_editor_property("asset_name_template", "CAS_{Name}_{ShotId}")
result = unreal.FlowHMRCameraTakeTools.export_take(take, exporter)
```

### 做成 Take 的右键菜单

1. 在插件 Content 里（内容浏览器需勾选 Show Plugin Content）新建 Editor Utility Blueprint，父类选 `AssetActionUtility`。
2. Class Defaults 里把 `Supported Classes` 设为 `FlowHMRCameraTake`。
3. 新建一个不带参数的函数（如"导出"），勾选 Call In Editor，函数体：`Get Selected Assets` → `Export Takes In Editor`（`Exporter Class` 留空）。
4. 编译保存后，右键 Take → Scripted Asset Actions → 导出，在窗口里选择导出类型和设置。

### 自定义导出器

在项目的编辑器模块里继承 `UFlowHMRCameraTakeExporter`（模块依赖 `FlowHMRCameraEditor`），新类型会自动出现在导出窗口的下拉框里：

- 构造函数里设置默认的 `AssetNameTemplate`；需要的设置写成 `UPROPERTY(EditAnywhere)`，会显示在导出窗口里。
- `GetExportTypeName`：显示名。
- `GetExportItems`：列出要导出的资产（资产类型、镜头序号；整个 Take 一个资产时序号为 -1）。调用前框架已刷新处理后的镜头，序号按 `GetShots(Processed)` 计。
- `CreateAsset`：在传入的 Outer（临时包）里生成一个资产，类型必须和导出项一致；放进资产包、替换和保存由框架处理。
- 可选：一个导出项要引用同一次导出的其它资产时（如主序列引用子序列），在导出项的 `DependsOn` 里填被引用项的序号（必须排在前面），并重写 `CreateAssetWithDependencies`，依赖的资产按 `DependsOn` 顺序传入；任一依赖项失败时框架不生成该项。不同导出项要用不同资产名模板时重写 `GetAssetNameTemplate`。

目前只支持 C++ 子类；不想出现在下拉框里的导出器可以加 `UCLASS(HideDropdown)`。

## 许可证

[Apache License 2.0](LICENSE)
