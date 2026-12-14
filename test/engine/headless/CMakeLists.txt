anro_add_test(system_manager_test FOLDER tests/engine/headless)

# Headless tests that open a device and record through it directly. Those sources name
# Vulkan types today (a Vulkan device fixture, `vk::CommandBuffer` for a one-time
# submission), so they belong to the Vulkan backend and are not registered for another
# one. The portable ones below are registered for every backend.
if (ENGINE_RHI_BACKEND_VULKAN)
    anro_add_test(headless_compute_test FOLDER tests/engine/headless)
    anro_add_test(headless_offscreen_test FOLDER tests/engine/headless)
    anro_add_test(compute_buffer_test FOLDER tests/engine/headless)
    anro_add_test(gpu_sum_by_key_test FOLDER tests/engine/headless)
    anro_add_test(gpu_radix_multiblock_test FOLDER tests/engine/headless)
    anro_add_test(gpu_compact_unique_test FOLDER tests/engine/headless)
    anro_add_test(xpbd_reduce_capacity_test FOLDER tests/engine/headless)
    anro_add_test(model_matrices_ownership_test FOLDER tests/engine/headless)
    anro_add_test(model_matrices_initialization_test FOLDER tests/engine/headless)
    anro_add_test(gpu_buffer_retirement_test FOLDER tests/engine/headless)
    anro_add_test(gpu_resource_identity_test FOLDER tests/engine/headless)
    anro_add_test(rendergraph_transient_buffer_test FOLDER tests/engine/headless)

    # Isolated timing for SumByKey's block reduction.  Built with the suite but
    # disabled in CTest: it reports numbers instead of asserting, and it can be run
    # by hand against a baseline shader.
    anro_add_test(gpu_sum_by_key_bench FOLDER tests/engine/headless)
    set_tests_properties(gpu_sum_by_key_bench PROPERTIES DISABLED TRUE)

    # This test is too slow
    anro_add_test(xpbd_contact_friction_test FOLDER tests/engine/headless)
    set_tests_properties(xpbd_contact_friction_test PROPERTIES DISABLED TRUE)
endif()

# Portable: it names only the seam's types, so it registers for every backend.
anro_add_test(host_write_window_test FOLDER tests/engine/headless)
anro_add_test(readback_state_machine_test FOLDER tests/engine/headless)

# Dispatches the contact accumulate shaders directly and reads their scratch back, so it
# has to create pipelines and record a dispatch, not open a device of its own: it names
# only the seam's types and registers for every backend.
anro_add_test(xpbd_contact_slot_init_test FOLDER tests/engine/headless)

# Drives the physics façade through the RHI seam (command buffer, encoder, fence) and
# runs representative joint topologies for 30 steps, so it registers for every backend.
anro_add_test(xpbd_joint_color_regression_test FOLDER tests/engine/headless)

# Same WebGPU Debug policy as the app tests below: Dawn's debug validation makes each
# blocking wait cost a fraction of a second, which this 30-step run pays 30+ times.
if (ENGINE_RHI_BACKEND_WEBGPU)
    set_tests_properties(xpbd_joint_color_regression_test PROPERTIES DISABLED "$<CONFIG:Debug>")
endif()

anro_add_test(new_rendergraph_test FOLDER tests/engine/headless)

# Uses a hand-opened Vulkan command buffer to drive the physics façade, so it is a Vulkan test.
if (ENGINE_RHI_BACKEND_VULKAN)
    anro_add_test(physics_system_model_matrices_test LINK "Engine;EnginePhysics" EXTRA_LABELS gpu FOLDER tests/engine/headless)
endif()

# Task 8.1: the desktop WebGPU target creates a device and reports its limits. Built only
# for that backend, because on Vulkan the rest of this directory already exercises the seam.
if (ENGINE_RHI_BACKEND_WEBGPU)
    anro_add_test(webgpu_device_test LINK "EngineRhi" FOLDER tests/engine/headless)
    # The recording and submission path: shared compute scopes, batched constant publication and
    # dispatch validation. It reads the backend's own counters, so it links that backend's unit
    # rather than the whole engine.
    anro_add_test(webgpu_submission_path_test LINK "EngineRhi" FOLDER tests/engine/headless)
endif()

# The script runtime is portable: it drives components through the existing tick
# queue and names no backend type.
anro_add_test(script_system_test LINK "EngineScript" FOLDER tests/engine/headless)
anro_add_test(script_runtime_test LINK "Engine" FOLDER tests/engine/headless)
# Script assets: importing, the database round-trip, scene save/load, and require.
anro_add_test(script_asset_test LINK "Engine" FOLDER tests/engine/headless)
# Reports per-frame script drive cost and proxy-crossing cost; asserts nothing.
anro_add_test(script_benchmark_test LINK "Engine" FOLDER tests/engine/headless)
# The VM call boundary: a script catching its own error, and an escaping error
# being contained per instance (the host-side half of the browser smoke).
anro_add_test(script_pcall_test LINK "Engine" FOLDER tests/engine/headless)
# A pipeline script builds a frame graph; a C++ twin builds the same one. The test
# also covers atomic installation and pass-error containment.
anro_add_test(script_pipeline_test LINK "Engine" FOLDER tests/engine/headless)
# The engine's default frame pipeline is a builtin script asset: it registers in the
# builtin mount, loads, builds the shipped pass structure, and answers the host options
# it is given. Vulkan-only because it builds the render stack's graph.
if (ENGINE_RHI_BACKEND_VULKAN)
    anro_add_test(default_pipeline_test LINK "Engine" FOLDER tests/engine/headless)
endif()
# The shipped pipeline scripts are type-checked against the engine and facade
# declarations on every native test run, so a script that stops matching the
# registry (or the facade) fails the suite instead of the frame loop. The default
# pipeline's source is its asset's sidecar, named after the asset and the extra-data
# slot it occupies.
if (NOT EMSCRIPTEN AND TARGET luau_analyze)
    add_test(
        NAME luau_analyze_pipeline_scripts
        COMMAND $<TARGET_FILE:luau_analyze> --mode=strict
            "${ENGINE_SOURCE_DIR}/Core/__generated__/meta_core/meta_core.d.luau"
            "${ENGINE_SOURCE_DIR}/Rhi/__generated__/meta_rhi/meta_rhi.d.luau"
            "${ENGINE_SOURCE_DIR}/Asset/__generated__/meta_asset_core/meta_asset_core.d.luau"
            "${ENGINE_SOURCE_DIR}/Physics/__generated__/meta_physics/meta_physics.d.luau"
            "${ENGINE_SOURCE_DIR}/Render/__generated__/meta_render/meta_render.d.luau"
            "${ENGINE_SOURCE_DIR}/Script/__generated__/meta_script/meta_script.d.luau"
            "${ENGINE_SOURCE_DIR}/Framework/__generated__/meta_framework/meta_framework.d.luau"
            "${ENGINE_SOURCE_DIR}/Script/luau/ScriptBehaviour.d.luau"
            "${ENGINE_SOURCE_DIR}/Script/luau/Engine.d.luau"
            "${ENGINE_SOURCE_DIR}/Script/luau/RenderPipeline.d.luau"
            "${CMAKE_SOURCE_DIR}/builtin_assets/pipeline/default_pipeline.0.luau"
    )
    set_tests_properties(luau_analyze_pipeline_scripts PROPERTIES FOLDER tests/engine/headless)
endif()
