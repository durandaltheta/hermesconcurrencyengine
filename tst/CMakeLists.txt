project(hce_ut) 

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(HCE_UT_BIN_DIR "${CMAKE_CURRENT_LIST_DIR}/ut_bin")

add_subdirectory(googletest)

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

# Extended unit test sources (shared memory, modules, etc. — network is separate)
set(HCE_UT_EXTENDED_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/comparison_ext_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/sharedmemory_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/module_ut.cpp
)

# Extended unit test library (depends on core lib)
add_library(hce_ut-lib STATIC ${HCE_UT_EXTENDED_SOURCES})
target_include_directories(hce_ut-lib PUBLIC ${HCE_INCLUDE_DIR} PRIVATE ${LOG_SOURCE_DIR})
target_link_libraries(hce_ut-lib PUBLIC hce_ut-core-lib hce::module hce::network hce::sharedmemory)
target_compile_definitions(hce_ut-lib PRIVATE ${HCE_UT_COMPILE_DEFINES})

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


# module unit test shared library
add_library(module_ut_shared SHARED
            ${CMAKE_CURRENT_LIST_DIR}/test_module_helpers.hpp
            ${CMAKE_CURRENT_LIST_DIR}/module_ut_shared.cpp)
target_link_libraries(module_ut_shared PRIVATE hce-core hce-module)
target_compile_definitions(module_ut_shared PRIVATE ${HCE_UT_COMPILE_DEFINES})

# Full unit test executable (uses original main.cpp)
add_executable(hce_ut ${CMAKE_CURRENT_LIST_DIR}/main.cpp)
# Force inclusion of all test objects (gtest registration is via static initializers).
# Both the extended lib and the core lib it depends on must be whole-archived.
target_link_libraries(hce_ut PRIVATE 
    -Wl,--whole-archive 
    hce_ut-lib 
    hce_ut-network-lib
    hce_ut-core-lib 
    -Wl,--no-whole-archive)
target_compile_definitions(hce_ut PRIVATE ${HCE_UT_COMPILE_DEFINES})
target_compile_definitions(hce_ut PRIVATE MODULE_UT_SHARED_PATH="$<TARGET_FILE:module_ut_shared>")
add_dependencies(hce_ut module_ut_shared)


SplitOnWhitespace("${HCE_UT_CORE_SOURCES}" PRETTY_HCE_UT_CORE_SOURCES)
SplitOnWhitespace("${HCE_UT_COMPILE_DEFINES}" PRETTY_HCE_UT_COMPILE_DEFINES)

message("-- HCE UNIT TESTS -- ")
message("CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}")
message("CMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS}")
message("-- HCE UNIT TEST CORE SOURCES -- ")

foreach(item IN LISTS PRETTY_HCE_UT_CORE_SOURCES)
    message("${item}")
endforeach()

message("-- HCE UNIT TEST COMPILE DEFINES -- ")

foreach(item IN LISTS PRETTY_HCE_UT_COMPILE_DEFINES)
    message("${item}")
endforeach()

set(HCEC_UT_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/hcec_ut.cpp 
)

add_executable(hcec_ut ${HCEC_UT_SOURCES})
target_link_libraries(hcec_ut hcec::core hcec::module hcec::network hcec::sharedmemory)
