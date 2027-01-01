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

anro_add_test(script_system_test LINK "EngineScript" FOLDER tests/engine/headless)
anro_add_test(script_runtime_test LINK "Engine" FOLDER tests/engine/headless)
anro_add_test(script_asset_test LINK "Engine" FOLDER tests/engine/headless)
anro_add_test(script_benchmark_test LINK "Engine" FOLDER tests/engine/headless)
anro_add_test(script_pcall_test LINK "Engine" FOLDER tests/engine/headless)
anro_add_test(script_pipeline_test LINK "Engine" FOLDER tests/engine/headless)
if (ENGINE_RHI_BACKEND_VULKAN)
    anro_add_test(forward_pipeline_test LINK "Engine" FOLDER tests/engine/headless)
endif()
if (NOT EMSCRIPTEN AND TARGET luau_analyze)
    include("${CMAKE_SOURCE_DIR}/cmake/EngineScript.cmake")
    set(script_manifest "${CMAKE_BINARY_DIR}/Luau/manifest.json")
    engine_script_manifest("${CMAKE_SOURCE_DIR}/projects/test_project/assets" "${script_manifest}")
    add_test(NAME luau_analyze_pipeline_scripts
        COMMAND luau_analyze --mode=strict "--manifest=${script_manifest}" --environment=Pipeline
            "${CMAKE_SOURCE_DIR}/builtin_assets/pipeline/forward_pipeline.luau"
            "${CMAKE_SOURCE_DIR}/builtin_assets/pipeline/deferred_pipeline.luau")
    add_test(NAME luau_analyze_game_scripts
        COMMAND luau_analyze --mode=strict "--manifest=${script_manifest}" --environment=Game
            "${ENGINE_SOURCE_DIR}/Framework/Script/Luau/Script.luau"
            "${ENGINE_SOURCE_DIR}/Framework/Script/Luau/Types.luau"
            "${CMAKE_SOURCE_DIR}/projects/test_project/assets/scripts/FloatingMotion.luau")
    add_test(NAME luau_analyze_invalid_api COMMAND "${CMAKE_COMMAND}"
        "-Danalyzer=$<TARGET_FILE:luau_analyze>" "-Dmanifest=${script_manifest}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/luau/check_invalid.cmake")
    set_tests_properties(luau_analyze_pipeline_scripts luau_analyze_game_scripts luau_analyze_invalid_api
        PROPERTIES LABELS headless FOLDER tests/engine/headless)
endif()
