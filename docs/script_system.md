# ScriptSystem 架构与 Luau 脚本开发

本页描述当前串行实现。游戏脚本从 [FloatingMotion.luau](../projects/test_project/assets/scripts/FloatingMotion.luau) 开始读。渲染脚本另见 [RenderGraph 接口](render_pipeline_scripts.md)。

## 先看一次完整调用

把 `FloatingMotion.asset` 挂在两个对象上。场景保存两份 `ScriptComponent`，每份持有相同的资源 GUID，各自保存修改过的属性。场景激活时，Framework 解析资产，游戏 VM 执行一次 `FloatingMotion.luau` 得到模块表。组件各自得到独立的 `self`，共享函数和模块局部变量。把 `phase` 写在 `self` 上，两个对象可以各自运动。把它写成模块顶层的 `local`，两个对象就会共用进度。

`Scene` 处理 Init 时调用 `OnStart`。处理 Tick 时调用 `OnUpdate`。表达式 `self.gameObject.transform.position` 先通过场景句柄找到对象，再借用它的 Transform，最后从原有 C++ getter 复制一个向量。给 `position` 赋值会调用原有 setter。销毁对象后，即便脚本还保留 Transform 代理，也不能继续访问已释放的对象。

## 模块、目录和依赖

```text
编辑器、应用、测试
  └─ EngineFramework
       ├─ ScriptSystem ── Game / Pipeline / Inspection
       │                    └─ 每个环境拥有一个 ScriptVM
       ├─ ScriptAsset、ScriptComponent、RenderGraphFacade
       ├─ EngineAssetCore、EngineRender、EnginePhysics 等
       └─ EngineScript
            ├─ EngineCore、AnnoRefl
            └─ Luau.VM、Luau.Compiler、Luau.Common（私有）
```

| 修改内容 | 入口 | 归属 |
| --- | --- | --- |
| 编译、模块执行、循环依赖、沙箱 | [ScriptVM](../engine/Script/ScriptVM.cpp) | EngineScript |
| 动态值、引用、回调栈和属性访问器 | [Value](../engine/Script/Value)、[Binding](../engine/Script/Binding)、[Private](../engine/Script/Private) | EngineScript |
| 会话和环境 | [ScriptSystem](../engine/Framework/Script/ScriptSystem.cpp)、[ScriptEnvironment](../engine/Framework/Script/ScriptEnvironment.cpp) | Framework |
| 导入、模块路径解析、源文件与 GUID | [Asset](../engine/Framework/Script/Asset) | Framework |
| 实例、属性声明、序列化覆盖 | [Component](../engine/Framework/Script/Component) | Framework |
| 引擎服务、对象和组件句柄转换 | [EngineAPI](../engine/Framework/Script/Binding/EngineAPI.cpp)、[ScriptBridge](../engine/Framework/Script/ScriptBridge.cpp) | Framework |
| 临时图构建器和绘制命令 | [Render](../engine/Framework/Script/Render) | Framework |
| 内置模块与声明 | [Luau](../engine/Framework/Script/Luau) | Framework |
| 属性编辑 | [ScriptComponentInspector](../app/editor/Editor/engine_impl/Inspector/ScriptComponentInspector.cpp) | Editor |

EngineScript 是引擎内部可单独测试的运行时。它只接收模块标识、源码、回调和宿主绑定，无需场景或资源数据库。原生构建沿用现有库，浏览器构建按项目规则静态链接。脚本资产、组件和属性包都由 `meta_framework` 注册，不再生成 `meta_script`。

## 所有权和缓存

| 数据 | 标识和生命周期 | 失效条件 |
| --- | --- | --- |
| `ScriptAsset` | 同名 `.asset` 元数据和 `.luau` 源码，GUID 是持久身份 | 删除元数据会失去原身份。原路径重新导入保留 GUID |
| `ScriptBytecodeCache` | 同一 ScriptSystem 内按完整源码复用，编译器和选项在进程内固定 | 随宿主销毁，不存入资源 |
| `ScriptModule` | 每个 VM 按模块 ID 缓存一次成功执行的非 nil 结果 | VM 结束。失败和循环加载不留下半成品 |
| `ScriptInstance` | 每组件每次运行一个表，读取回退到模块和 ScriptBehaviour | 停止、删除组件或场景清理 |
| `ScriptPropertyBag` | 每组件按名字保存场景覆盖 | 编辑重置后删除该项 |
| `ScriptValue` | 跨 C++ 调用时传递值或带 VM 归属的引用 | 表、函数、userdata 只在原 VM 有效 |

`require("engine://Script")` 提供行为类型与公开接口工具，`engine://Types` 提供类型别名。`res://`、`builtin://`、`./` 和 `../` 经宿主解析到脚本资产。资产路径用于查找和报错，GUID 用于缓存。因此同一个文件的相对与绝对导入共享结果。普通模块可以返回数字或函数，组件和管线入口要求表。不要在模块顶层访问世界、读输入或驱动生命周期。编辑器检查声明时也会执行模块顶层，且没有游戏服务。

引用的副本共享一个注册表槽位。最后一个副本析构时释放槽位，VM 先销毁则引用失效。`ScriptCallContext` 是借用的调用帧，禁止捕获临时帧指针。跨帧保留函数应使用 `ScriptFunction` 和稳定的 VM 所有者。管线图可以长期保存执行函数，`rg` 仅在 BuildGraph 内有效，`cmd` 仅在本次 pass 回调内有效。游戏停止不会关闭管线 VM。

## 会话与事件

1. 普通游戏默认处于运行会话。编辑器切入编辑态后按需创建 Inspection 环境，读取属性不会创建游戏实例或执行生命周期。
2. Awake 登记组件句柄并准备实例。BeginPlay 为已登记的各场景组件重新准备。场景仍负责排入和消费 Init 事件。
3. Ready 实例可以被兄弟脚本找到。OnStart 成功后进入 Running，才允许公开调用。Tick 沿用组件的激活和顺序规则。
4. OnStart 或 OnUpdate 报错只停用该实例。执行过启动尝试的实例在清理时仍调用一次 OnStop，从未启动的实例跳过它。
5. EndPlay 停止各场景实例，再销毁 Game。Scene 移除组件或清空时先执行 OnDestroy，之后才使句柄失效。宿主关闭前先退休渲染图和场景。

## 编写行为

```luau
--!strict
local Script = require("engine://Script")
local Motion = {}
Motion.Properties = {
    speed = Engine.Property.Number(2, {min = 0, max = 20, description = "每秒移动距离"}),
}

type Self = Script.Behaviour<typeof(Motion.Properties)> & { distance: number }

function Motion.OnStart(self: Self)
    self.distance = 0
end

function Motion.OnUpdate(self: Self)
    if Engine.Input.IsKeyDown(Engine.Key.W) then
        local delta = self.speed * Engine.Time.GetDeltaTime()
        self.distance += delta
        local transform = self.gameObject.transform
        transform.position += vector.create(0, 0, delta)
    end
end

Motion.Public = Script.Expose({
    distance = Script.ReadOnly(function(self: Self): number return self.distance end),
    Reset = function(self: Self) self.distance = 0 end,
})

return Motion
```

`Properties` 决定编辑器配置。声明支持 Number、Boolean、String、Vector、Enum、GameObject、Component 和 Asset。引用默认可为空。编辑态只写覆盖，运行态只改当前实例。重置分别删除覆盖或还原启动配置。数值范围同时约束默认值、覆盖值和 Inspector 修改。脚本在运行中直接写自己的字段仍遵循 Luau 语义。资源和场景引用当前在 Inspector 中显示标识，赋值沿用场景数据。

`Public` 决定其他脚本能调用什么。`Script.ReadOnly` 只读，`Script.Property({get = ..., set = ...})` 提供读写。`self:GetScript(Motion)` 按模块对象查找同一 GameObject 上的实例，没有结果返回 nil，重复匹配时报错。多个实例用 `self:GetScripts(Motion)`。每次调用都会重新解析目标并检查运行状态。C++ 通过 `CallPublic(component, "Reset", {})` 明确选择一个实例。公开接口只约束实例访问，模块顶层导出的数据仍由同一 VM 内的调用者共享。

原生组件使用 `self:GetComponent(Engine.CameraComponent)` 或 `GetComponents`。传入当前 VM 安装的类型令牌。`Engine.Log.Info` 与 `self:Log` 用于日志。键盘入口当前提供 W、A、S、D、Space。

## 添加原生 API 与构建

1. 类型显式启用 `Script`。字段用 `REFL_PROPERTY(name)`，现有读写函数用同名 `REFL_GETTER(position)` 和 `REFL_SETTER(position)`。只标 getter 即只读。函数用 `REFL_METHOD`，可用 `NoScript` 排除成员。见 [Transform](../engine/Core/Math/Transform.h) 和 [GameObject](../engine/Framework/Object/GameObject.h)。说明优先采用显式说明，缺省从 Doxygen 提取。
2. AnnoRefl 解析一次，把通用属性信息写入注册代码。项目的 [生成器](../tools/script_codegen/generator.py) 从同一模型输出 `meta_*.script.inc` 和 `meta_*.d.luau`。未映射的类型会使生成失败。新增类型时还要确保宿主编译单元能看到完整类型。
3. [EngineScript.cmake](../cmake/EngineScript.cmake) 按模块顺序汇总片段、声明和内置源码。Framework 编译绑定，生成器不在底层模块中链接 Luau。组件令牌从类型声明提取，其余手写服务改动需同步检查 Luau 声明和运行时实现。
4. 游戏分析加载生成声明、Engine 和 ScriptBehaviour。管线分析单独加载 RenderPipeline。`build/msvc/Luau/manifest.json` 记录工程根目录和环境声明列表。该文件由启用测试工具的本机构建生成，不提交机器路径。

按 [Windows 环境说明](build_instructions/windows_msvc.md) 配置后运行以下检查。

```powershell
cmake --preset msvc
cmake --build --preset msvc-debug
ctest --preset msvc-debug -R "script_|default_pipeline|luau_analyze" --output-on-failure
```

用 `script_benchmark_test` 观察空回调与代理读取成本。只有测量显示事件分派在目标场景中成为持续瓶颈时，才重新评估组件驱动方式。

## 后续并行边界

当前游戏脚本只使用一个 VM，按事件顺序串行执行。未来由逻辑执行组定义共享关系。Default 与同名 Named 组可各自共享公开状态，Isolated 保持独立。即使复用同一个物理 VM，也需按逻辑组隔离模块状态和环境。届时由 ScriptSystem 映射实例和 VM，引擎统一任务规划器调度。引擎 API 权限可在绑定描述处扩展。当前缓存、VM、句柄访问都按串行设计，尚未实现执行组、跨组消息、共享容器、并发资源保护或热重载。
