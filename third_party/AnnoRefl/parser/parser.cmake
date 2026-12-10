set(_ANROREFL_PARSER_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

# Verify the user-provided Python interpreter can import the parser requirements.
# The interpreter is discovered through the standard CMake Python3 search (e.g.
# Python3_EXECUTABLE set in CMakeUserPresets.json). No venv is created here.
function(ensure_parser_python)
    if (PARSER_PYTHON_READY)
        return()
    endif()

    find_package(Python3 REQUIRED COMPONENTS Interpreter)

    execute_process(
        COMMAND ${Python3_EXECUTABLE} -c "import clang, mako"
        RESULT_VARIABLE _import_rc
        OUTPUT_QUIET
        ERROR_QUIET
    )
    if (NOT _import_rc EQUAL 0)
        message(FATAL_ERROR
            "Python interpreter '${Python3_EXECUTABLE}' cannot import the reflection parser requirements.\n"
            "Point CMake at an interpreter that has 'clang' and 'mako' installed\n"
            "(e.g. set Python3_EXECUTABLE in CMakeUserPresets.json to your .venv's python).\n"
            "Install the requirements with:\n"
            "  ${Python3_EXECUTABLE} -m pip install -r ${_ANROREFL_PARSER_CMAKE_DIR}/requirements.txt")
    endif()

    set(PARSER_PYTHON_READY TRUE PARENT_SCOPE)
    set(Python3_EXECUTABLE ${Python3_EXECUTABLE} PARENT_SCOPE)
endfunction()

# Compute the libclang parsing arguments (EXTRA_ARGS) and the environment wrapper
# needed to run the reflection parser with the correct libclang. On Windows (MSVC)
# the parser uses the libclang.dll shipped by Visual Studio's "C++ Clang tools for
# Windows" component; on other platforms it relies on pip's bundled libclang but
# pins the builtin-header resource dir to the compiler.
function(_anrorefl_find_vs_libclang out_dir)
    # Locate <vs-root>/VC/Tools/Llvm/x64/bin where the VS-bundled libclang.dll lives.
    # Preference order: CMAKE_GENERATOR_INSTANCE (VS generator), then derive the VC
    # root by ascending from cl.exe's directory (VC/Tools/MSVC/<ver>/bin/Hostx64/x64).
    set(_vs_vc_dirs)
    # A generator that has no instance (Ninja) defines the variable as empty,
    # which is not the same as naming an installation.
    if(CMAKE_GENERATOR_INSTANCE)
        list(APPEND _vs_vc_dirs "${CMAKE_GENERATOR_INSTANCE}/VC")
    endif()
    if(CMAKE_CXX_COMPILER AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        get_filename_component(_cl_dir "${CMAKE_CXX_COMPILER}" DIRECTORY) # .../bin/Hostx64/x64
        get_filename_component(_asc "${_cl_dir}" DIRECTORY)               # Hostx64
        get_filename_component(_asc "${_asc}" DIRECTORY)                   # bin
        get_filename_component(_asc "${_asc}" DIRECTORY)                   # <ver>
        get_filename_component(_asc "${_asc}" DIRECTORY)                   # MSVC
        get_filename_component(_asc "${_asc}" DIRECTORY)                   # Tools
        get_filename_component(_asc "${_asc}" DIRECTORY)                   # VC
        list(APPEND _vs_vc_dirs "${_asc}")
    endif()
    if(NOT _vs_vc_dirs)
        # A cross build compiles with something other than cl.exe, so neither the
        # generator instance nor the compiler path names a Visual Studio install.
        # vswhere ships with the installer and does know.
        find_program(_vswhere_exe vswhere
            PATHS "C:/Program Files (x86)/Microsoft Visual Studio/Installer"
                  "C:/Program Files/Microsoft Visual Studio/Installer"
            NO_DEFAULT_PATH
        )
        if(_vswhere_exe)
            execute_process(
                COMMAND "${_vswhere_exe}" -latest -products * -property installationPath
                OUTPUT_VARIABLE _vs_install
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET
            )
            if(_vs_install)
                list(APPEND _vs_vc_dirs "${_vs_install}/VC")
            endif()
        endif()
    endif()

    foreach(_vc IN LISTS _vs_vc_dirs)
        if(EXISTS "${_vc}/Tools/Llvm/x64/bin/libclang.dll")
            set(${out_dir} "${_vc}/Tools/Llvm/x64/bin" PARENT_SCOPE)
            return()
        endif()
    endforeach()
endfunction()

function(anrorefl_libclang_extra_args)
    # The parser runs on the host even when the compiler targets another system,
    # so the host platform decides how it is driven.
    if(CMAKE_HOST_WIN32)
        # --- Windows (MSVC) ---
        # pip's bundled libclang (clang 18.x) is too old to parse current MSVC STL
        # headers, so load the libclang.dll from the VS "C++ Clang tools for Windows"
        # component. The Python bindings (pip `clang`) stay in charge; clang.cindex
        # redirects the DLL it loads via the LIBCLANG_LIBRARY_PATH environment var.
        _anrorefl_find_vs_libclang(_VS_LLVM_BIN_DIR)
        if(NOT _VS_LLVM_BIN_DIR)
            message(FATAL_ERROR
                "The reflection parser needs Visual Studio's bundled libclang.dll.\n"
                "Install the 'C++ Clang tools for Windows' component via the Visual Studio Installer\n"
                "(individual component; provides VC/Tools/Llvm/x64/bin/libclang.dll), then reconfigure.")
        endif()
        set(ENV{LIBCLANG_LIBRARY_PATH} "${_VS_LLVM_BIN_DIR}")

        # Parse in MSVC-compatible mode. clang auto-detects the active Visual Studio
        # installation and Windows SDK when targeting x86_64-pc-windows-msvc, so no
        # explicit -I list is needed and the args stay free of spaces/quotes (they are
        # embedded as a single JSON string in config.json, so quotes would corrupt it).
        # A cross build's compiler is not cl.exe, so CMake never learns the MSVC
        # version the host STL belongs to. The toolset directory next to the
        # libclang we just found names it (14.51.36231 -> 1951).
        set(_anrorefl_msvc_version "${MSVC_VERSION}")
        if(NOT _anrorefl_msvc_version)
            get_filename_component(_anrorefl_vc "${_VS_LLVM_BIN_DIR}/../../../.." ABSOLUTE)
            file(GLOB _anrorefl_toolsets "${_anrorefl_vc}/Tools/MSVC/14.*")
            if(_anrorefl_toolsets)
                list(GET _anrorefl_toolsets -1 _anrorefl_toolset)
                get_filename_component(_anrorefl_toolset_name "${_anrorefl_toolset}" NAME)
                string(REGEX MATCH "^14\\.([0-9]+)" _anrorefl_match "${_anrorefl_toolset_name}")
                if(CMAKE_MATCH_1)
                    math(EXPR _anrorefl_msvc_version "1900 + ${CMAKE_MATCH_1}")
                endif()
            endif()
        endif()
        set(EXTRA_ARGS
            "--target=x86_64-pc-windows-msvc -fms-compatibility -fms-extensions -fmsc-version=${_anrorefl_msvc_version}")
    else()
        # --- Other platforms ---
        # Pin builtin headers to the project toolchain so pip's libclang sees the
        # same C++ standard library headers as the actual compiler. GCC toolchain
        # auto-detection supplies the libstdc++ include paths.
        set(EXTRA_ARGS "")
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir
                        OUTPUT_VARIABLE _RD OUTPUT_STRIP_TRAILING_WHITESPACE
                        ERROR_QUIET RESULT_VARIABLE _RC)
        # A cross build points the parser at the *target* toolchain's builtin
        # headers, which a pip-installed libclang cannot parse (clang 24 intrinsics
        # it has never heard of). Those headers belong to the target, not to the
        # headers being reflected, so the parser keeps its own.
        if(_RC EQUAL 0 AND EXISTS "${_RD}" AND NOT EMSCRIPTEN)
            # The path ends up inside config.json, where a Windows backslash is an
            # invalid JSON escape; libclang accepts forward slashes on every host.
            file(TO_CMAKE_PATH "${_RD}" _RD_JSON)
            set(EXTRA_ARGS "-resource-dir ${_RD_JSON}")
        endif()

        # Define FLT_MAX and FLT_MIN to work around float.h inclusion
        set(EXTRA_ARGS "${EXTRA_ARGS} -DFLT_MAX -DFLT_MIN")

        # The pip `clang` bindings ship no libclang and only find the loader's
        # default search path, which rarely contains LLVM's versioned library.
        # Prefer an explicit override, then discover it (the C API library is
        # `libclang-<version>.so*`; `libclang-cpp` is the C++ API and must not
        # be picked).
        if(NOT DEFINED ENV{LIBCLANG_LIBRARY_FILE})
            file(GLOB _libclang_candidates
                "/usr/lib/llvm-*/lib/libclang.so*"
                "/usr/lib/llvm-*/lib/libclang-[0-9]*.so*"
                "/usr/lib/x86_64-linux-gnu/libclang.so*"
                "/usr/lib/x86_64-linux-gnu/libclang-[0-9]*.so*"
                "/usr/local/lib/libclang.so*")
            list(SORT _libclang_candidates)
            if(_libclang_candidates)
                list(GET _libclang_candidates -1 _libclang_file)
                set(ENV{LIBCLANG_LIBRARY_FILE} "${_libclang_file}")
                message(STATUS "Reflection parser libclang: ${_libclang_file}")
            endif()
        endif()
    endif()
    set(ANROREFL_EXTRA_ARGS ${EXTRA_ARGS} PARENT_SCOPE)

    set(_anrorefl_parser_env_vars)
    if(DEFINED ENV{LIBCLANG_LIBRARY_PATH})
        list(APPEND _anrorefl_parser_env_vars "LIBCLANG_LIBRARY_PATH=$ENV{LIBCLANG_LIBRARY_PATH}")
    endif()
    if(DEFINED ENV{LIBCLANG_LIBRARY_FILE})
        list(APPEND _anrorefl_parser_env_vars "LIBCLANG_LIBRARY_FILE=$ENV{LIBCLANG_LIBRARY_FILE}")
    endif()
    if(_anrorefl_parser_env_vars)
        set(ANROREFL_PARSER_ENV_CMD ${CMAKE_COMMAND} -E env ${_anrorefl_parser_env_vars} PARENT_SCOPE)
    else()
        set(ANROREFL_PARSER_ENV_CMD PARENT_SCOPE)
    endif()
endfunction()


function(generate_cpp_names reflection_search_files)
    set(generated_files "")
    set(config_json "")
    set(index 1)
    foreach(file ${reflection_search_files})
        get_filename_component(filename ${file} NAME)
        set(registrar_impl "${index}_registrar_impl_${filename}.inc")
        set(serialization_impl "${index}_serialization_impl_${filename}.inc")
        get_filename_component(dir_name ${file} DIRECTORY)
        set(wrapper_impl "${dir_name}/__generated__/${filename}.inc")
        list(APPEND generated_files "${registrar_impl}")
        list(APPEND generated_files "${serialization_impl}")
        list(APPEND generated_files "${wrapper_impl}")
        set(config_json "${config_json}
        \{
            \"input_path\": \"${file}\",
            \"output_impl_file\":
            \{
                \"registrar\": \"${registrar_impl}\",
                \"serialization\": \"${serialization_impl}\",
                \"wrapper\": \"${wrapper_impl}\"
            \}
        \},")
        math(EXPR index "${index} + 1")
    endforeach()
    string(LENGTH "${config_json}" str_length)
    math(EXPR new_length "${str_length} - 1") # strip the last comma
    string(SUBSTRING "${config_json}" 0 ${new_length} config_json)

    set(CONFIG_TARGET_FILES ${config_json} PARENT_SCOPE)
endfunction()

function(generate_pkl_file_list)
    # Every parent project's cache contributes its type list, so a module sees the
    # whole set of types its parents registered, not just the first one's.
    set(pkl_file_list "")
    foreach(parent_project ${ARGN})
        get_property(pkl_file TARGET ${parent_project} PROPERTY PKL_CACHE)
        set(pkl_file_list "${pkl_file_list}\"${pkl_file}\",")
    endforeach()
    string(LENGTH "${pkl_file_list}" str_length)
    math(EXPR new_length "${str_length} - 1") # strip the last comma
    string(SUBSTRING "${pkl_file_list}" 0 ${new_length} pkl_file_list)
    set(PARENT_PROJECT_CACHE "${pkl_file_list}" PARENT_SCOPE)
endfunction()

# Same as generate_pkl_file_list, but for explicit type-list files instead of
# build targets. An installed SDK has no target properties to read, so callers
# pass the shipped cache files by path.
function(generate_pkl_file_list_from_paths pkl_paths)
    set(pkl_file_list "")
    foreach(pkl_path ${pkl_paths})
        if (NOT EXISTS "${pkl_path}")
            message(FATAL_ERROR "Reflection type list does not exist: ${pkl_path}")
        endif()
        set(pkl_file_list "${pkl_file_list}\"${pkl_path}\",")
    endforeach()
    if (pkl_file_list)
        string(LENGTH "${pkl_file_list}" str_length)
        math(EXPR new_length "${str_length} - 1") # strip the last comma
        string(SUBSTRING "${pkl_file_list}" 0 ${new_length} pkl_file_list)
    endif()
    set(PARENT_PROJECT_CACHE "${pkl_file_list}" PARENT_SCOPE)
endfunction()

function(add_reflection_parser)
    set(optionArgs)
    set(oneValueArgs target_name generated_code_dir)
    set(multiValueArgs
        reflection_search_files
        reflection_search_include_dirs
        parent_projects
        parent_type_lists
    )

    cmake_parse_arguments(
        PARSER_ARGS
        "${optionArgs}"
        "${oneValueArgs}"
        "${multiValueArgs}"
        ${ARGN}
    )
    set(target_name ${PARSER_ARGS_target_name})
    set(reflection_search_files ${PARSER_ARGS_reflection_search_files})
    set(generated_code_dir ${PARSER_ARGS_generated_code_dir})
    set(reflection_search_include_dirs ${PARSER_ARGS_reflection_search_include_dirs})
    if(NOT PARSER_ARGS_parent_projects)
        set(parent_projects "")
    else()
        set(parent_projects ${PARSER_ARGS_parent_projects})
    endif()
    set(parent_type_lists ${PARSER_ARGS_parent_type_lists})

    # Resolve the libclang parse arguments first (sets LIBCLANG_LIBRARY_PATH on
    # Windows), then verify the Python interpreter can import the requirements.
    anrorefl_libclang_extra_args()
    ensure_parser_python()

    if (REFLECTION_VERBOSE)
        set(REFLECTION_VERBOSE --verbose)
    else()
        set(REFLECTION_VERBOSE)
    endif()

    # translate include directories into -I format
    string(REPLACE ";" " -I" REFLECTION_SEARCH_INCLUDE_DIRS_ARGS "${reflection_search_include_dirs}")
    set(REFLECTION_SEARCH_INCLUDE_DIRS_ARGS "-I${REFLECTION_SEARCH_INCLUDE_DIRS_ARGS}")
    # set up parser args
    # libclang adds `-fsyntax-only` to a parse that already asks for dependency output
    # (-M -MG), and the driver then reports the flag as unused. It is not ours to remove,
    # so mute just that diagnostic instead of printing it for every parsed file.
    set(REFLECTION_PARSER_ARGS "-xc++ -MG -M -ferror-limit=0 -Wno-unused-command-line-argument -std=c++20 ${ANROREFL_EXTRA_ARGS} -o ${CMAKE_BINARY_DIR}/parser_log.txt ${REFLECTION_SEARCH_INCLUDE_DIRS_ARGS}")
    message(DEBUG "Reflection parser args: ${REFLECTION_PARSER_ARGS}")

    # set up the generated filenames of the file to be parsed
    set(CONFIG_GENERATED_CODE_DIR ${generated_code_dir}/${target_name})
    generate_cpp_names("${reflection_search_files}")

    # The module's Luau type declarations: one file per generation target, next to
    # its registration code, so tools pick it up without knowing the layout.
    set(DECLARATION_FILE "${target_name}.d.luau")
    set(DECLARATION_OUTPUT_PATH "${CONFIG_GENERATED_CODE_DIR}/${DECLARATION_FILE}")

    # set up task stamped file, which is used to check if the parser needs to run
    set(TASK_STAMPED_FILE "${CONFIG_GENERATED_CODE_DIR}/task_stamped")

    if (parent_type_lists)
        generate_pkl_file_list_from_paths("${parent_type_lists}")
    elseif (parent_projects)
        generate_pkl_file_list(${parent_projects})
    endif()

    # generate config.json
    configure_file(${_ANROREFL_PARSER_CMAKE_DIR}/template/config.json.template ${CONFIG_GENERATED_CODE_DIR}/config.json)

    file(GLOB_RECURSE template_files ${_ANROREFL_PARSER_CMAKE_DIR}/template/*.template)

    add_custom_command(
        OUTPUT ${TASK_STAMPED_FILE}
        # The module's Luau declarations are generated by the same run and are a
        # build artifact like the registration code, so the build system knows the
        # file belongs to this command (and removes it with the tree's clean).
        BYPRODUCTS ${DECLARATION_OUTPUT_PATH}

        COMMAND ${CMAKE_COMMAND} -E echo " ********** Precompile started ********** "
        COMMAND ${CMAKE_COMMAND} -E echo "[Precompile]: run parser python script"
        COMMAND ${ANROREFL_PARSER_ENV_CMD} ${Python3_EXECUTABLE} ${_ANROREFL_PARSER_CMAKE_DIR}/parser_main.py
                    --config ${CONFIG_GENERATED_CODE_DIR}/config.json
                    ${REFLECTION_VERBOSE}
        COMMAND ${CMAKE_COMMAND} -E touch ${TASK_STAMPED_FILE}
        COMMAND ${CMAKE_COMMAND} -E echo " ********** Precompile finished ********** "

        WORKING_DIRECTORY ${_ANROREFL_PARSER_CMAKE_DIR}
        # The config carries the parse arguments and the parent type lists, so a
        # change to either (a new parent project, a toolchain flag) has to re-run the
        # parser, not just a header or template edit.
        DEPENDS ${reflection_search_files} ${template_files} ${CONFIG_GENERATED_CODE_DIR}/config.json
        COMMENT "Files need reflection have changed, re-run reflection parser"
    )

    add_custom_target(${target_name}_generation ALL
        DEPENDS ${TASK_STAMPED_FILE}
        DEPENDS ${parent_projects} # ensure parent projects are built before this target
    )

    # Clean main meta output and all per-header wrapper output folders.
    set(clean_generated_paths ${CONFIG_GENERATED_CODE_DIR})
    foreach(file ${reflection_search_files})
        get_filename_component(file_dir ${file} DIRECTORY)
        get_filename_component(file_dir ${file_dir} ABSOLUTE)
        list(APPEND clean_generated_paths ${file_dir}/__generated__)
    endforeach()
    list(REMOVE_DUPLICATES clean_generated_paths)

    set_property(
        TARGET ${target_name}_generation
        APPEND
        PROPERTY ADDITIONAL_CLEAN_FILES ${clean_generated_paths}
    )
    set_property(
        TARGET ${target_name}_generation
        PROPERTY PKL_CACHE ${generated_code_dir}/${target_name}/reflection_data.pkl
    )
    set_target_properties(${target_name}_generation PROPERTIES FOLDER parser_generated)

    add_library(${target_name} INTERFACE)
    target_include_directories(${target_name} INTERFACE ${generated_code_dir})
    # In-tree the generated code links the vendored `json` target; an installed
    # SDK overrides this with the exported `needrename::json` target.
    if (NOT DEFINED ANROREFL_REFLECTION_LINK_TARGETS)
        set(ANROREFL_REFLECTION_LINK_TARGETS json)
    endif()
    target_link_libraries(${target_name} INTERFACE ${ANROREFL_REFLECTION_LINK_TARGETS})
    add_dependencies(${target_name} ${target_name}_generation)
endfunction()

# Get all the include directories from the engine and its dependencies.
# Export-aware interfaces wrap paths in $<BUILD_INTERFACE:...>; only the build
# side is added (the install side may not exist yet, and is not part of this
# checkout).
function(get_include_directories_for_target target include_dirs)
    set(_anrorefl_collected_dirs)
    get_target_property(dirs ${target} INCLUDE_DIRECTORIES)
    if (dirs)
        list(APPEND _anrorefl_collected_dirs ${dirs})
    endif()
    get_target_property(interface_dirs ${target} INTERFACE_INCLUDE_DIRECTORIES)
    if (interface_dirs)
        list(APPEND _anrorefl_collected_dirs ${interface_dirs})
    endif()

    foreach(dir ${_anrorefl_collected_dirs})
        if (dir MATCHES "\\$<INSTALL_INTERFACE:")
            continue()
        endif()
        if (dir MATCHES "\\$<BUILD_INTERFACE:")
            string(REGEX REPLACE "\\$<BUILD_INTERFACE:([^>]*)>" "\\1" dir "${dir}")
        endif()
        if (EXISTS "${dir}")
            list(APPEND ${include_dirs} "${dir}")
        endif()
    endforeach()

    # Both link scopes are followed: consumers routinely link the engine
    # PRIVATE, and PRIVATE links of an executable are not part of its
    # INTERFACE_LINK_LIBRARIES.
    get_target_property(deps ${target} INTERFACE_LINK_LIBRARIES)
    get_target_property(private_deps ${target} LINK_LIBRARIES)
    if (private_deps)
        if (deps)
            list(APPEND deps ${private_deps})
        else()
            set(deps ${private_deps})
        endif()
    endif()
    if (deps)
        foreach(dep ${deps})
            if (TARGET ${dep})
                get_include_directories_for_target(${dep} ${include_dirs})
            endif()
        endforeach()
    endif()
    list(REMOVE_DUPLICATES ${include_dirs})
    set(${include_dirs} ${${include_dirs}} PARENT_SCOPE)
endfunction()

function(filter_files_with_reflection_macros input_list output_list)
    set(filtered_list)
    foreach(file_path IN LISTS ${input_list})
        file(READ ${file_path} file_content)
        if("${file_content}" MATCHES "REFL_SER_CLASS")
            list(APPEND filtered_list ${file_path})
        endif()
    endforeach()
    set(${output_list} ${filtered_list} PARENT_SCOPE)
endfunction()



