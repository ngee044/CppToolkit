cmake_minimum_required(VERSION 3.20)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED TRUE)

set(LIBRARY_NAME Utilities)
project(${LIBRARY_NAME} VERSION 1.0.0.0)

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
	set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

set(HEADER_FILES
	ArgumentParser.h
	Combiner.h
	Compressor.h
	Converter.h
	FolderWatcher.h
	Folder.h
	File.h
	JsonTool.h
	Log.h
	Logger.h
	LogTypes.h
	SystemInformation.h
	Generator.h)

set(SOURCE_FILES
	ArgumentParser.cpp
	Combiner.cpp
	Compressor.cpp
	Converter.cpp
	FolderWatcher.cpp
	Folder.cpp
	File.cpp
	JsonTool.cpp
	Log.cpp
	Logger.cpp
	SystemInformation.cpp
	Generator.cpp
)

if(USE_ENCRYPT_LIBS)
	list(APPEND HEADER_FILES Encryptor.h)
	list(APPEND SOURCE_FILES Encryptor.cpp)
endif()

add_library(${LIBRARY_NAME} ${HEADER_FILES} ${SOURCE_FILES})
target_include_directories(${LIBRARY_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

include("${CMAKE_CURRENT_LIST_DIR}/../cmake/Boost.cmake")
find_package(Threads REQUIRED)
find_package(lz4 CONFIG REQUIRED)
find_package(efsw CONFIG REQUIRED)

target_compile_features(${LIBRARY_NAME} PUBLIC cxx_std_23)
target_link_libraries(${LIBRARY_NAME} PUBLIC Boost::json Threads::Threads lz4::lz4 efsw::efsw PRIVATE Boost::asio_core Boost::dll_std_fs Boost::nowide)
if(USE_ENCRYPT_LIBS)
	find_package(cryptopp CONFIG REQUIRED)
	target_link_libraries(${LIBRARY_NAME} PUBLIC cryptopp::cryptopp)
	target_compile_definitions(${LIBRARY_NAME} PUBLIC -DUSE_ENCRYPT_MODULE)
endif()
