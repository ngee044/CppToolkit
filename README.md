# CppToolkit
A versatile collection of C++ modules and utilities designed to streamline and enhance personal projects. From core functionalities to advanced features, cppToolkit is your go-to resource for efficient C++ development.


![C++23](https://img.shields.io/badge/C++-23-00599C?style=flat-square&logo=c%2B%2B&logoColor=white)
![CMake](https://img.shields.io/badge/CMake-064F8C?style=flat-square&logo=cmake&logoColor=white)
![License](https://img.shields.io/badge/License-MIT-blue.svg?style=flat-square)

## Features
- **Modular Utilities**: Self-contained classes/functions for common tasks.
- **Modern C++23**: Leveraging language features (e.g., `std::optional`, `std::variant`, `std::format`, `std::expected`).
- **CMake Build System**: Consistent build configuration across multiple platforms.
- **Extensible**: Easily integrate new modules or adapt existing ones.

## Build

Use CMake 3.20 or later, Ninja, a C++23 toolchain with `std::expected`, `std::jthread` and `std::ios::noreplace`, and a [vcpkg](https://github.com/microsoft/vcpkg) checkout at `../vcpkg`.

```sh
./build.sh
./build/bin/ThreadSample --max_count 3
```

Run `FRESH_DEPS=1 ./build.sh` after changing the manifest. The build uses an installed Boost 1.93.0 or newer with `asio_core`, `dll_std_fs`, `json` and `nowide`. If CMake finds no matching Boost package and no Boost headers target is loaded, it downloads the [Boost 1.93.0 release](https://www.boost.org/releases/1.93.0/) and verifies its SHA-256 digest. The root build caches the 114 MiB archive in `.cache/downloads/`.

If a partial installation defines `Boost::headers` but lacks a required component, configuration stops. For a partial installation or an offline build, start in a fresh build directory and point `Boost_DIR` to a complete installation or set `-DFETCHCONTENT_SOURCE_DIR_BOOST=/path/to/boost` to use an extracted Boost CMake source tree. The explicit source path takes priority over package discovery. If a parent project already loads Boost, provide all four components from one installation. See [Boost configuration](cmake/Boost.cmake).

Use `add_subdirectory` to integrate CppToolkit. Linking `Thread` provides the ThreadPool headers, Utilities and the C++23 requirement. Set `BUILD_SAMPLES=OFF` to omit sample executables.

## Runtime behavior

- [File replacement](Utilities/README.md) requires a writable destination directory. File conversion, archive operations, bounded logs and S3 downloads stage each output in that directory before replacing the destination.
- Redis `lpush`, `rpush`, `zadd` and `xadd` with a positive TTL require `EVAL`, the write command and `EXPIRE`. A failed write leaves the expiry unchanged. A single batch must fit the server's Lua argument stack. Oversized batches may fail before writing. Calls without a positive TTL use the native command.
- Kafka `wait_stop()` waits for the current run. It returns immediately before startup or after shutdown and rejects a simultaneous second waiter. RabbitMQ consumers support multiple queues on one channel per instance. TLS verification options apply even without an explicit CA path.
- PostgreSQL queries reject embedded NUL bytes. A `text[]` result maps SQL NULL elements to empty strings and preserves literal `"NULL"` values.

## Local verification

Use the [local test harness guide](docs/harness/README.md) to create your own checks in `Tests/`. Git ignores this directory. The framework build has no test framework dependency and does not register tests. The [sample scenarios](docs/sample_test_cases.md) describe expected behavior by module.
