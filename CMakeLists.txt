cmake_minimum_required(VERSION 3.5)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release) 
endif()

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread -Wall -Wfatal-errors")

set(HCE_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/inc)
set(HCE_SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/src)
set(LOGURU_DIR ${CMAKE_CURRENT_LIST_DIR}/loguru)
option(BUILD_SHARED_LIBS "Build hce as a shared library" ON)

project(libhce)

# Target environment filtering.
#
# HCE_TARGET_ENVIRONMENT selects which library components are configured:
#   linux   - core, network, module and sharedmemory
#   wasm    - core and network only
#   unknown - nothing (a warning is emitted)
#
# It is detected from the build environment unless overridden with
# -DHCE_TARGET_ENVIRONMENT=<linux|wasm|unknown>. The detected value and the
# component flags below are plain (non-cache) variables that are recomputed on
# every configure, so they cannot go stale when the build environment changes.
if(DEFINED HCE_TARGET_ENVIRONMENT AND NOT "${HCE_TARGET_ENVIRONMENT}" STREQUAL "")
    if(NOT HCE_TARGET_ENVIRONMENT MATCHES "^(linux|wasm|unknown)$")
        message(FATAL_ERROR
            "Invalid HCE_TARGET_ENVIRONMENT '${HCE_TARGET_ENVIRONMENT}'. "
            "Valid values are: linux, wasm, unknown")
    endif()
elseif(EMSCRIPTEN)
    set(HCE_TARGET_ENVIRONMENT wasm)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(HCE_TARGET_ENVIRONMENT linux)
else()
    set(HCE_TARGET_ENVIRONMENT unknown)
endif()

# Component flags, default disabled
set(HCE_CORE_ENABLED OFF)
set(HCE_NETWORK_ENABLED OFF)
set(HCE_MODULE_ENABLED OFF)
set(HCE_SHAREDMEMORY_ENABLED OFF)

if(HCE_TARGET_ENVIRONMENT STREQUAL "linux")
    set(HCE_CORE_ENABLED ON)
    set(HCE_NETWORK_ENABLED ON)
    set(HCE_MODULE_ENABLED ON)
    set(HCE_SHAREDMEMORY_ENABLED ON)
elseif(HCE_TARGET_ENVIRONMENT STREQUAL "wasm")
    set(HCE_CORE_ENABLED ON)
    set(HCE_NETWORK_ENABLED ON)
else()
    message(WARNING
        "HCE_TARGET_ENVIRONMENT is 'unknown' (system: '${CMAKE_SYSTEM_NAME}'): "
        "no HCE library components are enabled. Pass "
        "-DHCE_TARGET_ENVIRONMENT=linux or -DHCE_TARGET_ENVIRONMENT=wasm to select one.")
endif()

function(SplitOnWhitespace input result_var)
    string(STRIP "${input}" trimmed_input)  # Trim leading and trailing whitespace
    string(REGEX REPLACE "[ \t\n\r]+" ";" split_list "${trimmed_input}")  # Split on whitespace
    set(${result_var} ${split_list} PARENT_SCOPE)  # Return as list
endfunction()

function(pow2 result exponent)
    set(value 1)
    foreach(_ UNUSED RANGE ${exponent})
        math(EXPR value "${value} * 2")
    endforeach()
    set(${result} ${value} PARENT_SCOPE)
endfunction()

set(HCE_CORE_HEADER_FILES 
    ${LOGURU_DIR}/loguru.hpp
    ${HCE_INCLUDE_DIR}/hce/base.hpp
    ${HCE_INCLUDE_DIR}/hce/utility.hpp
    ${HCE_INCLUDE_DIR}/hce/expected.hpp
    ${HCE_INCLUDE_DIR}/hce/cleanup.hpp
    ${HCE_INCLUDE_DIR}/hce/printable.hpp
    ${HCE_INCLUDE_DIR}/hce/type.hpp
    ${HCE_INCLUDE_DIR}/hce/logging.hpp
    ${HCE_INCLUDE_DIR}/hce/fatal.hpp
    ${HCE_INCLUDE_DIR}/hce/defines.hpp
    ${HCE_INCLUDE_DIR}/hce/memory.hpp
    ${HCE_INCLUDE_DIR}/hce/alloc.hpp
    ${HCE_INCLUDE_DIR}/hce/service.hpp
    ${HCE_INCLUDE_DIR}/hce/owner.hpp
    ${HCE_INCLUDE_DIR}/hce/thread.hpp
    ${HCE_INCLUDE_DIR}/hce/atomic.hpp
    ${HCE_INCLUDE_DIR}/hce/id.hpp
    ${HCE_INCLUDE_DIR}/hce/chrono.hpp
    ${HCE_INCLUDE_DIR}/hce/circular_buffer.hpp
    ${HCE_INCLUDE_DIR}/hce/list.hpp
    ${HCE_INCLUDE_DIR}/hce/intrusive_list.hpp
    ${HCE_INCLUDE_DIR}/hce/timer/config.hpp 
    ${HCE_INCLUDE_DIR}/hce/timer.hpp 
    ${HCE_INCLUDE_DIR}/hce/transmit.hpp  
    ${HCE_INCLUDE_DIR}/hce/mutex.hpp
    ${HCE_INCLUDE_DIR}/hce/condition_variable.hpp
    ${HCE_INCLUDE_DIR}/hce/latch.hpp
    ${HCE_INCLUDE_DIR}/hce/barrier.hpp
    ${HCE_INCLUDE_DIR}/hce/counting_semaphore.hpp
    ${HCE_INCLUDE_DIR}/hce/synchronized_list.hpp
    ${HCE_INCLUDE_DIR}/hce/coroutine.hpp
    ${HCE_INCLUDE_DIR}/hce/awaitable.hpp
    ${HCE_INCLUDE_DIR}/hce/scheduler/config.hpp
    ${HCE_INCLUDE_DIR}/hce/scheduler.hpp
    ${HCE_INCLUDE_DIR}/hce/blocking.hpp
    ${HCE_INCLUDE_DIR}/hce/channel.hpp
    ${HCE_INCLUDE_DIR}/hce/threadpool/config.hpp
    ${HCE_INCLUDE_DIR}/hce/threadpool.hpp
    ${HCE_INCLUDE_DIR}/hce/thread_key_map.hpp
    ${HCE_INCLUDE_DIR}/hce/codec/base64.hpp
    ${HCE_INCLUDE_DIR}/hce/network/interface.hpp
    ${HCE_INCLUDE_DIR}/hce/network/socket.hpp
    ${HCE_INCLUDE_DIR}/hce/network.hpp
    ${HCE_INCLUDE_DIR}/hce/lifecycle.hpp
    ${HCE_INCLUDE_DIR}/hce/environment.hpp
)

set(HCE_CORE_SOURCE_FILES
    ${LOGURU_DIR}/loguru.cpp
    ${HCE_SOURCE_DIR}/logging.cpp
    ${HCE_SOURCE_DIR}/cleanup.cpp
    ${HCE_SOURCE_DIR}/printable.cpp
    ${HCE_SOURCE_DIR}/fatal.cpp
    ${HCE_SOURCE_DIR}/coroutine.cpp
    ${HCE_SOURCE_DIR}/awaitable.cpp
    ${HCE_SOURCE_DIR}/scheduler.cpp
    ${HCE_SOURCE_DIR}/channel.cpp
    ${HCE_SOURCE_DIR}/blocking.cpp
    ${HCE_SOURCE_DIR}/mutex.cpp
    ${HCE_SOURCE_DIR}/timer.cpp 
    ${HCE_SOURCE_DIR}/thread.cpp
    ${HCE_SOURCE_DIR}/threadpool.cpp
    ${HCE_SOURCE_DIR}/service.cpp
    ${HCE_SOURCE_DIR}/lifecycle.cpp
    ${HCE_SOURCE_DIR}/config.cpp
    ${HCE_SOURCE_DIR}/codec/base64.cpp
    ${HCE_SOURCE_DIR}/transmit.cpp
    ${HCE_SOURCE_DIR}/network.cpp
    ${HCE_SOURCE_DIR}/network/interface.cpp
    ${HCE_SOURCE_DIR}/network/socket.cpp
    ${HCE_SOURCE_DIR}/wasm_pthread_stubs.cpp
)

set(HCE_MODULE_HEADER_FILES
    ${HCE_INCLUDE_DIR}/hce/module.hpp 
)

set(HCE_MODULE_SOURCE_FILES
    ${HCE_SOURCE_DIR}/module.cpp
)

if(HCE_TARGET_ENVIRONMENT STREQUAL "wasm")
    set(HCE_NETWORK_HEADER_FILES
        ${HCE_INCLUDE_DIR}/hce/network/wasm_backend.hpp
    )
    set(HCE_NETWORK_SOURCE_FILES
        ${HCE_SOURCE_DIR}/network/wasm_backend.cpp
    )
else()
    set(HCE_NETWORK_HEADER_FILES
        ${HCE_INCLUDE_DIR}/hce/network/epoll_backend.hpp
    )
    set(HCE_NETWORK_SOURCE_FILES
        ${HCE_SOURCE_DIR}/network/epoll_backend.cpp
    )
endif()

set(HCE_SHAREDMEMORY_HEADER_FILES 
    ${HCE_INCLUDE_DIR}/hce/sharedmemory.hpp
)

set(HCE_SHAREDMEMORY_SOURCE_FILES
    ${HCE_SOURCE_DIR}/sharedmemory.cpp
)

# Compile unit tests with or without time sensitive tests (which take a long 
# time and may be affected by processing environment)
if(NOT DEFINED TIME_SENSITIVE_TESTS_ENABLED OR "${TIME_SENSITIVE_TESTS_ENABLED}" STREQUAL "")
    set(TIME_SENSITIVE_TESTS_ENABLED "1")
endif()

# Define the pairs of variable names and their default values
set(PAIRS
    # the default block limit of reusable allocations of a pool allocator
    HCEPOOLALLOCATORDEFAULTBLOCKLIMIT "64"

    # the default scheduler thread priority 
    HCEDEFAULTSCHEDULERTHREADPRIORITY "0"

    # the default scheduler thread policy
    HCEDEFAULTSCHEDULERTHREADPOLICY "SCHED_OTHER"

    # Default configuration of scheduler reusable coroutine handles. A sane value 
    # (roughly equal or above the median count of executing coroutines during busy 
    # periods) allows avoiding unnecessary re-allocation of handles. Handles are 
    # very small allocations (pointer sized).
    HCEREUSABLECOROUTINEHANDLEDEFAULTSCHEDULERLIMIT "256"

    # Count of coroutine handles the global scheduler will persist for reuse
    HCEREUSABLECOROUTINEHANDLEGLOBALSCHEDULERLIMIT "512"

    # Count of coroutine handles threadpool schedulers will persist for reuse
    HCEREUSABLECOROUTINEHANDLETHREADPOOLLIMIT "256"

    # Count of reusable block worker threads shared amongst the whole process.
    #
    # Block worker threads (accessed by calls to `hce::block()` and 
    # `hce::blocking::service::block()`) are spawned and maintained process-wide.
    #
    # Reuse of workers eliminates thread startup costs. This value sets the count of 
    # cached block worker threads that will be held by the framework when blocking 
    # calls finish. Setting this value higher can alleviate slowdown from frequent 
    # blocking calls at the cost of increased memory usage from keeping more system 
    # threads in existence.
    HCEREUSABLEBLOCKWORKERCACHESIZE "1"

    # Define the count of available threads running schedulers in the threadpool. If 
    # unspecified or set to 0, the framework will decide the final threadcount. If 
    # it is 1, only spawning the global scheduler thread.
    HCETHREADPOOLSCHEDULERCOUNT "0"

    # Define the default count of coroutines scheduled by 
    # hce::threadpool::schedule() before an hce::threadpool audit is called.
    HCETHREADPOOLDEFAULTALGORITHMAUDITSCHEDULEINTERVAL "128"

    # Define the default milliseconds that must elapse before an hce::threadpool 
    # audit is called.
    HCETHREADPOOLDEFAULTALGORITHMAUDITMILLISECONDINTERVAL "50"

    # Define the threshold at which the default threadpool balancer algorithm will 
    # not make any changes until 
    # HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTTHRESHOLD is reached. If the 
    # disagreement count is below this value then simple_balance() will be 
    # selected.
    HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTDEADBANDTHRESHOLD "5"

    # Define the threshold at which the default threadpool balancer algorithm 
    # switches from simple_balance() to lightest() in order to account for skewed 
    # scheduling loads.
    HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTTHRESHOLD "10"

    # Define the maximum disagreement value that can be stored when selecting 
    # between threadpool scheduling algorithms inthe default balancer.
    HCETHREADPOOLDEFAULTALGORITHMAUDITDISAGREEMENTMAX "15"

    # Define the timer thread priority
    HCETIMERTHREADPRIORITY "0"

    # Define the timer thread scheduling policy
    HCETIMERTHREADPOLICY "SCHED_OTHER"

    # Microsecond busy wait timer threshhold. If a timer has this amount of time or 
    # less before timeout, the timer_service will busy-wait
    HCETIMERBUSYWAITMICROSECONDTHRESHOLD "5000"

    # Microsecond early wakeup duration. The timer service will attempt to wakeup 
    # early by this duraiton to increase timeout precision by going back to sleep 
    # closer to the intended timeout.
    HCETIMEREARLYWAKEUPMICROSECONDTHRESHOLD "10000"

    # A second tier of early wakeup to try to wakeup longer timers a little earlier 
    # even than the first early wakeup threshold.
    HCETIMEREARLYWAKEUPMICROSECONDLONGTHRESHOLD "100000"

    # Set runtime loglevel to a sane default (loguru::Verbosity_WARNING)
    HCELOGLEVEL "-1"

    # Set compilation limiter loglimit to a sane default (loguru::Verbosity_WARNING)
    HCELOGLIMIT "-1"
)

# Add pairs to compile defines
list(LENGTH PAIRS len)
set(i 0)
while(i LESS len)
    list(GET PAIRS ${i} name)
    math(EXPR i "${i} + 1")
    list(GET PAIRS ${i} value)

    if(NOT DEFINED ${name} OR "${${name}}" STREQUAL "")
        set(${name} ${value})
    endif()

    list(APPEND HCE_COMPILE_DEFINES "${name}=${${name}}")
    math(EXPR i "${i} + 1")
endwhile()

if(BUILD_SHARED_LIBS)
    set(HCE_LIB_TYPE SHARED)
else()
    set(HCE_LIB_TYPE STATIC)
endif()

if(HCE_CORE_ENABLED)
    add_library(hce-core ${HCE_LIB_TYPE} ${HCE_CORE_HEADER_FILES} ${HCE_CORE_SOURCE_FILES})
endif()
if(HCE_MODULE_ENABLED)
    add_library(hce-module ${HCE_LIB_TYPE} ${HCE_MODULE_HEADER_FILES} ${HCE_MODULE_SOURCE_FILES})
endif()
if(HCE_NETWORK_ENABLED)
    add_library(hce-network ${HCE_LIB_TYPE} ${HCE_NETWORK_HEADER_FILES} ${HCE_NETWORK_SOURCE_FILES})
endif()
if(HCE_SHAREDMEMORY_ENABLED)
    add_library(hce-sharedmemory ${HCE_LIB_TYPE} ${HCE_SHAREDMEMORY_HEADER_FILES} ${HCE_SHAREDMEMORY_SOURCE_FILES})
endif()

if(HCE_MODULE_ENABLED AND HCE_CORE_ENABLED)
    target_link_libraries(hce-module PUBLIC hce-core)
endif()
if(HCE_NETWORK_ENABLED AND HCE_CORE_ENABLED)
    target_link_libraries(hce-network PUBLIC hce-core)
endif()
if(HCE_SHAREDMEMORY_ENABLED AND HCE_CORE_ENABLED AND HCE_NETWORK_ENABLED)
    target_link_libraries(hce-sharedmemory PUBLIC hce-core hce-network)
endif()

# Apply the shared/static setting
if(HCE_CORE_ENABLED)
    set_target_properties(hce-core PROPERTIES
        POSITION_INDEPENDENT_CODE ON  # Ensure PIC for shared builds
    )
endif()
if(HCE_MODULE_ENABLED)
    set_target_properties(hce-module PROPERTIES
        POSITION_INDEPENDENT_CODE ON  # Ensure PIC for shared builds
    )
endif()
if(HCE_NETWORK_ENABLED)
    set_target_properties(hce-network PROPERTIES
        POSITION_INDEPENDENT_CODE ON  # Ensure PIC for shared builds
    )
endif()
if(HCE_SHAREDMEMORY_ENABLED)
    set_target_properties(hce-sharedmemory PROPERTIES
        POSITION_INDEPENDENT_CODE ON  # Ensure PIC for shared builds
    )
endif()

if(HCE_CORE_ENABLED)
    add_library(hce::core ALIAS hce-core)
endif()
if(HCE_MODULE_ENABLED)
    add_library(hce::module ALIAS hce-module)
endif()
if(HCE_NETWORK_ENABLED)
    add_library(hce::network ALIAS hce-network)
endif()
if(HCE_SHAREDMEMORY_ENABLED)
    add_library(hce::sharedmemory ALIAS hce-sharedmemory)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(STD_LIB "stdc++")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(STD_LIB "stdc++")
endif()

if(HCE_CORE_ENABLED)
    target_link_libraries(hce-core PRIVATE ${STD_LIB})
    target_include_directories(hce-core PUBLIC ${HCE_INCLUDE_DIR} ${LOGURU_DIR})
    target_compile_definitions(hce-core PRIVATE ${HCE_COMPILE_DEFINES})
endif()
if(HCE_MODULE_ENABLED)
    target_link_libraries(hce-module PRIVATE ${STD_LIB})
    target_include_directories(hce-module PUBLIC ${HCE_INCLUDE_DIR} ${LOGURU_DIR})
    target_compile_definitions(hce-module PRIVATE ${HCE_COMPILE_DEFINES})
endif()
if(HCE_NETWORK_ENABLED)
    target_link_libraries(hce-network PRIVATE ${STD_LIB})
    target_include_directories(hce-network PUBLIC ${HCE_INCLUDE_DIR} ${LOGURU_DIR})
    target_compile_definitions(hce-network PRIVATE ${HCE_COMPILE_DEFINES})
endif()
if(HCE_SHAREDMEMORY_ENABLED)
    target_link_libraries(hce-sharedmemory PRIVATE ${STD_LIB})
    target_include_directories(hce-sharedmemory PUBLIC ${HCE_INCLUDE_DIR} ${LOGURU_DIR})
    target_compile_definitions(hce-sharedmemory PRIVATE ${HCE_COMPILE_DEFINES})
endif()

SplitOnWhitespace("${HCE_CORE_HEADER_FILES}" PRETTY_HCE_CORE_HEADER_FILES)
SplitOnWhitespace("${HCE_MODULE_HEADER_FILES}" PRETTY_HCE_MODULE_HEADER_FILES)
SplitOnWhitespace("${HCE_NETWORK_HEADER_FILES}" PRETTY_HCE_NETWORK_HEADER_FILES)
SplitOnWhitespace("${HCE_SHAREDMEMORY_HEADER_FILES}" PRETTY_HCE_SHARED_MEMORY_HEADER_FILES)
SplitOnWhitespace("${HCE_CORE_SOURCE_FILES}" PRETTY_HCE_CORE_SOURCE_FILES)
SplitOnWhitespace("${HCE_MODULE_SOURCE_FILES}" PRETTY_HCE_MODULE_SOURCE_FILES)
SplitOnWhitespace("${HCE_NETWORK_SOURCE_FILES}" PRETTY_HCE_NETWORK_SOURCE_FILES)
SplitOnWhitespace("${HCE_SHAREDMEMORY_SOURCE_FILES}" PRETTY_HCE_SHAREDMEMORY_SOURCE_FILES)
SplitOnWhitespace("${HCE_COMPILE_DEFINES}" PRETTY_HCE_COMPILE_DEFINES)

message("-- HCE LIBRARY -- ")
message("CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}")
message("CMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS}")
message("BUILD_SHARED_LIBS=${BUILD_SHARED_LIBS}")
message("TIME_SENSITIVE_TESTS_ENABLED=${TIME_SENSITIVE_TESTS_ENABLED}")
message("HCE_TARGET_ENVIRONMENT=${HCE_TARGET_ENVIRONMENT}")
message("HCE_CORE_ENABLED=${HCE_CORE_ENABLED}")
message("HCE_NETWORK_ENABLED=${HCE_NETWORK_ENABLED}")
message("HCE_MODULE_ENABLED=${HCE_MODULE_ENABLED}")
message("HCE_SHAREDMEMORY_ENABLED=${HCE_SHAREDMEMORY_ENABLED}")

if(HCE_CORE_ENABLED)
    message("-- HCE CORE LIBRARY HEADERS -- ")

    foreach(item IN LISTS PRETTY_HCE_CORE_HEADER_FILES)
        message("${item}")
    endforeach()

    message("-- HCE CORE LIBRARY SOURCES -- ")

    foreach(item IN LISTS PRETTY_HCE_CORE_SOURCE_FILES)
        message("${item}")
    endforeach()
endif()

if(HCE_MODULE_ENABLED)
    message("-- HCE MODULE LIBRARY HEADERS -- ")

    foreach(item IN LISTS PRETTY_HCE_MODULE_HEADER_FILES)
        message("${item}")
    endforeach()

    message("-- HCE MODULE LIBRARY SOURCES -- ")

    foreach(item IN LISTS PRETTY_HCE_MODULE_SOURCE_FILES)
        message("${item}")
    endforeach()
endif()

if(HCE_NETWORK_ENABLED)
    message("-- HCE NETWORK LIBRARY HEADERS -- ")

    foreach(item IN LISTS PRETTY_HCE_NETWORK_HEADER_FILES)
        message("${item}")
    endforeach()

    message("-- HCE NETWORK LIBRARY SOURCES -- ")

    foreach(item IN LISTS PRETTY_HCE_NETWORK_SOURCE_FILES)
        message("${item}")
    endforeach()
endif()

if(HCE_SHAREDMEMORY_ENABLED)
    message("-- HCE SHAREDMEMORY LIBRARY HEADERS -- ")

    foreach(item IN LISTS PRETTY_HCE_SHAREDMEMORY_HEADER_FILES)
        message("${item}")
    endforeach()

    message("-- HCE SHAREDMEMORY LIBRARY SOURCES -- ")

    foreach(item IN LISTS PRETTY_HCE_SHAREDMEMORY_SOURCE_FILES)
        message("${item}")
    endforeach()
endif()

message("-- HCE LIBRARY COMPILE DEFINES -- ")

foreach(item IN LISTS PRETTY_HCE_COMPILE_DEFINES)
    message("${item}")
endforeach()

# hce c shim libraries
set(HCEC_CORE_HEADER_FILES 
    ${HCE_INCLUDE_DIR}/hcec/hcec-detail.hpp
    ${HCE_INCLUDE_DIR}/hcec/hcec-core.h
)

set(HCEC_CORE_SOURCE_FILES 
    ${HCE_SOURCE_DIR}/hcec/hcec-detail.cpp 
    ${HCE_SOURCE_DIR}/hcec/hcec-core.cpp 
)

set(HCEC_MODULE_HEADER_FILES 
    ${HCE_INCLUDE_DIR}/hcec/hcec-module.h
)

set(HCEC_MODULE_SOURCE_FILES 
    ${HCE_SOURCE_DIR}/hcec/hcec-module.cpp 
)

set(HCEC_NETWORK_HEADER_FILES 
    ${HCE_INCLUDE_DIR}/hcec/hcec-network.h
)

set(HCEC_NETWORK_SOURCE_FILES 
    ${HCE_SOURCE_DIR}/hcec/hcec-network.cpp 
)

set(HCEC_SHAREDMEMORY_HEADER_FILES 
    ${HCE_INCLUDE_DIR}/hcec/hcec-sharedmemory.h
)

set(HCEC_SHAREDMEMORY_SOURCE_FILES 
    ${HCE_SOURCE_DIR}/hcec/hcec-sharedmemory.cpp 
)

if(HCE_CORE_ENABLED)
    add_library(hcec-core ${HCE_LIB_TYPE} ${HCEC_CORE_HEADER_FILES} ${HCEC_CORE_SOURCE_FILES})
    target_link_libraries(hcec-core PUBLIC hce-core)
    add_library(hcec::core ALIAS hcec-core)
endif()
if(HCE_MODULE_ENABLED AND HCE_CORE_ENABLED)
    add_library(hcec-module ${HCE_LIB_TYPE} ${HCEC_MODULE_HEADER_FILES} ${HCEC_MODULE_SOURCE_FILES})
    target_link_libraries(hcec-module PUBLIC hcec-core hce-module)
    add_library(hcec::module ALIAS hcec-module)
endif()
if(HCE_NETWORK_ENABLED AND HCE_CORE_ENABLED)
    add_library(hcec-network ${HCE_LIB_TYPE} ${HCEC_CORE_NETWORK_FILES} ${HCEC_NETWORK_SOURCE_FILES})
    target_link_libraries(hcec-network PUBLIC hcec-core hce-network)
    add_library(hcec::network ALIAS hcec-network)
endif()
if(HCE_SHAREDMEMORY_ENABLED AND HCE_NETWORK_ENABLED AND HCE_CORE_ENABLED)
    add_library(hcec-sharedmemory ${HCE_LIB_TYPE} ${HCEC_SHAREDMEMORY_HEADER_FILES} ${HCEC_SHAREDMEMORY_SOURCE_FILES})
    target_link_libraries(hcec-sharedmemory PUBLIC hcec-network hce-sharedmemory)
    add_library(hcec::sharedmemory ALIAS hcec-sharedmemory)
endif()

add_subdirectory(tst EXCLUDE_FROM_ALL)
add_subdirectory(ex EXCLUDE_FROM_ALL) 
add_subdirectory(util EXCLUDE_FROM_ALL)

# Override defaults for WASM (Emscripten)
if(EMSCRIPTEN)
    if(HCE_CORE_ENABLED)
        target_compile_options(hce-core PUBLIC -pthread)
        target_link_options(hce-core INTERFACE
            -pthread
            "SHELL:-sALLOW_MEMORY_GROWTH=1"
            "SHELL:-sPTHREAD_POOL_SIZE_STRICT=0"
            "SHELL:-sPROXY_TO_PTHREAD=1"
        )
    endif()
    if(HCE_NETWORK_ENABLED)
        target_link_options(hce-network INTERFACE
            "SHELL:-sNODERAWSOCKETS=1"
        )
    endif()
    message(STATUS "Emscripten WASM build with pthreads enabled")
endif()
