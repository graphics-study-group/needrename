anro_add_test(physics_app_physics_only_test LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
anro_add_test(physics_app_offscreen_test LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
# The background test creates exactly one app per process (MainClass is a
# process singleton), so the second scenario reuses the same executable with the
# configured color as arguments instead of a second executable.
anro_add_test(physics_app_background_test LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
add_test(
    NAME physics_app_background_configured_test
    COMMAND
        "${ENGINE_PRODUCT_DIR}/bin/physics_app_background_test${CMAKE_EXECUTABLE_SUFFIX}" 0.25 0.5 0.75
)
set_tests_properties(physics_app_background_configured_test PROPERTIES
    LABELS "headless"
    ENVIRONMENT "NEEDRENAME_DATA_ROOT="
)
anro_add_test(physics_app_windowed_test WINDOWED FRAMES 120 TIMEOUT 300 LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
add_test(NAME physics_app_deferred_offscreen COMMAND physics_app_offscreen_test --deferred)
add_test(NAME physics_app_deferred_windowed COMMAND physics_app_windowed_test 12 --deferred)
set_tests_properties(physics_app_deferred_offscreen PROPERTIES LABELS headless ENVIRONMENT "NEEDRENAME_DATA_ROOT=")
set_tests_properties(physics_app_deferred_windowed PROPERTIES LABELS windowed TIMEOUT 300 ENVIRONMENT "NEEDRENAME_DATA_ROOT=")
anro_add_test(physics_app_actuator_unit_test LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
anro_add_test(physics_app_joint_torque_test LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
anro_add_test(physics_app_reset_test LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
anro_add_test(physics_app_friction_test LINK "Engine;PhysicsApp" FOLDER tests/app/physics)
# 800 steps of a 12-joint robot: enough for the >= 600-frame standing check with
# its 60-frame settle window. 2000-step longer runs stay available through the
# interactive mode (run the executable without a frame count).
anro_add_test(physics_app_actuator_stand_test FRAMES 800 TIMEOUT 300 LINK "Engine;PhysicsApp" FOLDER tests/app/physics)

# Long-run stability probe for the XPBD GPU solver: the 6-layer brick pyramid must
# survive a 60-step headless run without any body's velocity jumping by orders of
# magnitude.  It is the guard the radix sort's stability contract exists for — the
# pre-change (unstable) sort blows the scene up within a few steps.
anro_add_test(physics_app_stability_test ARGS 60 6 3.0 TIMEOUT 300
    LINK "Engine;PhysicsApp" FOLDER tests/app/physics)

# The WebGPU backend pays Dawn's debug validation on every blocking wait (~0.2 s
# each on the current Dawn build), which multiplies every multi-step app test
# into minutes of wall time in Debug while the same runs pass at native speed in
# Release. Vulkan keeps its full Debug coverage; on WebGPU the heavy runs
# register for Release only, and Debug coverage stays with the short xpbd_* and
# physics_registration/joint_coloring/spirv_loader tests.
if (ENGINE_RHI_BACKEND_WEBGPU)
    set_tests_properties(
        physics_app_physics_only_test
        physics_app_offscreen_test
        physics_app_deferred_offscreen
        physics_app_deferred_windowed
        physics_app_background_test
        physics_app_background_configured_test
        physics_app_windowed_test
        physics_app_actuator_unit_test
        physics_app_joint_torque_test
        physics_app_reset_test
        physics_app_friction_test
        physics_app_actuator_stand_test
        physics_app_stability_test
        PROPERTIES DISABLED "$<CONFIG:Debug>"
    )
endif()
