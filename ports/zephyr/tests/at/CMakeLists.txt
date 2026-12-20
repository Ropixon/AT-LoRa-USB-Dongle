cmake_minimum_required(VERSION 3.22)
project(at_parser_contract C)

get_filename_component(FW_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
add_executable(at_parser_contract
    at_parser_contract.c
    "${FW_ROOT}/Modules/ATInterface/AT_cmd.c"
)
target_compile_features(at_parser_contract PRIVATE c_std_11)
target_compile_definitions(at_parser_contract PRIVATE __ZEPHYR__)
target_include_directories(at_parser_contract PRIVATE
    stubs
    "${FW_ROOT}/ports/zephyr/include"
    "${FW_ROOT}/Modules/ATInterface"
    "${FW_ROOT}/Modules/NVMA"
)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(at_parser_contract PRIVATE -Wall -Wextra -Werror)
endif()

enable_testing()
add_test(NAME at_parser_contract COMMAND at_parser_contract)
