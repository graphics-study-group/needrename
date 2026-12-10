# The engine's Luau analyzer: type-checks scripts against the engine's declarations.
#
# Native only. A browser build ships baked pages and runs no analysis, so this tool
# has no meaning there; the vendored Luau libraries it links are still built for
# every platform because the runtime VM needs them.

# Luau's filesystem require resolution lives in its CLI sources rather than in a
# library (upstream only ever needs it from that one executable), so the analyzer
# compiles those two files itself. Keeping the vendored tree unpatched matters more
# than the two extra compilations.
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

# Luau.CLI.lib supplies the filesystem helpers and the CLI include directory (where
# the require resolver's headers live); Luau.Analysis is the type checker itself.
target_link_libraries(luau_analyze PRIVATE Luau.Analysis Luau.CLI.lib Luau.Require)
