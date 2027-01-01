# Bootloader hook from the generic firmware (bootloader_hooks/coreink_power_hold.c): a short press on the power button of
# a CoreInk switches it on. ESP-IDF builds the bootloader per project, from <project>/bootloader_components, so each
# CoreInk firmware needs this file; the code is in one place.
#
# The bootloader is built in .pio/build/<env>/bootloader; PlatformIO puts the library in .pio/libdeps/<env>/<name>, or a
# file <name>.pio-link there when lib_deps says symlink://.
set(hook "bootloader_hooks/coreink_power_hold.c")
set(source "")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    get_filename_component(env_dir "${CMAKE_BINARY_DIR}" DIRECTORY)
    get_filename_component(env "${env_dir}" NAME)
    set(libdeps "${PROJECT_SOURCE_DIR}/.pio/libdeps/${env}")
    if(NOT IS_DIRECTORY "${libdeps}")
        get_filename_component(libdeps "${COMPONENT_DIR}/../../.pio/libdeps/${env}" ABSOLUTE)
    endif()
    file(GLOB source "${libdeps}/*/${hook}")
    file(GLOB links "${libdeps}/*.pio-link")
    foreach(link ${links})
        file(READ "${link}" json)
        string(JSON cwd ERROR_VARIABLE ignored GET "${json}" cwd)
        string(JSON uri ERROR_VARIABLE ignored GET "${json}" spec uri)
        string(REGEX REPLACE "^symlink://" "" dir "${uri}")
        get_filename_component(dir "${dir}" ABSOLUTE BASE_DIR "${cwd}")
        if(EXISTS "${dir}/${hook}")
            list(APPEND source "${dir}/${hook}")
        endif()
    endforeach()
    list(LENGTH source found)
    if(NOT found EQUAL 1)
        message(FATAL_ERROR "${hook} of the generic firmware: found ${found} times in ${libdeps}, expected 1")
    endif()
endif()

idf_component_register(SRCS ${source})
# The hooks are weak symbols; force the linker to pull this object into the bootloader.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u bootloader_hooks_include")
