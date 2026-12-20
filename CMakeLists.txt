cmake_minimum_required(VERSION 3.16)
project(MoveRelay LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
if(MSVC)
 add_compile_options(/utf-8 /W4)
endif()

find_package(Qt5 5.14 REQUIRED COMPONENTS Widgets Network Sql WebSockets)

option(MOVERELAY_ENABLE_AUTH "Build Argon2id password hashing and session support" ON)
if(MOVERELAY_ENABLE_AUTH)
  if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
  endif()
  include(FetchContent)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(argon2
    URL https://codeload.github.com/P-H-C/phc-winner-argon2/zip/f57e61e19229e23c4445b85494dbf7c07de721cb
    URL_HASH SHA256=8ef5ee0b45e69d6ddcf5e91d79c8227c0f3da1803a0eadb4a865a56ae38e88ef)
  FetchContent_MakeAvailable(argon2)
  add_library(argon2 STATIC
    "${argon2_SOURCE_DIR}/src/argon2.c"
    "${argon2_SOURCE_DIR}/src/core.c"
    "${argon2_SOURCE_DIR}/src/blake2/blake2b.c"
    "${argon2_SOURCE_DIR}/src/thread.c"
    "${argon2_SOURCE_DIR}/src/encoding.c"
    "${argon2_SOURCE_DIR}/src/ref.c")
  target_include_directories(argon2 PUBLIC "${argon2_SOURCE_DIR}/include"
                                    PRIVATE "${argon2_SOURCE_DIR}/src")
  if(MSVC)
    target_compile_options(argon2 PRIVATE /W3)
  endif()
  add_library(password_hasher STATIC src/infrastructure/PasswordHasher.cpp)
  target_include_directories(password_hasher
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${argon2_SOURCE_DIR}/include")
  target_link_libraries(password_hasher PUBLIC Qt5::Core argon2)
  add_executable(test_password_hash tests/smoke/password_smoke.cpp)
  target_link_libraries(test_password_hash PRIVATE password_hasher)
endif()
add_library(dispatch src/domain/dispatch.cpp)
target_include_directories(dispatch PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(dispatch PUBLIC Qt5::Core)
add_executable(relayd EXCLUDE_FROM_ALL src/demo/server.cpp)
target_link_libraries(relayd PRIVATE dispatch Qt5::Network Qt5::Sql)
add_executable(MoveRelay WIN32 src/desktop/main.cpp)
target_link_libraries(MoveRelay PRIVATE dispatch Qt5::Widgets Qt5::Network Qt5::WebSockets)
add_executable(test_dispatch tests/unit/dispatch_tests.cpp)
target_link_libraries(test_dispatch PRIVATE dispatch)
enable_testing()
add_test(NAME dispatch COMMAND test_dispatch)

set(MOVERELAY_MYSQL_ROOT "" CACHE PATH "MySQL installation prefix containing include and lib")
find_path(MOVERELAY_MYSQL_INCLUDE_DIR mysql.h
  HINTS "${MOVERELAY_MYSQL_ROOT}" "$ENV{MOVERELAY_MYSQL_ROOT}"
  PATH_SUFFIXES include)
find_library(MOVERELAY_MYSQL_LIBRARY NAMES libmysql mysqlclient
  HINTS "${MOVERELAY_MYSQL_ROOT}" "$ENV{MOVERELAY_MYSQL_ROOT}"
  PATH_SUFFIXES lib)
if(MOVERELAY_MYSQL_INCLUDE_DIR AND MOVERELAY_MYSQL_LIBRARY)
  add_library(mysql_client STATIC
    src/infrastructure/MySqlConnection.cpp)
  target_include_directories(mysql_client
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${MOVERELAY_MYSQL_INCLUDE_DIR}")
  target_link_libraries(mysql_client PUBLIC Qt5::Core "${MOVERELAY_MYSQL_LIBRARY}")
  add_library(mysql_booking STATIC src/repository/MySqlBookingRepository.cpp)
  target_include_directories(mysql_booking PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(mysql_booking PUBLIC mysql_client dispatch)
  if(TARGET password_hasher)
    target_compile_definitions(mysql_booking PRIVATE MOVERELAY_WITH_AUTH=1)
    target_link_libraries(mysql_booking PUBLIC password_hasher)
  endif()
  add_library(booking_application STATIC src/application/BookingExecutor.cpp)
  target_include_directories(booking_application PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(booking_application PUBLIC mysql_booking)
  add_executable(test_mysql_connection tests/smoke/mysql_smoke.cpp)
  target_link_libraries(test_mysql_connection PRIVATE mysql_client)
  add_executable(test_mysql_booking tests/smoke/mysql_booking_smoke.cpp)
  target_link_libraries(test_mysql_booking PRIVATE booking_application)
  add_executable(relayd_mysql src/transport/relayd_mysql.cpp)
  target_sources(relayd_mysql PRIVATE src/transport/HttpServer.cpp src/transport/WsServer.cpp)
  target_link_libraries(relayd_mysql PRIVATE booking_application Qt5::Network Qt5::WebSockets)
  if(WIN32)
    if(NOT MOVERELAY_MYSQL_ROOT)
      get_filename_component(MOVERELAY_MYSQL_ROOT "${MOVERELAY_MYSQL_INCLUDE_DIR}/.." ABSOLUTE)
    endif()
    foreach(target IN ITEMS test_mysql_connection test_mysql_booking relayd_mysql)
      foreach(runtime IN ITEMS lib/libmysql.dll bin/libssl-1_1-x64.dll bin/libcrypto-1_1-x64.dll)
        if(EXISTS "${MOVERELAY_MYSQL_ROOT}/${runtime}")
          add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${MOVERELAY_MYSQL_ROOT}/${runtime}" $<TARGET_FILE_DIR:${target}>)
        endif()
      endforeach()
    endforeach()
  endif()
else()
  message(STATUS "MySQL C API not found; SQLite demo remains available and MySQL targets are skipped")
endif()

option(MOVERELAY_ENABLE_REDIS "Build the hiredis client and Redis checks" ON)
if(MOVERELAY_ENABLE_REDIS)
  if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
  endif()
  include(FetchContent)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(ENABLE_SSL OFF CACHE BOOL "" FORCE)
  set(DISABLE_TESTS ON CACHE BOOL "" FORCE)
  set(ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(hiredis
    URL https://codeload.github.com/redis/hiredis/zip/refs/tags/v1.5.1
    URL_HASH SHA256=4cd42f3049f9f66c214e1fe21916504d4263477dcd273e6767ddfb26cf80697e)
  FetchContent_MakeAvailable(hiredis)
  if(MSVC)
    target_compile_options(hiredis PRIVATE /W3)
  endif()
  add_library(redis_client STATIC src/infrastructure/RedisClient.cpp)
  if(MSVC)
    target_compile_options(redis_client PRIVATE /W3)
  endif()
  target_include_directories(redis_client PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_link_libraries(redis_client PUBLIC Qt5::Core hiredis)
  add_executable(test_redis_connection tests/smoke/redis_smoke.cpp)
  target_link_libraries(test_redis_connection PRIVATE redis_client)
  if(TARGET booking_application)
    target_sources(booking_application PRIVATE src/application/InventoryCache.cpp)
    target_compile_definitions(booking_application PRIVATE MOVERELAY_WITH_REDIS=1)
    target_link_libraries(booking_application PUBLIC redis_client)
  endif()
endif()
