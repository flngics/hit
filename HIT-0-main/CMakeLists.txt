cmake_minimum_required(VERSION 3.20)
project(HospitalCoreSystem LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/utf-8)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

file(GLOB_RECURSE HOSPITAL_SOURCES CONFIGURE_DEPENDS
    "src/*.cpp"
)
list(REMOVE_ITEM HOSPITAL_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/app/main.cpp")

add_library(hospital_core ${HOSPITAL_SOURCES})
target_include_directories(hospital_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_executable(hospital_console src/app/main.cpp)
target_link_libraries(hospital_console PRIVATE hospital_core)

enable_testing()

add_executable(inpatient_capacity_test tests/inpatient_capacity_test.cpp)
target_link_libraries(inpatient_capacity_test PRIVATE hospital_core)
add_test(NAME inpatient_capacity_test COMMAND inpatient_capacity_test)

add_executable(registration_emergency_rules_test tests/registration_emergency_rules_test.cpp)
target_link_libraries(registration_emergency_rules_test PRIVATE hospital_core)
add_test(NAME registration_emergency_rules_test COMMAND registration_emergency_rules_test)
