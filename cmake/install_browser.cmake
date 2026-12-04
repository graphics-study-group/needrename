include_guard(GLOBAL)

# Browser bundle: one flat directory of pages plus the serve helper.
#
# A browser build is a distribution of runnable pages, not an SDK prefix: the
# artifact of a page target is an `.html` that loads its `.js`, `.wasm` and, when
# it preloads assets, `.data` siblings. Those siblings are emitted by the toolchain
# beside the target file rather than as installable targets, so the page set is
# discovered at install time from the build's output directory.
#
# The bundle is self-contained and relocatable: `serve.cmd` / `serve.sh` resolve
# `serve.py` relative to their own location, and every asset a page reads travels
# inside its `.data` file.

install(CODE "
    set(_web_dir \"${ENGINE_RUNTIME_DIR}\")
    file(GLOB _web_pages \"\${_web_dir}/*.html\")
    if (NOT _web_pages)
        message(FATAL_ERROR
            \"No browser pages found in '\${_web_dir}'. Build them before installing: \"
            \"cmake --build --preset emscripten\")
    endif()
    foreach(_web_page IN LISTS _web_pages)
        get_filename_component(_web_stem \"\${_web_page}\" NAME_WE)
        set(_web_artifacts \"\${_web_page}\")
        foreach(_web_ext IN ITEMS js wasm data)
            set(_web_artifact \"\${_web_dir}/\${_web_stem}.\${_web_ext}\")
            if (EXISTS \"\${_web_artifact}\")
                list(APPEND _web_artifacts \"\${_web_artifact}\")
            endif()
        endforeach()
        message(STATUS \"Installing \${_web_stem}\")
        file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}\" TYPE FILE FILES \${_web_artifacts})
    endforeach()
" COMPONENT runtime)

install(PROGRAMS "${CMAKE_SOURCE_DIR}/tools/web/serve.py" DESTINATION . COMPONENT runtime)
install(FILES "${CMAKE_SOURCE_DIR}/tools/web/serve.cmd" DESTINATION . COMPONENT runtime)
install(PROGRAMS "${CMAKE_SOURCE_DIR}/tools/web/serve.sh" DESTINATION . COMPONENT runtime)
install(FILES "${CMAKE_SOURCE_DIR}/tools/web/README.txt" DESTINATION . COMPONENT runtime)
