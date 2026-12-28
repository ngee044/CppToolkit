include_guard(DIRECTORY)

if(TARGET Boost::headers AND Boost_VERSION_STRING AND Boost_VERSION_STRING VERSION_LESS 1.93.0)
    message(FATAL_ERROR "CppToolkit requires Boost 1.93.0 or newer. The parent project already loaded Boost ${Boost_VERSION_STRING}.")
endif()

if(NOT (TARGET Boost::asio_core AND TARGET Boost::dll_std_fs AND TARGET Boost::json AND TARGET Boost::nowide))
    # A partial installation can define imported targets even when lookup fails.
    if(NOT FETCHCONTENT_SOURCE_DIR_BOOST OR TARGET Boost::headers)
        find_package(Boost 1.93.0 CONFIG QUIET COMPONENTS asio_core dll_std_fs json nowide)
    endif()
    if(NOT TARGET Boost::headers AND (FETCHCONTENT_SOURCE_DIR_BOOST OR NOT Boost_FOUND))
        # The vcpkg Boost ports may lag the upstream CMake release.
        include(FetchContent)
        if(POLICY CMP0135)
            cmake_policy(SET CMP0135 NEW)
        endif()
        set(BOOST_INCLUDE_LIBRARIES asio dll json nowide)
        if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
            # build.sh recreates the build tree. Keep the verified archive across clean builds.
            set(_cpptk_download_dir DOWNLOAD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.cache/downloads")
        endif()
        FetchContent_Declare(Boost
            URL https://github.com/boostorg/boost/releases/download/boost-1.93.0/boost-1.93.0-cmake.tar.xz
            URL_HASH SHA256=86e28244650fe9204838a7e74fd08e3a31ba4913cafe9cd9e4da30fa192646e5
            ${_cpptk_download_dir}
        )
        FetchContent_MakeAvailable(Boost)
        if(boost_SOURCE_DIR)
            set_property(DIRECTORY "${boost_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
        endif()
        unset(_cpptk_download_dir)
    endif()
endif()

# Some package configs report Boost_FOUND even when individual components are missing.
foreach(_component IN ITEMS asio_core dll_std_fs json nowide)
    if(NOT TARGET Boost::${_component})
        message(FATAL_ERROR "Boost::${_component} is missing. Provide one complete Boost 1.93.0+ installation with asio_core, dll_std_fs, json and nowide.")
    endif()
endforeach()
