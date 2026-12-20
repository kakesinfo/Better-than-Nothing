cmake_minimum_required(VERSION 3.16)

project(bc7enc C)

add_library(${PROJECT_NAME} STATIC
    "bc7enc.c"
    "bc7enc.h"
    "rgbcx.h"
    "rgbcx_table4.h"
)

target_include_directories(${PROJECT_NAME} PUBLIC ".")

set_target_properties(${PROJECT_NAME} PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)
