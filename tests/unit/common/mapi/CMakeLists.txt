foreach(option has_indx has_nozzle_cleaner has_wastebin)
  string(TOUPPER ${option} macro)
  file(
    GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/stub/option/${option}.h"
    CONTENT "#pragma once\n#define ${macro}() 1\n"
    )
endforeach()
foreach(option has_toolchanger has_nozzle_cleaner_lite has_wastebin_fill_tracking)
  string(TOUPPER ${option} macro)
  file(
    GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/stub/option/${option}.h"
    CONTENT "#pragma once\n#define ${macro}() 0\n"
    )
endforeach()

foreach(variant coreone other debug)
  set(target parking_${variant}_tests)
  add_executable(
    ${target} ${CMAKE_SOURCE_DIR}/src/common/mapi/parking.cpp parking_tests.cpp
              cleaner_limits_tests.cpp
    )
  target_include_directories(
    ${target} BEFORE PRIVATE stub "${CMAKE_CURRENT_BINARY_DIR}/stub" ${CMAKE_SOURCE_DIR}/src/common
                             ${CMAKE_SOURCE_DIR}/lib/Marlin/Marlin/src ${CMAKE_SOURCE_DIR}/src
    )
  target_link_libraries(${target} buddy_utils raii)
  if(variant STREQUAL other)
    target_compile_definitions(${target} PRIVATE TEST_COREONE=0)
  else()
    target_compile_definitions(${target} PRIVATE TEST_COREONE=1)
  endif()
  if(variant STREQUAL debug)
    target_compile_definitions(${target} PRIVATE _DEBUG)
  endif()
  add_catch_test(${target})
endforeach()
