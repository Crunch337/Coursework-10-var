cmake_minimum_required(VERSION 3.16)

project(StoreInventorySimulation
    VERSION 1.0.0
    DESCRIPTION "Курсовая работа: исследование способов пополнения товарных запасов магазина"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(STORESIM_BUILD_TESTS "Добавить CTest-проверку встроенных тестов" ON)
option(STORESIM_MACOS_UNIVERSAL
    "Собрать универсальный исполняемый файл для macOS (x86_64 + arm64)"
    OFF)

add_executable(store_sim
    main.cpp
    store_sim.cpp
)
target_include_directories(store_sim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

if (MSVC)
    target_compile_options(store_sim PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(store_sim PRIVATE -Wall -Wextra -Wpedantic)
endif()

set_target_properties(store_sim PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO ${CMAKE_BINARY_DIR}/bin
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL ${CMAKE_BINARY_DIR}/bin
)

if (APPLE AND STORESIM_MACOS_UNIVERSAL)
    set_target_properties(store_sim PROPERTIES
        OSX_ARCHITECTURES "arm64;x86_64"
    )
elseif (STORESIM_MACOS_UNIVERSAL AND NOT APPLE)
    message(WARNING "STORESIM_MACOS_UNIVERSAL предназначена только для сборки под macOS")
endif()

if (STORESIM_BUILD_TESTS)
    enable_testing()
    add_test(NAME storesim_tests COMMAND store_sim --test)
endif()
