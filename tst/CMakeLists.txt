project(hce_ut) 

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(HCE_UT_BIN_DIR "${CMAKE_CURRENT_LIST_DIR}/ut_bin")

add_subdirectory(googletest)

set(HCE_UT_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/main.cpp
    ${CMAKE_CURRENT_LIST_DIR}/test_helpers.hpp
    ${CMAKE_CURRENT_LIST_DIR}/test_blocking_helpers.hpp
    ${CMAKE_CURRENT_LIST_DIR}/test_module_helpers.hpp
    ${CMAKE_CURRENT_LIST_DIR}/lifecycle_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/cleanup_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/atomic_ut.cpp 
    ${CMAKE_CURRENT_LIST_DIR}/memory_alloc_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/allocator_ut.cpp 
    ${CMAKE_CURRENT_LIST_DIR}/circular_buffer_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/list_ut.cpp 
    ${CMAKE_CURRENT_LIST_DIR}/synchronized_list_ut.cpp 
    ${CMAKE_CURRENT_LIST_DIR}/id_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/coroutine_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/scheduler_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/channel_ut.cpp 
    #${CMAKE_CURRENT_LIST_DIR}/multiplex_ut.cpp 
    ${CMAKE_CURRENT_LIST_DIR}/threadpool_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/comparison_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/blocking_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/mutex_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/condition_variable_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/latch_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/barrier_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/counting_semaphore_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/base64_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/network_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/sharedmemory_ut.cpp
    ${CMAKE_CURRENT_LIST_DIR}/module_ut.cpp
    )

if(TIME_SENSITIVE_TESTS_ENABLED)
    # for tests which can be controlled with compiler flag
    set(HCETESTENABLETIMESENSITIVE true)

    # add timers
    list(APPEND HCE_UT_SOURCES 
        ${CMAKE_CURRENT_LIST_DIR}/timer_ut.cpp 
    )
else()
    set(HCETESTENABLETIMESENSITIVE false)
endif()

set(HCE_UT_COMPILE_DEFINES ${HCE_COMPILE_DEFINES} -DHCETESTENABLETIMESENSITIVE=${HCETESTENABLETIMESENSITIVE})

# add module unit test shared library
add_library(module_ut_shared 
            SHARED 
            ${CMAKE_CURRENT_LIST_DIR}/test_module_helpers.hpp
            ${CMAKE_CURRENT_LIST_DIR}/module_ut_shared.cpp)
target_link_libraries(module_ut_shared PRIVATE hce-core hce-module)
target_compile_definitions(module_ut_shared PRIVATE ${HCE_UT_COMPILE_DEFINES})

# add main unit test executable
add_executable(hce_ut ${HCE_UT_SOURCES})
target_include_directories(hce_ut PUBLIC ${HCE_INCLUDE_DIR} PRIVATE ${LOG_SOURCE_DIR})
target_link_libraries(hce_ut PRIVATE gtest hce::core hce::module hce::network hce::sharedmemory)
target_compile_definitions(hce_ut PRIVATE ${HCE_UT_COMPILE_DEFINES})
target_compile_definitions(hce_ut PRIVATE MODULE_UT_SHARED_PATH="$<TARGET_FILE:module_ut_shared>")
add_dependencies(hce_ut module_ut_shared)

SplitOnWhitespace("${HCE_UT_SOURCES}" PRETTY_HCE_UT_SOURCES)
SplitOnWhitespace("${HCE_UT_COMPILE_DEFINES}" PRETTY_HCE_UT_COMPILE_DEFINES)

message("-- HCE UNIT TESTS -- ")
message("CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}")
message("CMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS}")
message("-- HCE UNIT TEST SOURCES -- ")

foreach(item IN LISTS PRETTY_HCE_UT_SOURCES)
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
