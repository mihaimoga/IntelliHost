cmake_minimum_required(VERSION 3.25)
project(IntelliHostServer LANGUAGES CXX)

set(INTELLIHOST_SOURCES
        IntelliHost.cpp
        ../Client/SocketSTL.cpp
        ../Client/SocketSSL.cpp
        ../Client/tinyxml2.cpp
        ../Client/SHA256.cpp
        IntelliData.cpp
)

add_executable(IntelliHostServer ${INTELLIHOST_SOURCES})

target_compile_features(IntelliHostServer PRIVATE cxx_std_26)

find_package(Threads REQUIRED)

find_package(OpenSSL REQUIRED)

find_path(MYSQL_INCLUDE_DIR mysql.h PATH_SUFFIXES mysql mariadb)
find_library(MYSQL_LIBRARY NAMES mysqlclient mariadbclient libmysql)

target_include_directories(IntelliHostServer PRIVATE ${MYSQL_INCLUDE_DIR})

if(WIN32)
    target_link_libraries(IntelliHostServer PRIVATE Threads::Threads OpenSSL::SSL OpenSSL::Crypto ${MYSQL_LIBRARY} ws2_32 secur32)
else ()
    target_link_libraries(IntelliHostServer PRIVATE Threads::Threads OpenSSL::SSL OpenSSL::Crypto ${MYSQL_LIBRARY})
endif()

target_compile_options(IntelliHostServer PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Wconversion>
)

configure_file(
        IntelliHost.xml
        IntelliHost.xml
        COPYONLY
)
