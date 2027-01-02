cmake_minimum_required(VERSION 3.28)

project(SoupWsClient)

if(WIN32)
    if(NOT DEFINED GSTREAMER_ROOT)
        message(FATAL_ERROR "GSTREAMER_ROOT variable is not defined")
    endif()

    set(LIBSOUP_INCLUDE_DIRS
        "${GSTREAMER_ROOT}/include/libsoup-3.0/"
    )
    set(LIBSOUP_LDFLAGS
        -l"${GSTREAMER_ROOT}/lib/soup-3.0.lib"
    )
else()
    pkg_search_module(LIBSOUP REQUIRED libsoup-3.0)
endif()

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
