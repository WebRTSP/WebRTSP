cmake_minimum_required(VERSION 3.28)

project(SoupWsClient)

add_library(${PROJECT_NAME} STATIC
    Log.h
    Log.cpp
    SoupWsClient.h
    SoupWsClient.cpp
)

target_include_directories(${PROJECT_NAME}
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../
        ${GLIB_INCLUDE_DIRS}
        ${LIBSOUP_INCLUDE_DIRS}
)

target_link_libraries(${PROJECT_NAME}
    ${GLIB_LDFLAGS}
    ${LIBSOUP_LDFLAGS}
    Helpers
    CxxPtr
)
