project(hce_ut) 

# Unit test target filtering, based on HCE_TARGET_ENVIRONMENT set by the
# top-level CMakeLists.txt (linux, wasm or unknown).
#   linux   - core, network, module and sharedmemory tests
#   wasm    - core and network tests only
#   unknown - no tests
# Plain (non-cache) variables, recomputed on every configure.
set(HCE_UT_CORE_ENABLED OFF)
set(HCE_UT_NETWORK_ENABLED OFF)
set(HCE_UT_MODULE_ENABLED OFF)
set(HCE_UT_SHAREDMEMORY_ENABLED OFF)

if(HCE_TARGET_ENVIRONMENT STREQUAL "linux")
    set(HCE_UT_CORE_ENABLED ON)
    set(HCE_UT_NETWORK_ENABLED ON)
    set(HCE_UT_MODULE_ENABLED ON)
    set(HCE_UT_SHAREDMEMORY_ENABLED ON)
elseif(HCE_TARGET_ENVIRONMENT STREQUAL "wasm")
    set(HCE_UT_CORE_ENABLED ON)
    set(HCE_UT_NETWORK_ENABLED ON)
endif()

# Tests of a component also need that component's library, and every hce_ut
# binary links the core test library.
if(NOT HCE_CORE_ENABLED)
    set(HCE_UT_CORE_ENABLED OFF)
endif()
if(NOT HCE_NETWORK_ENABLED OR NOT HCE_UT_CORE_ENABLED)
    set(HCE_UT_NETWORK_ENABLED OFF)
endif()
if(NOT HCE_MODULE_ENABLED OR NOT HCE_NETWORK_ENABLED OR NOT HCE_UT_CORE_ENABLED)
    set(HCE_UT_MODULE_ENABLED OFF)
endif()
if(NOT HCE_SHAREDMEMORY_ENABLED OR NOT HCE_NETWORK_ENABLED OR NOT HCE_UT_CORE_ENABLED)
    set(HCE_UT_SHAREDMEMORY_ENABLED OFF)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(HCE_UT_BIN_DIR "${CMAKE_CURRENT_LIST_DIR}/ut_bin")

if(HCE_UT_CORE_ENABLED)
    add_subdirectory(googletest)
endif()

if(HCE_UT_CORE_ENABLED)
    # Core unit test sources (safe for WASM / browser)
    set(HCE_UT_CORE_SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/test_helpers.hpp
        ${CMAKE_CURRENT_LIST_DIR}/test_blocking_helpers.hpp
        ${CMAKE_CURRENT_LIST_DIR}/lifecycle_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/thread_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/cleanup_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/atomic_ut.cpp 
        ${CMAKE_CURRENT_LIST_DIR}/awaitable_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/memory_alloc_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/allocator_ut.cpp 
        ${CMAKE_CURRENT_LIST_DIR}/circular_buffer_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/list_ut.cpp 
        ${CMAKE_CURRENT_LIST_DIR}/synchronized_list_ut.cpp 
        ${CMAKE_CURRENT_LIST_DIR}/intrusive_list_ut.cpp 
        ${CMAKE_CURRENT_LIST_DIR}/id_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/coroutine_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/scheduler_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/channel_ut.cpp 
        ${CMAKE_CURRENT_LIST_DIR}/threadpool_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/blocking_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/mutex_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/condition_variable_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/latch_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/barrier_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/counting_semaphore_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/base64_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/test_comparison_helpers.hpp
        ${CMAKE_CURRENT_LIST_DIR}/test_comparison_helpers.cpp
        ${CMAKE_CURRENT_LIST_DIR}/comparison_ut.cpp
    )

    if(TIME_SENSITIVE_TESTS_ENABLED)
        set(HCETESTENABLETIMESENSITIVE true)
        list(APPEND HCE_UT_CORE_SOURCES 
            ${CMAKE_CURRENT_LIST_DIR}/timer_ut.cpp 
        )
    else()
        set(HCETESTENABLETIMESENSITIVE false)
    endif()

    set(HCE_UT_COMPILE_DEFINES ${HCE_COMPILE_DEFINES} -DHCETESTENABLETIMESENSITIVE=${HCETESTENABLETIMESENSITIVE})

    # Core unit test library
    add_library(hce_ut-core-lib STATIC ${HCE_UT_CORE_SOURCES})
    target_include_directories(hce_ut-core-lib PUBLIC ${HCE_INCLUDE_DIR} PRIVATE ${LOG_SOURCE_DIR})
    target_link_libraries(hce_ut-core-lib PUBLIC gtest hce::core)
    target_compile_definitions(hce_ut-core-lib PRIVATE ${HCE_UT_COMPILE_DEFINES})

    # Core unit test executable (WASM-safe main)
    add_executable(hce_ut-core ${CMAKE_CURRENT_LIST_DIR}/main-core.cpp)
    target_link_libraries(hce_ut-core PRIVATE 
        -Wl,--whole-archive 
        hce_ut-core-lib 
        -Wl,--no-whole-archive)
    target_compile_definitions(hce_ut-core PRIVATE ${HCE_UT_COMPILE_DEFINES})
endif()


if(HCE_UT_NETWORK_ENABLED)
    # Network-only unit test library
    set(HCE_UT_NETWORK_SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/network_ut.cpp
    )

    add_library(hce_ut-network-lib STATIC ${HCE_UT_NETWORK_SOURCES})
    target_include_directories(hce_ut-network-lib PUBLIC ${HCE_INCLUDE_DIR} PRIVATE ${LOG_SOURCE_DIR})
    target_link_libraries(hce_ut-network-lib PUBLIC hce_ut-core-lib hce::network)
    target_compile_definitions(hce_ut-network-lib PRIVATE ${HCE_UT_COMPILE_DEFINES})

    # Network unit test executable (WASM-capable with appropriate backend)
    add_executable(hce_ut-network ${CMAKE_CURRENT_LIST_DIR}/main-network.cpp)
    target_link_libraries(hce_ut-network PRIVATE
        -Wl,--whole-archive
        hce_ut-network-lib
        -Wl,--no-whole-archive)
    target_compile_definitions(hce_ut-network PRIVATE ${HCE_UT_COMPILE_DEFINES})
endif()

if(HCE_UT_MODULE_ENABLED)
    # module unit test shared library
    add_library(module_ut_shared SHARED
        ${CMAKE_CURRENT_LIST_DIR}/test_module_helpers.hpp
        ${CMAKE_CURRENT_LIST_DIR}/module_ut_shared.cpp)
    target_link_libraries(module_ut_shared PRIVATE hce-core hce-module)
    target_compile_definitions(module_ut_shared PRIVATE ${HCE_UT_COMPILE_DEFINES})

    # Module unit test library
    set(HCE_UT_MODULE_SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/module_ut.cpp
    )

    add_library(hce_ut-module-lib STATIC ${HCE_UT_MODULE_SOURCES})
    target_include_directories(hce_ut-module-lib PUBLIC ${HCE_INCLUDE_DIR} PRIVATE ${LOG_SOURCE_DIR})
    target_link_libraries(hce_ut-module-lib PUBLIC hce_ut-core-lib hce::module hce::network)
    target_compile_definitions(hce_ut-module-lib PRIVATE ${HCE_UT_COMPILE_DEFINES})

    # Module unit test executable
    add_executable(hce_ut-module ${CMAKE_CURRENT_LIST_DIR}/main-module.cpp)
    target_link_libraries(hce_ut-module PRIVATE
        -Wl,--whole-archive
        hce_ut-module-lib
        -Wl,--no-whole-archive)
    target_compile_definitions(hce_ut-module PRIVATE ${HCE_UT_COMPILE_DEFINES})
    add_dependencies(hce_ut-module module_ut_shared)
endif()

if(HCE_UT_SHAREDMEMORY_ENABLED)
    # Shared-memory unit test library
    set(HCE_UT_SHAREDMEMORY_SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/sharedmemory_ut.cpp
        ${CMAKE_CURRENT_LIST_DIR}/comparison_ext_ut.cpp
    )

    add_library(hce_ut-sharedmemory-lib STATIC ${HCE_UT_SHAREDMEMORY_SOURCES})
    target_include_directories(hce_ut-sharedmemory-lib PUBLIC ${HCE_INCLUDE_DIR} PRIVATE ${LOG_SOURCE_DIR})
    target_link_libraries(hce_ut-sharedmemory-lib PUBLIC hce_ut-core-lib hce::sharedmemory hce::network)
    target_compile_definitions(hce_ut-sharedmemory-lib PRIVATE ${HCE_UT_COMPILE_DEFINES})

    # Shared-memory unit test executable
    add_executable(hce_ut-sharedmemory ${CMAKE_CURRENT_LIST_DIR}/main-sharedmemory.cpp)
    target_link_libraries(hce_ut-sharedmemory PRIVATE
        -Wl,--whole-archive
        hce_ut-sharedmemory-lib
        -Wl,--no-whole-archive)
    target_compile_definitions(hce_ut-sharedmemory PRIVATE ${HCE_UT_COMPILE_DEFINES})
endif()


SplitOnWhitespace("${HCE_UT_CORE_SOURCES}" PRETTY_HCE_UT_CORE_SOURCES)
SplitOnWhitespace("${HCE_UT_COMPILE_DEFINES}" PRETTY_HCE_UT_COMPILE_DEFINES)

message("-- HCE UNIT TESTS -- ")
message("CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}")
message("CMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS}")

if(HCE_UT_CORE_ENABLED)
    message("-- HCE UNIT TEST CORE SOURCES -- ")

    foreach(item IN LISTS PRETTY_HCE_UT_CORE_SOURCES)
        message("${item}")
    endforeach()
endif()

message("-- HCE UNIT TEST COMPILE DEFINES -- ")

foreach(item IN LISTS PRETTY_HCE_UT_COMPILE_DEFINES)
    message("${item}")
endforeach()

# Isolated hcec unit test binaries
if(HCE_UT_CORE_ENABLED)
    add_executable(hcec_ut-core ${CMAKE_CURRENT_LIST_DIR}/hcec_ut-core.cpp)
    target_link_libraries(hcec_ut-core hcec::core)
endif()

if(HCE_UT_NETWORK_ENABLED)
    add_executable(hcec_ut-network ${CMAKE_CURRENT_LIST_DIR}/hcec_ut-network.cpp)
    target_link_libraries(hcec_ut-network hcec::core hcec::network)
endif()

if(HCE_UT_MODULE_ENABLED)
    add_executable(hcec_ut-module ${CMAKE_CURRENT_LIST_DIR}/hcec_ut-module.cpp)
    target_link_libraries(hcec_ut-module hcec::core hcec::module)
endif()

if(HCE_UT_SHAREDMEMORY_ENABLED)
    add_executable(hcec_ut-sharedmemory ${CMAKE_CURRENT_LIST_DIR}/hcec_ut-sharedmemory.cpp)
    target_link_libraries(hcec_ut-sharedmemory hcec::core hcec::network hcec::sharedmemory)
endif()

# Emscripten: make the test binaries exit the runtime when main returns
if(EMSCRIPTEN)
    if(HCE_UT_CORE_ENABLED)
        target_link_options(hce_ut-core PRIVATE
            "SHELL:-sEXIT_RUNTIME=1"
        )
    endif()
    if(HCE_UT_NETWORK_ENABLED)
        target_link_options(hce_ut-network PRIVATE
            "SHELL:-sEXIT_RUNTIME=1"
        )
    endif()
    # The hcec test binaries need the same so that node exits when main returns
    if(HCE_UT_CORE_ENABLED)
        target_link_options(hcec_ut-core PRIVATE
            "SHELL:-sEXIT_RUNTIME=1"
        )
    endif()
    if(HCE_UT_NETWORK_ENABLED)
        target_link_options(hcec_ut-network PRIVATE
            "SHELL:-sEXIT_RUNTIME=1"
        )
    endif()
endif()
