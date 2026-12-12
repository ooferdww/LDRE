cmake_minimum_required(VERSION 3.20)
project(xdre C CXX)

find_package(SDL2 REQUIRED)
find_package(lz4 CONFIG QUIET)

set(XDRE_SOURCES
    # ldre core
    src/ldre.cpp
    src/ldre_c.c
    src/dsda_compat.c
    src/sim_move.c
    src/sim_wallrun.c
	
	# ldre ui
	src/ui/ldre_uiloop.cpp
    src/ui/ldre_mainwindow.cpp
	src/ui/ldre_options.cpp
	src/ui/ldre_controls.cpp
	src/ui/ldre_headereditor.cpp
	src/ui/ldre_fastbrute.cpp
	src/ui/ldre_fullbrute.cpp
	src/ui/ldre_diagonalsearch.cpp
	src/ui/ldre_segment.cpp

    # lynxUI core and embedded fonts
    lynxui/src/lynxui_draw.cpp
    lynxui/src/lynxui_window.cpp
    lynxui/src/lynxui_filebrowser.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/generated/lynxui_embedded_fonts.cpp"
)

file(GLOB LYNXUI_TTF_FILES "${CMAKE_CURRENT_SOURCE_DIR}/lynxui/assets/fonts/open-sans/*.ttf")
add_custom_command(
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/lynxui_embedded_fonts.cpp"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND ${CMAKE_COMMAND}
        "-DFONT_DIR=${CMAKE_CURRENT_SOURCE_DIR}/lynxui/assets/fonts/open-sans"
        "-DOUT_CPP=${CMAKE_CURRENT_BINARY_DIR}/generated/lynxui_embedded_fonts.cpp"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/lynxui/gen_fonts.cmake"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/lynxui/gen_fonts.cmake" ${LYNXUI_TTF_FILES}
    COMMENT "Embedding Open Sans TTF fonts into lynxUI"
)

if(WIN32)
    list(APPEND XDRE_SOURCES lynxui/src/lynxui_win32.cpp)
else()
    find_package(X11 REQUIRED)
    find_package(Freetype REQUIRED)
    list(APPEND XDRE_SOURCES lynxui/src/lynxui_x11.cpp)
endif()

add_executable(xdre
    ${XDRE_SOURCES}
)

if(TARGET lz4::lz4)
    set(XDRE_LZ4_TARGET lz4::lz4)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LZ4 REQUIRED IMPORTED_TARGET liblz4)
    set(XDRE_LZ4_TARGET PkgConfig::LZ4)
endif()

# resolve sdl2 static target without causing build issue on gnu
if(MSVC)
    if(TARGET SDL2::SDL2-static)
        set(XDRE_SDL2_TARGET SDL2::SDL2-static)
    elseif(TARGET SDL2::SDL2)
        set(XDRE_SDL2_TARGET SDL2::SDL2)
    else()
        set(XDRE_SDL2_TARGET ${SDL2_LIBRARIES})
    endif()
else()
    if(TARGET SDL2::SDL2)
        set(XDRE_SDL2_TARGET SDL2::SDL2)
    elseif(TARGET SDL2::SDL2-static)
        set(XDRE_SDL2_TARGET SDL2::SDL2-static)
    else()
        set(XDRE_SDL2_TARGET ${SDL2_LIBRARIES})
    endif()
endif()

# collect sdl2 includes
set(XDRE_SDL_INCS "")
if(TARGET ${XDRE_SDL2_TARGET})
    get_target_property(_target_sdl_inc ${XDRE_SDL2_TARGET} INTERFACE_INCLUDE_DIRECTORIES)
    if(_target_sdl_inc)
        list(APPEND XDRE_SDL_INCS ${_target_sdl_inc})
    endif()
endif()
if(SDL2_INCLUDE_DIRS)
    list(APPEND XDRE_SDL_INCS ${SDL2_INCLUDE_DIRS})
endif()

set(XDRE_EXPANDED_SDL_INCS "")
foreach(_inc ${XDRE_SDL_INCS})
    list(APPEND XDRE_EXPANDED_SDL_INCS "${_inc}")
    if(EXISTS "${_inc}/SDL2")
        list(APPEND XDRE_EXPANDED_SDL_INCS "${_inc}/SDL2")
    endif()
endforeach()
list(REMOVE_DUPLICATES XDRE_EXPANDED_SDL_INCS)

target_include_directories(xdre PRIVATE
    src
    lynxui/include
    ${XDRE_EXPANDED_SDL_INCS}
    ${CMAKE_CURRENT_SOURCE_DIR}/../dsda-doom/prboom2/src
    ${CMAKE_CURRENT_BINARY_DIR}/../dsda-doom/build-config
)

target_compile_definitions(xdre PRIVATE
    XDRE=1
    PACKAGE_STRING="LDRE beta v0.8"
    HAVE_CONFIG_H
)

# openmp config
set(XDRE_OPENMP_LIBS "")
set(XDRE_LIBOMP_DLL "")
if(MSVC AND (CMAKE_C_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang"))
    get_filename_component(_clang_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_llvm_root_dir "${_clang_bin_dir}" DIRECTORY)

    find_library(CLANG_CL_LIBOMP_LIB
        NAMES libomp
        HINTS "${_llvm_root_dir}/lib" "${_clang_bin_dir}"
    )
    find_file(CLANG_CL_LIBOMP_DLL
        NAMES libomp.dll
        HINTS "${_clang_bin_dir}" "${_llvm_root_dir}/bin"
    )

    if(CLANG_CL_LIBOMP_LIB)
        target_compile_options(xdre PRIVATE /clang:-fopenmp)
        set(XDRE_OPENMP_LIBS "${CLANG_CL_LIBOMP_LIB}")
        if(CLANG_CL_LIBOMP_DLL)
            set(XDRE_LIBOMP_DLL "${CLANG_CL_LIBOMP_DLL}")
        endif()
    else()
        message(WARNING "clang-cl detected, but libomp.lib was not found near ${_llvm_root_dir}; falling back to find_package(OpenMP)")
        find_package(OpenMP)
        if(OpenMP_C_FOUND)
            list(APPEND XDRE_OPENMP_LIBS OpenMP::OpenMP_C)
        endif()
        if(OpenMP_CXX_FOUND)
            list(APPEND XDRE_OPENMP_LIBS OpenMP::OpenMP_CXX)
        endif()
    endif()
else()
    find_package(OpenMP)
    if(OpenMP_C_FOUND)
        list(APPEND XDRE_OPENMP_LIBS OpenMP::OpenMP_C)
    endif()
    if(OpenMP_CXX_FOUND)
        list(APPEND XDRE_OPENMP_LIBS OpenMP::OpenMP_CXX)
    endif()
endif()

# distinctive compiler flags for platforms
if(MSVC)
    target_compile_definitions(xdre PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(xdre PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:/O2 /Oi /Ot /Gw /Gy>
        ${LDRE_ARCH_FLAGS}
        /W3
        /wd4996
        /wd4244
    )
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(xdre PRIVATE
            $<$<NOT:$<CONFIG:Debug>>:/clang:-fno-math-errno>
            /clang:-fno-strict-aliasing
            /clang:-fwrapv
            /clang:-Wno-unused-parameter
            /clang:-Wno-null-dereference
            /clang:-Wno-array-bounds
        )
    endif()
else()
    target_compile_definitions(xdre PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:_GLIBCXX_ASSERTIONS>
        $<$<NOT:$<CONFIG:Debug>>:_FORTIFY_SOURCE=2>
    )
    target_compile_options(xdre PRIVATE
        $<$<COMPILE_LANGUAGE:C,CXX>:
            $<$<NOT:$<CONFIG:Debug>>:-O3 -fno-math-errno -fomit-frame-pointer>
            -g
            ${LDRE_ARCH_FLAGS}
            -fstack-protector-strong
            -fno-strict-aliasing
            -fwrapv
            -Wall
            -Wextra
            -Wnull-dereference
            -Wno-unused-parameter
        >
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(xdre PRIVATE
            $<$<COMPILE_LANGUAGE:C,CXX>:
                -fstack-clash-protection
                -Warray-bounds=2
                -Wstringop-overflow=4
            >
        )
    endif()
endif()

if(LDRE_ENABLE_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _ipo_ok)
    if(_ipo_ok)
        set_property(TARGET xdre PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        foreach(_t dsda-doom-core dsda-doom dsda-doom-core-xdre)
            if(TARGET ${_t})
                set_property(TARGET ${_t} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
            endif()
        endforeach()
    endif()
endif()

target_link_libraries(xdre PRIVATE
    dsda-doom-core-xdre
    ${XDRE_SDL2_TARGET}
    ${XDRE_LZ4_TARGET}
    ${XDRE_OPENMP_LIBS}
)

if(WIN32)
    target_link_libraries(xdre PRIVATE
        user32
        gdi32
        ws2_32
        winmm
        imm32
        comdlg32
        version
        setupapi
        shell32
        ole32
    )
    if(MSVC)
        set_target_properties(xdre PROPERTIES LINK_FLAGS "/SUBSYSTEM:CONSOLE /OPT:REF /OPT:ICF")
    else()
        set_target_properties(xdre PROPERTIES LINK_FLAGS "-mconsole")
    endif()

    if(XDRE_LIBOMP_DLL)
        add_custom_command(TARGET xdre POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:xdre>"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${XDRE_LIBOMP_DLL}"
                "$<TARGET_FILE_DIR:xdre>/libomp.dll"
            COMMENT "Copying libomp.dll to xdre target directory"
        )
    endif()
else()
    target_link_libraries(xdre PRIVATE
        X11::X11
        Freetype::Freetype
    )
endif()

# build and copy standalone dsda-doom executable alongside xdre for brute forcing
if(TARGET dsda-doom)
    add_dependencies(xdre dsda-doom)
    add_custom_command(TARGET xdre POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:xdre>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:dsda-doom>"
            "$<TARGET_FILE_DIR:xdre>/$<TARGET_FILE_NAME:dsda-doom>"
        COMMENT "Copying dsda-doom executable to xdre target directory"
    )
endif()

# auto copy wad
if(TARGET dsda-doom-wad)
    add_dependencies(xdre dsda-doom-wad)

    if(NOT WAD_DATA_PATH)
        set(_ACTUAL_WAD_PATH "${CMAKE_BINARY_DIR}/dsda-doom.wad")
    else()
        set(_ACTUAL_WAD_PATH "${WAD_DATA_PATH}")
    endif()

    add_custom_command(TARGET xdre POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:xdre>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_ACTUAL_WAD_PATH}" "$<TARGET_FILE_DIR:xdre>"
        COMMENT "Copying dsda-doom.wad to xdre target directory"
    )
endif()
