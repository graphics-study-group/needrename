# 点光源阴影调研与接入设计

**目标为最多 4 盏动态投影点光源，与现有 1 盏级联方向光同时工作。** 每盏点光源有独立的照明半径和距离衰减。
Forward、Deferred 和编辑器共用同一套场景数据与阴影绘制，内置 PBR 和 Blinn-Phong 共用逐灯采样。
本轮每帧重绘有效槽的六个面，不做阴影缓存、烘焙或动态图集。

运行时采用 512² 面分辨率、默认半径 10，按组件创建顺序选灯。CPU 剔除仅保留为后续研究。
可直接阅读[接入方案](#接入方案)、[剔除方案](#剔除方案后续研究)和[验证与实施步骤](#验证与实施步骤)。

## 场景迁移

旧场景缺少 `m_range` 时使用 10 个世界单位。颜色、强度和投影请求保持原值。请按实际距离重新调整强度，原来被跳过的投影点光源也会参与照明。非正或非有限半径以及非有限位置只在运行时排除，序列化继续使用 AnnoRefl 的通用规则。下文 CPU 剔除方案留待后续，当前所有活动面共享一份投影物体列表。

### 渲染图接入和验收边界

内置管线在导入模型矩阵后调用 `rg:AddSceneShadowPasses(true, true)`。依次返回方向光和点光深度图句柄。需要阴影的光照 Pass 要声明对应句柄的 `shader_sampled` 读取。旧接口 `AddShadowCascadePasses` 只启用方向光阴影。自定义材质需显式提供 `PointShadowmap` 标签，内置库复用扩展后的阴影模板。点光源沿用场景对象的世界位置，网格可使用 GPU 模型矩阵。

当灯心恰好贴在接收面棱边上时，Deferred 的深度和法线量化误差可能被近场衰减放大。该场景单独输出诊断数据，不纳入常规画面对比。普通布灯仍要求至少 99% 的表面像素各通道差值不超过 6/255。

## 成熟引擎的做法

比较时要拆开三个问题。灯从哪些方向看场景？光照着色器最终读什么纹理？哪些深度能在下一帧复用？
下列引擎都能从六个方向绘制，存储和更新方式各有不同。

### Unity URP 14.0.12 的六面图集与共享采样

[URP 手册](https://docs.unity3d.com/Packages/com.unity.render-pipelines.universal@14.0/manual/Shadows-in-URP.html#shadow-atlases)
规定点光源绘制六张阴影图，聚光灯绘制一张，两者共用一张二维图集，方向光另用一张。
例如每面 512 × 512 时，2048 × 2048 图集能放 16 面，即两盏点光源和四盏聚光灯。
图集空间紧张时，URP [估算降采样倍率，放不下最低可用分辨率时剔除低优先级灯的阴影请求](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/Runtime/Passes/AdditionalLightsShadowCasterPass.cs#L606-L623)。

从源码看，灯索引和面索引分两步解析。

1. [Forward](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/ShaderLibrary/RealtimeLights.hlsl#L259-L273) 从物体的灯列表取得索引，
   [Deferred](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/Runtime/DeferredLights.cs#L881-L901) 从阴影绘制阶段查询索引并设置 `_ShadowLightIndex`。
   两者都调用 [`AdditionalLightShadow`](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl#L444-L449)，可对照 [Deferred 点光源着色代码](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/Shaders/Utils/Deferred.hlsl#L22-L48)。
2. 每盏灯的 [`shadowParams.w` 保存首个切片索引](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/Runtime/Passes/AdditionalLightsShadowCasterPass.cs#L746-L771)，每面的矩阵已包含
   [图集缩放和偏移](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/Runtime/Passes/AdditionalLightsShadowCasterPass.cs#L821-L834)。[实时阴影函数](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/ShaderLibrary/Shadows.hlsl#L351-L378)
   对负索引返回全亮，否则按从灯指向接收点的方向计算 `CubeMapFaceID(-lightDirection)`，
   加到首索引上，只采样选中的面。为减少面边界漏光，URP 还会按分辨率和过滤方式
   [扩大每面的投影视角](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/Runtime/Passes/AdditionalLightsShadowCasterPass.cs#L211-L273)。

### Google Filament 1.68.0 的逐面剔除与边缘过滤

Filament 为每盏点光源建立[六个连续的阴影视图](https://github.com/google/filament/blob/v1.68.0/filament/src/ShadowMapManager.cpp#L210-L224)，
底层用[二维纹理数组](https://github.com/google/filament/blob/v1.68.0/filament/src/ShadowMapManager.cpp#L261-L270)。
它用[每面的视锥检查物体的世界空间包围盒](https://github.com/google/filament/blob/v1.68.0/filament/src/ShadowMapManager.cpp#L946-L974)，
光照阶段按[世界位置差选面，再将面号加到阴影索引上](https://github.com/google/filament/blob/v1.68.0/shaders/src/surface_light_punctual.fs#L209-L226)。
为使双线性过滤能读到相邻方向的有效深度，它还会[给每面留一圈纹素，并把几何体画进这圈边界](https://github.com/google/filament/blob/v1.68.0/filament/src/ShadowMap.cpp#L1304-L1348)。
这两处细节直接影响多灯成本和面交界处的亮线。

### Godot 4.4 的两种投影与一种采样格式

[Godot 手册](https://docs.godotengine.org/en/4.4/tutorials/3d/lights_and_shadows.html#omni-shadow-mapping)
说明默认使用精度较高的 Cube。直接绘制双抛物面（Dual Paraboloid）只需覆盖两个半球，但轮廓可能变形，
更适合形状不规则、细分充分的几何体。阴影图集有缓存，减少绘制面数对帧耗时的影响取决于更新频率。

核对 [Forward+ 源码](https://github.com/godotengine/godot/blob/4.4-stable/servers/rendering/renderer_rd/forward_clustered/render_forward_clustered.cpp#L2652-L2719)
和 [Mobile 源码](https://github.com/godotengine/godot/blob/4.4-stable/servers/rendering/renderer_rd/forward_mobile/render_forward_mobile.cpp#L1352-L1419)
可以看到，Cube 模式先画六面，第六面完成后调用两次 `copy_cubemap_to_dp`，把两个半球分别写入图集。
双抛物面模式则把几何体直接画进这两个区域。两种模式的
[PCF 采样代码](https://github.com/godotengine/godot/blob/4.4-stable/servers/rendering/renderer_rd/shaders/scene_forward_lights_inc.glsl#L554-L568)
都按单位方向 `d` 的 Z 分量符号选半球，用 `d.xy / (1 + abs(d.z))` 计算投影坐标。
忽略偏移时，比较深度为 `1 - 到灯的距离 / 灯半径`。

### Unreal Engine 5.6 的传统阴影缓存和虚拟阴影图

**传统阴影图。** [RenderCore API](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Runtime/RenderCore?application_version=5.6#:~:text=DoesRuntimeSupportOnePassPointLightShadows)
提供单遍绘制点光源立方体阴影图的能力查询，支持情况取决于平台。
[可移动灯光文档](https://dev.epicgames.com/documentation/en-us/unreal-engine/movable-light-mobility-in-unreal-engine?application_version=5.6#shadow-map-caching)
指出，标为 Movable 但保持不动的点光源可以缓存符合条件的 Static 或 Stationary 物体的阴影。
这会占用额外显存，灯移动后无法继续复用，默认也排除使用 World Position Offset 的材质。

**虚拟阴影图（VSM）。** 点光源仍有[六个面，每面虚拟分辨率为 16K × 16K](https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.6#local-lights)。
引擎根据屏幕深度按需分配和绘制 [128 × 128 的页](https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.6#goals-of-virtual-shadow-maps)。
[投影物移动会使其包围盒覆盖的页失效，灯移动会使该灯所有缓存页失效](https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.6#caching)。
前向渲染的透明物体可能需要屏幕深度未覆盖的位置，因此引擎还会为局部灯标记
[最粗一级的页](https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.6#coarse-pages)，这部分也有绘制成本。

**成本判断。** 六面描述的是覆盖方向，不能据此认定要提交六次绘制或每个像素要查六张图。
评估方案时应分别记录更新阴影深度的耗时、常驻与临时显存、接收端过滤耗时。
对大量静止灯和少量移动物体，缓存命中率值得优先测量。对频繁移动的灯，先测每帧重绘的代价。

## 接入方案

### 现有接口与职责

| 环节 | 当前行为 | 本次改动 |
| --- | --- | --- |
| 组件和收灯 | [LightComponent](../engine/Framework/Component/RenderComponent/LightComponent.h#L26-L36) 默认开启投影。[WorldSystem](../engine/Framework/World/WorldSystem.cpp#L55-L165) 对开启投影的点光源只报警，没有加入任何灯列表。 | 所有有效点光都参与附加灯选择，随后分配最多四个阴影槽。 |
| 渲染数据 | [SceneDataManager](../engine/Render/RenderSystem/SceneDataManager.cpp#L38-L123) 为一盏方向光预留四层，另有 16 条无影灯记录。[SetLightPoint](../engine/Render/RenderSystem/SceneDataManager.cpp#L457-L481) 仍为断言占位。 | 保持方向光路径，给附加灯补充点光参数，独立持有点光源的 24 层深度数组。 |
| 阴影绘制 | [级联绘制](../engine/Framework/Tools/ShadowCascadeResources.cpp) 借用常驻纹理，筛选投影物体，每层单独开始和结束渲染。[阴影顶点程序](../builtin_assets/shaders/shadowmap.vert.0.glsl) 通过推送常量选矩阵。 | 共用单层深度绘制。点光源使用六面透视投影，不跟随主相机。 |
| 光照 | [Forward](../builtin_assets/pipeline/forward_pipeline.luau) 的 `Main Lit pass` 和 [Deferred](../builtin_assets/pipeline/deferred_pipeline.luau) 的 `Deferred Lighting` 都声明阴影采样。两者进入相同的 [PBR](../builtin_assets/shaders/include/engine/pbr_lighting.glsl) 或 [Blinn-Phong](../builtin_assets/shaders/include/engine/blinn_lighting.glsl) 函数。 | 在共享的附加灯循环中取光照方向、衰减和可见度。Deferred 已能[从深度还原世界位置](../builtin_assets/shaders/include/engine/deferred_inputs.glsl)，不改 G-Buffer 格式或模板路由。 |

```text
LightComponent  →  WorldSystem::UpdateLightData  →  SceneDataManager
                            │                            │
                 编辑器读取同一选择结果          每帧上传灯表和 VP 矩阵
                                                         │
模型矩阵 + 投影物列表 ─┬─ 方向光 CSM Pass ── 4 层 ────────┤
                      └─ 点光源阴影 Pass ─ 24 层 ────────┤
                                                    场景 set 0
                                                         │
                          ┌──────────────────────────────┴──────────────┐
                    Forward 物体绘制                       Deferred 全屏光照
                          └───────── 共享光照函数和阴影比较 ─────────────┘
```

### 灯光参数和距离衰减

在 `LightComponent` 增加 `REFL_SER_ENABLE float m_range{10.0f}`，单位为世界单位。只对 Point 生效。
照明球半径、点光阴影远裁剪面和粗剔除半径使用同一个值。方向光仍使用 `m_shadow_distance` 和
`m_cascade_count`。点光只用一个半径，避免阴影消失后直接光仍然穿墙。

- 旧场景缺少 `m_range` 时使用默认值，保留原 `m_cast_shadow` 和颜色强度。已有点光会随距离变暗，
  之前被忽略的投影点光会开始发光，旧场景可能需要重调强度。新增[创建菜单](../app/editor/Editor/Widget/HierarchyWidget.cpp#L104-L123)
  的点光预设可显式关闭投影，保留组件原有默认值，防止改变方向光行为。
- [Inspector](../app/editor/Editor/engine_impl/Inspector/LightComponentInspector.cpp#L45-L95) 对点光显示 Range、Cast Shadow 和实际槽位或未入选原因。
  无影点光也能编辑 Range。切换类型不覆盖其他字段。Spot 继续沿用当前未支持行为。
- 建议把有效半径限制在 0.01 到 10000 个世界单位。非正、非有限半径或非有限位置不加入本帧列表，
  正值超出区间则在收灯时钳制并提示。非法数据只在状态变化时报告，避免每帧重复。

令 `P` 为世界坐标接收点，`B` 为灯位置，`R` 为有效半径。借用
[URP 的平滑平方反比曲线](https://github.com/Unity-Technologies/Graphics/blob/03ca85dffdde4b7bc1d6870074e6f5ff9f0352a3/Packages/com.unity.render-pipelines.universal/ShaderLibrary/RealtimeLights.hlsl#L61-L76)，
保留项目原有的相对强度单位。下面是建议的计算顺序。

```text
d² = dot(B - P, B - P)
若 d² >= R² 或 d² <= 1e-12，跳过本灯
q = d² / R²
w = max(0, 1 - q²)
attenuation = w² / max(d², 0.1²)
radiance = color × intensity × attenuation × visibility
```

0.1 是近距离亮度上限对应的长度，可抑制灯心附近的过曝和数值异常。与灯心重合时方向无定义，因此单独跳过。
例如 R = 10 时，在距离 1、2、5、10 处的衰减系数约为 0.9998、0.2492、0.0352、0。
范围判断先于阴影采样和材质计算。开关投影只影响 `visibility`，不改变距离曲线。

### 灯列表与四个阴影槽

保留[方向光优先级](../openspec/specs/directional-shadow-cascades/spec.md)，`GetShadowCastingLight()` 仍只查询方向光。
保持原来的附加灯上限 16，包含无影方向光、降级的方向光和全部入选点光。四个阴影槽是这些点光的附加能力。
不要把 `MAX_SHADOW_CASTING_LIGHTS` 从 1 改成 5，该常量控制现有 CSM 布局。

1. 每帧在场景命令队列刷新后，按组件顺序选出第一盏请求投影的方向光。其余受支持的有效灯按原顺序截取前 16 条。
2. 在这 16 条中依次为请求投影且能生成有效矩阵的点光分配槽 0 到 3。第 5 盏及之后继续出光。
   第 17 条附加灯仍按原规则忽略。两种超限给出不同提示。创建顺序能避免镜头移动导致换灯，但远处灯也可能长期占槽。
3. 每次收灯从空结果生成当前帧的灯表和槽表。关闭、删灯、切换类型或换场景时，下一帧重新分配，活动槽连续。
   例如附加灯编号为 1、4、7、9、12 的五盏点光都请求投影，前四盏入选。删除编号 4 的灯后，原来的第 12 号灯补入。
   重新按本帧灯表写索引，禁止沿用旧编号。
4. `WorldSystem` 负责场景遍历、方向光选择和附加灯截取。Render 只接收位置、辐射强度、半径和投影请求等数值。
   编辑器通过 `ComponentHandle` 查询本帧分配结果，不再独立排名。场景切换后清空结果，不跨场景缓存组件指针。

建议给 `SceneDataManager` 新增批量入口 `SetAdditionalLights(span<const AdditionalLight>)`，一次替换附加灯表，
内部完成参数打包、矩阵生成和槽分配，返回按输入序号排列的状态供 Framework 关联句柄。
原有手工写灯入口保留，`SetLightPointNonShadowCasting` 走默认半径和无影路径。
原占位 `SetLightPoint(index, position, intensity, radius)` 的 index 对应附加灯序号。
手工入口与批量入口共用同一套打包逻辑，按已声明数量按序分槽，更新某一项不会连续占用新槽。

图构建通过 `GetPointShadowMapTexture()` 借用数组。帧录制通过 `GetPointShadowLights()` 取得当前活动槽的只读视图，
每槽给出灯位置、半径、六面矩阵和剔除平面。上传与剔除共用一份矩阵计算结果。该视图只在本帧使用。
灯位沿用 [WorldSystem 的世界变换](../engine/Framework/World/WorldSystem.cpp#L145-L165)，逐帧更新即可移动灯光。
GPU 驱动的网格可照常投影。若灯自身也挂在只由 GPU 更新位姿的刚体下，需要额外解决灯位同步，当前收灯路径无法保证与当帧刚体一致。

### 场景布局与资源预算

使用一个 `512 × 512 × 24` 的 D32SFLOAT 二维深度数组，每灯六层，`is_cube_map = false`，单采样、单 mip。
创建场景数据时一次分配，RenderGraph 只借用。深度纹素占 24 MiB，即使没有活动灯也保留。
加上原四层 2048² CSM，合计 88 MiB，未计驱动对齐、元数据和小型回退纹理。

该选择复用现有单层写入和整数组采样。[Vulkan 的视图选择](../engine/Rhi/Backend/Vulkan/Texture/Texture.cpp#L20-L54) 对立方体纹理始终返回 Cube，
[WebGPU 的子资源视图](../engine/Rhi/Backend/WebGPU/Texture/Texture.cpp#L180-L210) 仅将单层 2DArray 转为 2D。
真正的 Cubemap 还需要补两端的单面附件视图。四盏灯固定分辨率下，二维数组可以省去图集分配和邻块隔离。

同步扩展 [C++ 场景块](../engine/Render/RenderSystem/SceneDataManager.cpp#L38-L107) 与
[scene.glsl](../builtin_assets/shaders/include/engine/scene.glsl)。建议以下 std140 布局，保留前缀以及 `light_source.w` 的类型标记。
附加灯字段 `noncasting_lights` 暂时保留旧名，避免破坏项目着色器。

| 字节偏移 | 数据 | 含义 |
| ---: | --- | --- |
| 0 | 原场景块，864 B | 计数、方向光、级联和附加灯源及颜色不变 |
| 864 | `vec4 point_params[16]` | 按附加灯序号存 `(range, 1/range², near, slot + 1)`，w 为 0 表示无阴影，方向光整项清零 |
| 1120 | `mat4 point_vp[24]` | 按 `layer = 6 * slot + face` 存六面投影与视图矩阵的乘积 |
| 2656 | `vec4 point_uv_scale_bias` | 用 [ShadowUvScaleBias](../engine/Render/RenderSystem/SceneDataManager.h#L71-L88) 填写，场景无方向光也有效 |

合计 **2672 B**。新增常量 `MAX_POINT_SHADOW_LIGHTS = 4`、`POINT_SHADOW_FACES = 6`、`POINT_SHADOW_SIZE = 512` 和
`POINT_SHADOW_BORDER = 2`，矩阵数和纹理层数由常量推导。C++ 加大小和偏移断言，扩展[常量一致性测试](../test/unit/render/shadow_constants_test.cpp)。

场景 set 0 保留 binding 0 灯表、1 方向光阴影、2 拆分采样器预留位、3 模型矩阵。
新增 **一个** `sampler2DArrayShadow`，Vulkan 用 binding 4，WebGPU 按[烘焙规则](../tools/shader_baker/wgsl_bake.cpp#L61-L98)
用纹理 4 和比较采样器 5。同步更新初始描述符、在途帧写入、WebGPU bind group 和回退绑定。

### 绘制与读取

在 `Render/Shadow` 增加 `BuildPointShadowViews(position, range)`，一次返回六个 VP、近远平面和有效标志，
不需要相机。输入使用世界空间位置，忽略点光自身旋转和缩放。建议按以下约定读写同一份矩阵。

| 项目 | 约定 |
| --- | --- |
| 面序 | `+X, -X, +Y, -Y, +Z, -Z`，前四面向上取 +Z，后两面取 +Y。以最大绝对分量选轴，平局优先 X、Y、Z。 |
| 投影 | 右手系，深度 0 到 1，宽高比 1。建议 `near = min(0.05, 0.005 × range)`，`far = range`。太靠近灯的遮挡物会被裁掉，需用测试场景调节。 |
| 接缝 | N = 512，每侧留 g = 2 个纹素，整层都画。实际视角取 `2 atan(N / (N - 2g))`，约 90.45°。保留[投影的后端 Y 翻转](../engine/Render/Pipeline/Renderer/Camera.cpp#L51-L66)。 |
| 索引 | 纹理层和点光矩阵均为 0 到 23。阴影绘制的 `pc.camera_id` 前 4 项留给方向光，点光取 `MAX_SHADOW_CASTING_LIGHTS * MAX_SHADOW_CASCADES + layer`，即 4 到 27。该值只在阴影顶点程序中作视图索引，不能用于访问相机数组。 |

**图构建。** 在 [ShadowCascadeResources](../engine/Framework/Tools/ShadowCascadeResources.cpp) 旁提供
`AddSceneShadowPasses(builder, system, model_matrices, add_passes, add_draws)`，内部调用原有 CSM 逻辑并新增一个
`Point Shadow` 图 Pass。旧 `AddShadowCascadePasses` 保留方向光语义。
同步更新 [Luau 绑定](../engine/Framework/Script/Render/RenderGraphFacade.cpp#L386-L426)、
[类型声明](../engine/Framework/Script/Luau/RenderPipeline.d.luau#L43-L51)和
[编辑器独立 C++ 图](../app/editor/Editor/Render/EditorRenderGraphBuilder.cpp#L84-L112)。
每种外部纹理在同一图中只导入一次，重复调度应报错，避免为同一纹理生成彼此独立的图句柄。

```lua
-- 两个内置脚本均在 ImportModelMatrices() 后调用，reads 是各自的光照输入。
local shadows = rg:AddSceneShadowPasses(shadow_passes, shadow_draws)
for _, texture in ipairs(shadows) do
    table.insert(reads, { texture, "shader_sampled" })
end
```

Shadow Pass 声明模型矩阵读和深度数组写。Forward 的 `Main Lit pass`、Deferred 的 `Deferred Lighting`、
编辑器的 Scene 和 Game Lit 各自声明两张图的采样读。G-Buffer Pass 不读阴影。两个编辑器视图共用同一次点光深度绘制。

**帧录制。** 在 `UploadSceneData` 前确定槽表和矩阵。图的回调在执行时读本帧活动槽和投影列表，
不捕获构图时的灯数。每个活动槽逐面调用 `BeginRendering` 和 `EndRendering`，附件范围为
`{layer, 1, 0, 1}`，清深度 1 并保存。空面也要清除，上一帧的遮挡物可能已经移走。
无活动灯时不筛选或绘制。四灯同时活动时，一个图 Pass 内有 24 个单层渲染区间，灯的增删不重建图。

建议在 [PBR](../builtin_assets/material_libraries/PBRLibrary.asset) 和 [Blinn-Phong](../builtin_assets/material_libraries/BlinnPhongLibrary.asset)
库中新增 `PointShadowmap` 标签，和 `Shadowmap` 指向同一个扩展后的[深度模板](../builtin_assets/material_templates/ShadowMapTemplate.asset)。
顶点程序先按索引区间选矩阵，再乘 [get_model_matrix()](../builtin_assets/shaders/include/engine/object.glsl)。
仅有旧 `Shadowmap` 标签的自定义材质不参加点光投影，避免把 4 到 27 传给只能索引四级 CSM 的旧程序。
自定义材质可显式声明新标签。

**场景资源绑定。** 建议由 Pass 的采样声明选择场景描述符，避免新旧图切换时读取上一帧的纹理。
[Luau PassRuntime](../engine/Framework/Script/Render/RenderGraphFacade.cpp#L551-L585) 已保存声明。
构图时用返回句柄与 `image_access` 的采样读位生成读取标记，录制时传给该 Pass 的 `CommandBuffer`。
[物体绘制](../engine/Render/Pipeline/CommandBuffer.cpp#L217-L222) 和[全屏绘制](../engine/Framework/Script/Render/RenderGraphFacade.cpp#L843-L853)
统一用这个标记取得场景 set。编辑器的两个 Lit 回调同样传入标记。不要靠 Pass 名或全局“最近一次构图”决定绑定。

| 情况 | 点光深度写入 | 光照读取 |
| --- | --- | --- |
| 正常且有活动槽 | 每个活动槽每帧清六面并绘制 | 真实点光数组，只有持有槽的灯采样 |
| 无活动槽 | 跳过 | 无影参数，绑定全亮回退图 |
| 跳过 ShadowDraws | 清活动面，不提交几何 | 采到全亮，直接光保留 |
| 跳过 ShadowPasses、旧图或未声明采样 | 不安排点光写入或不消费其结果 | 绑定全亮回退图，禁止读取历史图 |
| 写任一阴影附件 | 只读场景矩阵和模型矩阵 | 扩展 [ShadowPassScope](../engine/Render/RenderSystem/SceneDataManager.cpp#L622-L641)，两种阴影采样位均用回退图 |

点光回退图建议用全层清为 1 的小型 24 层深度数组，方向光保持原回退图。按每个在途帧准备所需描述符变体，
保证旧 CSM-only 调用仍能使用方向光。即使 UBO 中某个灯分到了第 4 槽，旧图的回退采样也有合法层号。
禁止录制中修改已提交的描述符或改写本帧 UBO。

**接收端。** 把附加灯的方向、有效范围、衰减和阴影可见度集中到一个着色器函数
`sampleAdditionalLight(i, worldPosition, geometricNormal, out L, out radiance)`。返回 false 时跳过本灯。
对方向光沿用旧计算。对点光源统一输出从接收点指向灯的世界空间单位向量，PBR 转到视空间，Blinn-Phong 取相反方向。
修正 [Blinn-Phong 现有的 w = 1 位置差变换](../builtin_assets/shaders/include/engine/blinn_lighting.glsl#L28-L35)，
避免把相机平移叠加到方向上。取光只改变当前灯的漫反射和镜面反射，其他灯、环境光和自发光保持独立。

在 [shadow.glsl](../builtin_assets/shaders/include/engine/shadow.glsl) 中实现 `pointVisibility`。

1. 无槽返回 1。令 `D = P - B`，以 `m = max(abs(D.x), abs(D.y), abs(D.z))` 得到主轴深度。
   当 `m <= near` 时返回 1。按约一个纹素沿几何法线偏移 P，世界单位长度取 `2m / (N - 2g)`。
2. 用偏移后的位置差重新选面，将偏移后的位置乘对应的 VP。检查 `clip.w` 与深度范围，越界返回 1。
   UV 取 `clip.xy / clip.w` 经 `point_uv_scale_bias` 变换的结果。
3. **比较值取 `clip.z / clip.w`**，与光栅化写入的透视深度一致。欧氏距离只用于范围和衰减。
   首版使用一次线性比较采样，沿用 Less 比较。先测接缝、阴影痤疮和悬浮，再决定是否需要更多 PCF 采样。

## 剔除方案（后续研究）

**建议本轮就做 CPU 能可靠判断的部分。** 渲染侧已经能筛选投影项，缺少的是每个子网格的空间范围和从范围到可见面的判断。
四盏灯最多检查 24 个固定方向，先线性遍历即可，不要求先建设场景树、相机可见性系统或 GPU 间接绘制。

| 已有能力 | 可以直接用的部分 | 缺口 |
| --- | --- | --- |
| [RendererManager](../engine/Render/RenderSystem/RendererManager.cpp#L122-L172) | 按存活状态、层、投影标记过滤，准备资源并取得模型矩阵和索引 | 没有物体包围盒和视锥测试。光栅器的正背面剔除发生在提交之后，省不掉这些绘制命令。 |
| [MeshAsset::Submesh](../engine/Render/Asset/Mesh/MeshAsset.h#L25-L62) 与 [StaticMeshResource::Submit](../engine/Render/Resource/StaticMeshResource.cpp#L36-L84) | 上传时可读取位置流，每个子网格都有共享的运行时数据 | 上传后源资产引用会释放，应在上传前算出局部包围盒。 |
| [物理宽相检测](../engine/Physics/shader/collision/SpatialHashBroadDetector/compute_aabbs.comp) | 已在 GPU 上计算碰撞形状的世界包围盒 | 碰撞形状和渲染子网格没有一一对应关系，碰撞盒可能小于可见几何。 |
| [RendererComponent::PreRenderUpdate](../engine/Framework/Component/RenderComponent/RendererComponent.cpp#L38-L78) | `model_mat_index < 0` 时 CPU 拥有完整的世界矩阵 | 索引非负时 CPU 只有相对刚体质心的局部变换，当帧世界矩阵在 [GPU 物理计算](../engine/Framework/MainClass.cpp#L376-L393)后才可供着色器组合。 |

### 第一步，记录一次局部包围盒

在 [PerSubmeshData](../engine/Render/Resource/StaticMeshResource.h#L23-L43) 增加可选的局部轴对齐包围盒（AABB），
存中心和半长。每次准备或重建网格资源时扫描一次位置流，所有实例共享，不改 MeshAsset 存档格式。
首版识别 `SFloat32x3`，按 `positions.buffer_offset`、`buffer_size` 和 `vertex_count` 检查范围，
以每顶点 12 字节读取，避免假定字节流满足向量对齐。空数据、格式未知或出现非有限数时返回未知范围。

可给 [IVertexBasedRenderer](../engine/Render/Pipeline/Renderer/IVertexBasedRenderer.h) 增加默认返回空值的
`GetLocalBounds()`，由 [StaticHomogeneousMesh](../engine/Render/Pipeline/Renderer/StaticHomogeneousMesh.cpp) 查询自己的子网格。
用于阴影的自定义顶点位移需要提供能覆盖位移的范围，否则保留绘制。这里持久保存的是网格几何属性，不保存上一帧的可见性或阴影内容。

### 第二步，每帧一次分组

建议让 `RendererManager::BuildPointShadowDrawLists(active_lights)` 返回按层索引的 `RendererList` 集合，
内部复用 `FilterAndSortRenderers({Yes})`，不在 Luau 或两条光照管线里实现剔除。零活动灯直接返回。
算法先对当前候选子网格计算一次世界盒，再对每盏有效灯做两级判断。

```text
对每个可投影子网格
    缺少可信范围，或 model_mat_index >= 0
        加入所有活动灯的六个面，继续下一个子网格
    将局部盒变换为世界盒
    对每盏活动灯
        世界盒与灯的影响球分离 → 跳过该灯
        计算世界盒与六个面视锥相交的 6 位掩码
        对每个置位的 face，把句柄加入 lists[slot * 6 + face]
```

- **世界盒。** 令仿射模型矩阵的线性部分为 A，平移为 t。世界中心 `C = A × c + t`，世界半长
  `E = abs(A) × e`，其中绝对值逐元素计算。这样可以覆盖旋转、负缩放、非均匀缩放和剪切。
- **灯球粗测。** 令 `v = max(abs(C - lightPosition) - E, 0)`，按分量计算。
  若 `dot(v,v) > (R + margin)²`，整盏灯的六面都可跳过。建议先留 `margin = 8R / (N - 2g)`
  供法线偏移和边缘过滤使用。边界相切按可见处理。用盒中心到灯的距离直接比较会错剔大型墙面。
- **逐面细测。** 六面的平面随 VP 一起生成，每盏灯每帧算一次。取实际带边界的 VP 的行
  `r0..r3`，在深度 0 到 1 时取 `r3 ± r0`、`r3 ± r1`、`r2`、`r3 - r2`，归一化成朝内平面
  `(n,b)`。对任一平面若 `dot(n,C) + b + dot(abs(n),E) < -epsilon` 才排除该面。
  其余情况保留。未能取得有效世界盒或平面时保守放行。

例如灯在原点，半径为 10，盒半长均为 0.1。下表说明一次绘制可能属于多个面。
光照像素可以按主轴只采一个面，绘制投影物却必须覆盖所有相交的面。

| 子网格中心 | 应提交到的面 | 每灯绘制数 |
| --- | --- | ---: |
| (5, 0, 0) | +X | 1 |
| (4, 4, 0) | +X、+Y | 2 |
| (3, 3, 3) | +X、+Y、+Z | 3 |
| (15, 0, 0) | 无 | 0 |
| (0, 0, 0)，盒子包住灯 | 全部 | 6 |
| GPU 驱动，CPU 无可靠范围 | 保守提交全部 | 6 |

### 剔除能省下什么

图中只增加一个点光源阴影 Pass。若有 M 个可投影子网格、K 盏活动灯，基线最多提交
`6 × K × M` 次绘制。分组后实际候选数等于所有掩码中置位数之和。四盏灯下每个 GPU 驱动的未知范围物体仍可能提交 24 次。
即使某面没有物体，仍需清深度。**受益多少取决于场景中 CPU 变换物体的比例和灯球重叠程度。**
全部候选都未知时直接复用原列表，避免复制 24 份相同的句柄。运行时切换网格的投影标记还需把变化同步给
`RendererManager`，现有 [StaticMeshComponent](../engine/Framework/Component/RenderComponent/StaticMeshComponent.cpp#L6-L19) 只在注册时传入该标记。

首版不依赖相机可见列表，屏幕外的墙也能给屏幕内的物体投影。编辑器有两个视图，更不能只按主相机筛选投影物。
本轮也不做按屏幕分块的光源列表，Forward 和 Deferred 均在片元内对最多 16 条附加灯做范围早退。
这是接收端节省计算的手段，和减少投影物提交次数是两个独立优化。

对于 GPU 刚体，避免把质心局部偏移当成世界变换，也不阻塞回读 GPU。要真正减少这类物体的绘制，
需在最新模型矩阵生成后做 GPU 可见性判断并消费结果。当前 [CommandEncoder](../engine/Rhi/Command/CommandEncoder.h#L202-L236)
和 [DrawMesh](../engine/Render/Pipeline/CommandBuffer.cpp#L298-L315) 走直接绘制，间接绘制还要打通命令、缓冲依赖和两端实现。
先测 GPU 刚体的实际占比，再决定是否另开这项工作。

## 验证与实施步骤

**本次设计验证。** 对临时副本加入四槽索引、24 个矩阵、点光衰减和单次比较采样，用本机 Release
`shader_baker`、Tint、`spirv-val` 检查阴影顶点程序及两条管线的四个光照片元程序。
五个程序均通过 SPIR-V 校验和 WGSL 转换。场景块反射大小 2672 B，新增偏移 864、1120、2656，
四个片元程序均生成点光深度比较采样。另以独立数学模型对 10000 个随机仿射变换盒子做抽样，
在球内且落入视锥的 20512 个样点与面组合中未发现误剔。抽样只检验公式，不代表实际引擎已有剔除功能。
以上是设计阶段的独立实验。实际运行时验证见 [OpenSpec 验收记录](../openspec/changes/archive/2027-01-02-add-point-light-shadows/verification.md)。

| 阶段 | 要交付的行为 | 验收重点 |
| --- | --- | --- |
| 1. 直接光 | 组件、编辑器、收灯、共享衰减 | 旧档缺字段与新档往返，零距离、边界与非法半径，移动相机不改变未遮挡漫反射。打开投影不能让灯消失。 |
| 2. 六面深度 | 一次分配四槽，先验证单灯和面朝向，再覆盖四灯 | 检查最末层 23 与推送索引 27、无方向光、方向光并存、0/1/4/5 盏灯、16/17 条附加灯、移除换槽、空面重清和调试开关。图和纹理身份保持稳定。 |
| 3. 双管线 | 两个脚本、编辑器两视图与材质模板接入 | 更新 [Forward 图结构断言](../test/engine/headless/forward_pipeline_test.cpp#L92-L100)。用[离屏测试](../test/engine/headless/script_pipeline_test.cpp#L615-L685)在 Vulkan、WebGPU 分别覆盖 PBR、Blinn-Phong，验证六面、接缝、灯光移动、旧图与新图切换。 |
| 后续研究：轻量剔除 | 网格范围、球与面筛选、GPU 保守回退 | 同一帧数据开启和禁用剔除对照，覆盖大墙、跨面、负缩放、相机外遮挡物、刚体子物体和无范围网格。记录候选数、每灯每面提交数、未知范围数、CPU 分组耗时及 GPU 阴影和光照耗时。 |

视觉验收先用独立断言验证每盏灯。放置不同颜色的四盏灯，只遮挡其中一盏，确认其直接光变暗，
其他灯及自发光保持不变。第五盏灯应有衰减但无阴影，关闭某一盏的投影后可接替。再沿用现有离屏测试
“至少 99% 表面像素各通道相差不超过 6/255”的管线对照标准，面缝区域单独检查，避免两条管线同时出错仍通过。
