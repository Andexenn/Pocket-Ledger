cmake_minimum_required(VERSION 3.20)

project(PocketLedger
    VERSION 0.1.0
    DESCRIPTION "C++17 ledger core with optional HTTP, SQLite and SIP adapters"
    LANGUAGES CXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(BUILD_HTTP "Build the Drogon HTTP adapter when available" ON)
option(BUILD_NET "Build the Boost.Asio Mini-SIP server when available" ON)
option(BUILD_SQLITE "Build the SQLite3 store when available" ON)
option(BUILD_TESTS "Build the unit test executables" ON)
option(BUILD_BENCH "Build the benchmark executable" ON)
option(ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ENABLE_TSAN "Enable ThreadSanitizer" OFF)

find_package(Threads REQUIRED)

add_library(pocketledger_options INTERFACE)
target_compile_features(pocketledger_options INTERFACE cxx_std_17)

if(MSVC)
    target_compile_options(pocketledger_options INTERFACE /W4 /permissive-)
else()
    target_compile_options(pocketledger_options INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wshadow
    )
endif()

if(ENABLE_ASAN AND ENABLE_TSAN)
    message(FATAL_ERROR "ENABLE_ASAN and ENABLE_TSAN are mutually exclusive")
endif()

set(POCKETLEDGER_SANITIZERS)
if(ENABLE_ASAN)
    list(APPEND POCKETLEDGER_SANITIZERS address undefined)
endif()
if(ENABLE_TSAN)
    list(APPEND POCKETLEDGER_SANITIZERS thread)
endif()

if(POCKETLEDGER_SANITIZERS)
    if(MSVC)
        message(STATUS "Sanitizer presets are configured for GCC/Clang only")
    else()
        string(JOIN "," POCKETLEDGER_SANITIZER_FLAGS ${POCKETLEDGER_SANITIZERS})
        target_compile_options(pocketledger_options INTERFACE
            -fsanitize=${POCKETLEDGER_SANITIZER_FLAGS}
            -fno-omit-frame-pointer
        )
        target_link_options(pocketledger_options INTERFACE
            -fsanitize=${POCKETLEDGER_SANITIZER_FLAGS}
        )
    endif()
endif()

add_library(pocketledger_core STATIC
    src/app/ledger_service.cpp
    src/concurrency/concurrency.cpp
    src/core/aggregator.cpp
    src/core/instrumentation.cpp
    src/core/transaction_index.cpp
    src/store/store.cpp
)
target_link_libraries(pocketledger_core
    PUBLIC
        pocketledger_options
        Threads::Threads
)
target_include_directories(pocketledger_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

add_library(pocketledger_sip STATIC
    src/sip/message.cpp
    src/sip/session.cpp
)
target_link_libraries(pocketledger_sip PUBLIC pocketledger_core)
target_include_directories(pocketledger_sip
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

if(BUILD_HTTP)
    find_package(Drogon QUIET)
    if(Drogon_FOUND)
        add_library(pocketledger_http STATIC
            src/http/codec.cpp
            src/http/controllers/api.cpp
            src/http/envelope.cpp
            src/http/plugin.cpp
        )
        target_link_libraries(pocketledger_http
            PUBLIC
                pocketledger_core
                Drogon::Drogon
        )
        target_include_directories(pocketledger_http
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        )

        add_executable(pocketledger_app src/main.cpp)
        target_link_libraries(pocketledger_app PRIVATE pocketledger_http)
        set_target_properties(pocketledger_http pocketledger_app PROPERTIES
            CXX_STANDARD 17
            CXX_STANDARD_REQUIRED ON
        )
        if(NOT MSVC)
            target_link_options(pocketledger_app PRIVATE
                "LINKER:--whole-archive"
                "$<TARGET_FILE:pocketledger_http>"
                "LINKER:--no-whole-archive"
            )
        endif()
        configure_file(config.json ${CMAKE_CURRENT_BINARY_DIR}/config.json COPYONLY)
    else()
        message(STATUS "Drogon not found; skipping pocketledger_http")
    endif()
endif()

if(BUILD_NET)
    find_package(Boost QUIET CONFIG)
    if(Boost_FOUND)
        add_executable(pocketledger_asio
            src/net/sip_main.cpp
            src/net/sip_server.cpp
        )
        target_link_libraries(pocketledger_asio
            PRIVATE
                pocketledger_sip
                Threads::Threads
        )
        if(TARGET Boost::asio)
            target_link_libraries(pocketledger_asio PRIVATE Boost::asio)
        elseif(TARGET Boost::boost)
            target_link_libraries(pocketledger_asio PRIVATE Boost::boost)
        endif()
    else()
        message(STATUS "Boost not found; skipping pocketledger_asio")
    endif()
endif()

if(BUILD_SQLITE)
    find_package(SQLite3 QUIET)
    if(SQLite3_FOUND)
        message(STATUS "SQLite3 found; pocketledger_sqlite lands in session 3")
    else()
        message(STATUS "SQLite3 not found; skipping pocketledger_sqlite")
    endif()
endif()

include(CTest)

if(BUILD_TESTS)
    find_package(GTest QUIET)
    if(NOT GTest_FOUND)
        include(FetchContent)
        set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        FetchContent_Declare(googletest
            URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.tar.gz
            URL_HASH SHA256=7b42b4d6ed48810c5362c265a17faebe90dc2373c885e5216439d37927f02926
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(googletest)
    endif()

    add_executable(pocketledger_tests
        tests/test_aggregator.cpp
        tests/test_concepts.cpp
        tests/test_concepts_extra.cpp
        tests/test_concurrency.cpp
        tests/test_core.cpp
        tests/test_hash_table.cpp
        tests/test_instrumentation.cpp
    )
    target_link_libraries(pocketledger_tests
        PRIVATE
            pocketledger_core
            GTest::gtest_main
    )
    if(BUILD_TESTING)
        include(GoogleTest)
        gtest_discover_tests(pocketledger_tests)
    endif()

    add_executable(pocketledger_sip_tests
        tests/test_sip.cpp
        tests/test_sip_session.cpp
    )
    target_link_libraries(pocketledger_sip_tests
        PRIVATE
            pocketledger_sip
            GTest::gtest_main
    )
    if(BUILD_TESTING)
        gtest_discover_tests(pocketledger_sip_tests)
    endif()
endif()

if(BUILD_BENCH)
    add_executable(pocketledger_bench src/bench/main.cpp)
    target_link_libraries(pocketledger_bench PRIVATE pocketledger_core)
endif()

if(BUILD_TESTS)
    add_executable(pocketledger_gdb_demo debug/gdb_demo.cpp)
    target_link_libraries(pocketledger_gdb_demo PRIVATE pocketledger_core)
    if(NOT MSVC)
        target_compile_options(pocketledger_gdb_demo PRIVATE -g)
    endif()
    if(BUILD_TESTING)
        add_test(NAME pocketledger_gdb_clean
                 COMMAND pocketledger_gdb_demo --clean)
    endif()
endif()

include(GNUInstallDirs)
install(TARGETS pocketledger_options pocketledger_core
    EXPORT PocketLedgerTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT PocketLedgerTargets
    FILE PocketLedgerTargets.cmake
    NAMESPACE pocketledger::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/PocketLedger
)
