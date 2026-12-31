set(_sources NativeOwner.cpp)
# EmbeddedSession lives in the host archive, also linked by the engine tests.
target_sources(core_environ_module PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/NativeInput.cpp")
target_compile_definitions(core_environ_module PRIVATE KRKR2_EMBEDDED_HOST=1)
target_include_directories(core_environ_module PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/include")
# Cargo links the Android archive closure even when the final artifact is a DSO.
if(IOS OR ANDROID OR KRKR2_SHINKI_EMU_STATIC)
    add_library(shinki_emu_krkr2 STATIC ${_sources})
else()
    add_library(shinki_emu_krkr2 SHARED ${_sources})
endif()
if(IOS OR KRKR2_SHINKI_EMU_STATIC)
    target_compile_definitions(shinki_emu_krkr2 PRIVATE SHINKI_EMU_STATIC_CORE=1)
endif()
target_include_directories(shinki_emu_krkr2 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/../../cpp/core/common/compat")
target_link_libraries(shinki_emu_krkr2 PRIVATE krkr2plugin krkr2core core_launch)
if(ANDROID)
    target_sources(shinki_emu_krkr2 PRIVATE AndroidHost.cpp)
endif()
set_target_properties(shinki_emu_krkr2 PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<0:>"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<0:>"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<0:>")
if(IOS OR ANDROID OR KRKR2_SHINKI_EMU_STATIC)
    add_library(shinki_krkr2_link_plan SHARED EXCLUDE_FROM_ALL ${_sources})
    target_link_libraries(shinki_krkr2_link_plan PRIVATE
        "$<TARGET_GENEX_EVAL:shinki_emu_krkr2,$<TARGET_PROPERTY:shinki_emu_krkr2,LINK_LIBRARIES>>")
    target_link_options(shinki_krkr2_link_plan PRIVATE
        "$<TARGET_GENEX_EVAL:shinki_emu_krkr2,$<TARGET_PROPERTY:shinki_emu_krkr2,LINK_OPTIONS>>")
endif()
add_custom_target(shinki_emu_krkr2_resources
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:shinki_emu_krkr2>/Resources"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/../resources/NotoSansCJK-Regular.ttc"
        "$<TARGET_FILE_DIR:shinki_emu_krkr2>/Resources/NotoSansCJK-Regular.ttc"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/LICENSE" "$<TARGET_FILE_DIR:shinki_emu_krkr2>/Resources/KRKR2-LICENSE"
    VERBATIM)
add_dependencies(shinki_emu_krkr2 shinki_emu_krkr2_resources)
add_library(shinki_emu_krkr2_lifecycle_test STATIC NativeLifecycleTest.cpp)
target_include_directories(shinki_emu_krkr2_lifecycle_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
set_target_properties(shinki_emu_krkr2_lifecycle_test PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<0:>")
add_dependencies(shinki_emu_krkr2 shinki_emu_krkr2_lifecycle_test)

if(ENABLE_TESTS AND NOT (IOS OR ANDROID OR KRKR2_SHINKI_EMU_STATIC))
    add_executable(shinki_emu_krkr2_frame_test NativeFrameTest.cpp)
    target_include_directories(shinki_emu_krkr2_frame_test PRIVATE include)
    add_test(NAME krkr2_frame_copy COMMAND shinki_emu_krkr2_frame_test)
    add_executable(shinki_emu_krkr2_input_state_test NativeInput.cpp NativeInputStateTest.cpp)
    target_include_directories(shinki_emu_krkr2_input_state_test PRIVATE include ../../cpp/core/common/compat)
    add_test(NAME krkr_input_state COMMAND shinki_emu_krkr2_input_state_test)

    find_package(Threads REQUIRED)
    add_executable(shinki_emu_krkr2_modal_test NativeModalTest.cpp)
    target_include_directories(shinki_emu_krkr2_modal_test PRIVATE include)
    add_test(NAME krkr2_modal COMMAND shinki_emu_krkr2_modal_test)
    add_executable(shinki_emu_krkr2_exit_test NativeExitTest.cpp)
    target_include_directories(shinki_emu_krkr2_exit_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../cpp/core/common/compat"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../cpp/core/utils")
    add_test(NAME krkr2_embedded_exit COMMAND shinki_emu_krkr2_exit_test)
    add_executable(shinki_emu_krkr2_audio_test NativeAudioTest.cpp)
    target_include_directories(shinki_emu_krkr2_audio_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(shinki_emu_krkr2_audio_test PRIVATE Threads::Threads)
    add_test(NAME krkr2_host_audio COMMAND shinki_emu_krkr2_audio_test)
    add_executable(shinki_emu_krkr2_input_test EXCLUDE_FROM_ALL NativeInputTest.cpp)
    target_include_directories(shinki_emu_krkr2_input_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
    target_link_libraries(shinki_emu_krkr2_input_test PRIVATE shinki_emu_krkr2 Threads::Threads)
    set_target_properties(shinki_emu_krkr2_input_test PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<0:>")
endif()

# A matching sibling CoreKit supplies the optional, header-only frame pool.
set(SHINKI_COREKIT_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../../../CoreKit/Source/SDK/include"
    CACHE PATH "CoreKit producer helpers")
if(EXISTS "${SHINKI_COREKIT_INCLUDE}/shinki_cpu_pool.hpp")
    foreach(_pool_target IN ITEMS shinki_emu_krkr2 shinki_emu_krkr2_link_plan)
        if(TARGET ${_pool_target})
            target_include_directories(${_pool_target} PRIVATE "${SHINKI_COREKIT_INCLUDE}")
            target_compile_definitions(${_pool_target} PRIVATE SHINKI_SHARED_CPU_POOL=1)
        endif()
    endforeach()
endif()
