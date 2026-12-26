# The analyzer uses the Luau CLI filesystem resolver.
set(LUAU_REQUIRE_SOURCES
    "${THIRD_PARTY_DIR}/luau/CLI/src/AnalyzeRequirer.cpp"
    "${THIRD_PARTY_DIR}/luau/CLI/src/VfsNavigator.cpp"
)
set_source_files_properties(${LUAU_REQUIRE_SOURCES} PROPERTIES
    COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/W0>;$<$<CXX_COMPILER_ID:GNU,Clang>:-w>"
)

add_executable(luau_analyze main.cpp ${LUAU_REQUIRE_SOURCES})
set_target_properties(luau_analyze PROPERTIES OUTPUT_NAME luau-analyze)
set_target_properties(luau_analyze PROPERTIES FOLDER tools)

target_link_libraries(luau_analyze PRIVATE EngineDepJson Luau.Analysis Luau.CLI.lib Luau.Require)
