cmake_minimum_required(VERSION 3.22)
project(J73-native VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W4 /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()
if(MINGW)
  # the compiler and the programs it builds run without the DLLs of the tool chain
  add_link_options(-static)
endif()

# The compools of the system library become string constants of the compiler.
set(J73_LIBRARY_NAMES J73IO J73BUS)
set(J73_LIBRARY_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/system_library_data.cpp")
set(J73_LIBRARY_FILES "")
foreach(name ${J73_LIBRARY_NAMES})
  list(APPEND J73_LIBRARY_FILES "${CMAKE_CURRENT_SOURCE_DIR}/lib/${name}.jov")
endforeach()
add_custom_command(
  OUTPUT "${J73_LIBRARY_SOURCE}"
  COMMAND ${CMAKE_COMMAND} -DOUT=${J73_LIBRARY_SOURCE} -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/lib
          "-DNAMES=${J73_LIBRARY_NAMES}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake"
  DEPENDS ${J73_LIBRARY_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed.cmake"
  VERBATIM)

add_library(j73front STATIC
  src/support/source.cpp
  src/support/bignum.cpp
  src/lex/token.cpp
  src/lex/lexer.cpp
  src/pre/token_stream.cpp
  src/ast/ast.cpp
  src/parse/parser.cpp
  src/parse/front_end.cpp
  src/parse/system_library.cpp
  src/sema/model.cpp
  src/sema/machine.cpp
  src/sema/directives.cpp
  src/sema/analyzer.cpp
  src/sema/declarations.cpp
  src/sema/layout.cpp
  src/sema/overlays.cpp
  src/sema/preset_overlaps.cpp
  src/sema/parameters.cpp
  src/sema/statements.cpp
  src/sema/formulas.cpp
  src/lower/lower.cpp
  src/emit_c/emit_c.cpp
  "${J73_LIBRARY_SOURCE}")
target_include_directories(j73front PUBLIC src)

# The run-time library that the programs are linked with; j73n finds it and its header next to itself.
add_library(j73rt STATIC
  runtime/rt.cpp
  runtime/io.cpp
  runtime/bus.cpp
  runtime/numbers.cpp
  runtime/storage.cpp
  runtime/sys.cpp
  src/support/bignum.cpp)
target_include_directories(j73rt PRIVATE src runtime)
set_target_properties(j73rt PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_custom_command(TARGET j73rt POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_CURRENT_SOURCE_DIR}/runtime/j73rt.h" "${CMAKE_BINARY_DIR}/j73rt.h"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_CURRENT_SOURCE_DIR}/runtime/j73bus.h" "${CMAKE_BINARY_DIR}/j73bus.h")

add_executable(j73n src/driver/main.cpp src/driver/platform.cpp)
add_dependencies(j73n j73rt)
target_link_libraries(j73n PRIVATE j73front)
target_compile_definitions(j73n PRIVATE J73N_VERSION="${PROJECT_VERSION}")

enable_testing()

add_executable(bignum_test tests/unit/bignum_test.cpp)
target_link_libraries(bignum_test PRIVATE j73front)
add_test(NAME bignum COMMAND bignum_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/data/bignum.txt")

# The command line: options that j73n does not know or must not pass on, and one that reaches the
# C compiler, which names the processor it does not know.
set(J73_CLI_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/tests/programs/Table_shared_bits/src.jov")
function(j73_cli_test name expected)
  add_test(NAME cli_${name} COMMAND j73n compile -o cli_test_program ${ARGN} "${J73_CLI_SOURCE}")
  set_tests_properties(cli_${name} PROPERTIES PASS_REGULAR_EXPRESSION "${expected}")
endfunction()
j73_cli_test(unknown_level "unknown option -Ofast" -Ofast)
j73_cli_test(unknown_option "unknown option -ffast-math" -ffast-math)
j73_cli_test(no_processor "not the name of a processor" --march "x -ffast-math")
j73_cli_test(processor_passed "no-such-cpu.*reported errors" -O3 --march no-such-cpu --cc ${CMAKE_CXX_COMPILER})
