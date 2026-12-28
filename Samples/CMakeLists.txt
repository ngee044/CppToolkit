cmake_minimum_required(VERSION 3.18)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED TRUE)

project(${PROJECT_NAME} VERSION 1.0.0.0)

include_directories("${CMAKE_CURRENT_SOURCE_DIR}")

add_subdirectory(FolderWatcherSample)
add_subdirectory(FolderCompressionSample)

if(BUILD_THREAD_LIB)
	add_subdirectory(ThreadSample)
endif()
if(BUILD_NETWORK_LIB)
	add_subdirectory(NetworkServerSample)
	add_subdirectory(NetworkClientSample)
endif()
if(BUILD_DATABASE_LIB)
	add_subdirectory(DatabaseSample)
endif()
if(BUILD_REDIS_LIB)
	add_subdirectory(RedisSample)
endif()

if(BUILD_KAFKA_LIB)
	add_subdirectory(KafkaSample)
endif()

if(BUILD_AWS_LIB)
	add_subdirectory(AWSServiceSample)
endif()
