# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build Commands

```bash
# Full clean build (recommended)
./build.sh

# Manual build
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=../vcpkg/scripts/buildsystems/vcpkg.cmake \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
cmake --build build -j

# Run samples (executables output to build/bin/)
./build/bin/NetworkServerSample
./build/bin/ThreadSample
```

Disable specific modules at configure time: `-DBUILD_NETWORK_LIB=OFF`, `-DBUILD_REDIS_LIB=OFF`, `-DBUILD_RABBIT_MQ_LIB=OFF`, `-DBUILD_KAFKA_LIB=OFF`, `-DBUILD_SAMPLES=OFF`.

**Prerequisites:** vcpkg at `../vcpkg` (relative to source root), Ninja, CMake 3.20+, C++23 with `std::jthread` and `std::expected`.

## Architecture

CppToolkit is a modular C++23 library. All modules depend on Utilities (foundation) and ThreadPool:

```
Utilities  (Logger, Converter, File/Folder, Compressor, ArgumentParser, FolderWatcher)
    └── ThreadPool  (priority-based Job scheduling with worker threads)
            ├── Network    (async TCP server/client via Boost.Asio + strand pattern)
            ├── Database   (PostgreSQL via libpq, DatabaseInterface abstraction)
            ├── Redis      (redis-plus-plus wrapper with TLS/connection pooling)
            ├── RabbitMQ   (AMQP producer/consumer, one channel per WorkQueueConsume instance with multiple queue subscriptions)
            ├── Kafka      (modern-cpp-kafka producer/consumer)
            └── AWSService (optional S3 and SQS clients)
```

### Key Patterns

**Error handling** — The standard is `std::expected` uniformly: `std::expected<void, std::string>` for pure success/failure APIs (`{}` on success, `std::unexpected("reason")` on failure) and `std::expected<T, std::string>` for data-returning-and-fallible APIs (value on success, `std::unexpected` on failure). The legacy `std::tuple<std::optional<T>, std::optional<std::string>>` pattern has been retired from library code (it may still appear in sample-local helpers). No exceptions in async/network code paths. **Conventions still differ per module** (some return `void`, `bool`, `std::optional<T>`, or a value directly) — see `docs/module_usage_guide.md` §4 for the per-API return-type table before calling.

**Threading model** — ThreadPool manages priority-based `std::jthread` workers (`Top`/`High`/`Normal`/`Low`/`LongTerm`). **Job callbacks return `std::expected<void, std::string>`** (`return {};` / `std::unexpected`). Network module uses Boost.Asio strands to serialize socket operations per session.

**Async I/O** — Network uses Boost.Asio io_context with strand-per-session. RabbitMQ and Kafka use promise/future for lifecycle + ThreadPool for background work. Lifecycle is explicit **설정 → start → 사용 → stop → reset**. Shutdown API differs: `NetworkServer`/`NetworkClient`/`RabbitMQ`/`Kafka`/`AWSSQSBase` expose `wait_stop()`; **`ThreadPool` has NO `wait_stop()` — its `stop()` blocks until workers join** (`stop(true)` drops pending jobs and waits for running callbacks).

**Memory management** — `shared_ptr` for shared ownership, `weak_ptr` to break circular references (parent-child), `enable_shared_from_this` for self-referencing. `Logger::handle()` and `FolderWatcher::handle()` provide singleton access.

### Network Protocol

DataHandler implements a binary protocol: start code → length → data → end code. Supports modes: Binary, File, Message, Connection. Optional encryption (cryptopp) and compression (lz4) layers. Sessions have heartbeat/maintenance for connection health.

## 핵심 규칙 (철칙) — 한 번에 컴파일되는 코드

> 체크아웃된 헤더와 `CMakeLists.txt`, `Samples/`에서 실제 계약을 확인한다. 로컬 규약 문서가 있으면 `docs/module_usage_guide.md`와 `docs/code_convention.md`를 함께 참고한다.

1. **include는 평평하다(flat).** `#include "Logger.h"` — 경로 접두어(`"Utilities/Logger.h"`) 금지. 각 모듈이 소스 디렉터리를 `PUBLIC`으로 공개하기 때문.

2. **폴더명 ≠ 링크 타겟명 ≠ 네임스페이스.** `target_link_libraries`에는 타겟명을 쓴다:

   | 폴더 | 링크 타겟 | 네임스페이스 |
   |------|-----------|--------------|
   | `Utilities/` | `Utilities` | `Utilities` |
   | `ThreadPool/` | **`Thread`** ⚠️ | **`Thread`** ⚠️ |
   | `Network/` | `Network` | `Network` |
   | `Database/` | `Database` | `Database` |
   | `Redis/` | `Redis` | `Redis` |
   | `RabbitMQ/` | `RabbitMQ` | `RabbitMQ` |
   | `Kafka/` | `Kafka` | `Kafka` |

3. **vcpkg 패키지명 ≠ `find_package` 이름 ≠ 링크 타겟.** 새 외부 의존을 붙일 때만 해당(기존 모듈 소비 시엔 위 타겟만 링크하면 전파됨): `libpq`→`PostgreSQL`→`PostgreSQL::PostgreSQL`, `redis-plus-plus`→`redis++`→`redis++::redis++[_static]`, `librabbitmq`→`rabbitmq-c`→`rabbitmq::rabbitmq[-static]`, `modern-cpp-kafka`→`unofficial-modern-cpp-kafka`→`unofficial::modern-cpp-kafka::modern-cpp-kafka`, `lz4`→`lz4::lz4`, `efsw`→`efsw::efsw`, `cryptopp`→`cryptopp::cryptopp`.

4. **반환 타입은 모듈마다 다르다.** 각 모듈의 헤더와 로컬 `module_usage_guide.md` §4 표로 확인한다. `NetworkServer::start`는 `std::expected`, `NetworkClient::start`는 `bool`, `KafkaQueueEmitter::send`는 `DeliveryResult`를 반환한다. `ThreadPool::push(job)`과 `add_worker(worker)`는 `std::expected<void, std::string>`을 반환한다. `push(worker)`는 `void`이며 실패하면 경고를 기록한다.

5. **Logger와 FolderWatcher는 싱글턴이다.** `Logger::handle()`(참조 반환)로 접근, 설정을 먼저 하고 `start("파일베이스명")` 후에 `write()`가 실제로 기록된다. 종료는 `stop()` → `Logger::destroy()`. `set_title()` 같은 메서드는 없다.

6. **CMake 작성 규약은 고정이다.** 라이브러리/샘플 `CMakeLists.txt`는 기존 모듈의 구성과 로컬 `module_usage_guide.md` §5를 따른다(`set(LIBRARY_NAME ...)` → `project` → `add_library` → `target_include_directories(... PUBLIC ...)` → `find_package`/`target_link_libraries`; 소스는 명시 나열, GLOB 금지). `vcpkg.json` 변경 후에는 반드시 `FRESH_DEPS=1 ./build.sh`.

## Code Style

- **Format:** `.clang-format` — GNU-based, tabs (width 4), 170 column limit. Apply: `clang-format -i <file>`
- **Standard:** C++23 (`std::format`, `std::optional`, `std::variant`, `std::expected`)
- **Naming:** PascalCase classes/files, snake_case functions/variables, `member_` suffix for class members
- **Headers:** `#pragma once`, unsorted includes (`SortIncludes: false`), project headers in quotes, system in angle brackets
- **Namespaces:** `Utilities`, `Thread`, `Network` — all contents indented (NamespaceIndentation: All)

## Key Dependencies

- `vcpkg.json` provides lz4, cryptopp, libpq, redis-plus-plus (cxx17/tls), librabbitmq, modern-cpp-kafka, efsw, curl and openssl.
- `cmake/Boost.cmake` uses an installed Boost 1.93.0+ or downloads the verified 1.93.0 CMake release. For offline builds set `Boost_DIR` to a complete installation or `FETCHCONTENT_SOURCE_DIR_BOOST` to the extracted CMake sources. The explicit source path takes priority when the parent project has not loaded Boost.

## Validation

`Thread` 라이브러리는 항상 빌드하며 `BUILD_THREAD_LIB`는 `ThreadSample`을 제어한다. 개인 테스트와 추가 의존성, 데이터, 보고서는 Git이 무시하는 루트 `Tests/`에서 관리한다. 공개 빌드는 테스트를 등록하지 않는다.

### 검증 절차

1. `./build.sh`로 전체 빌드를 확인한다.
2. `docs/sample_test_cases.md`에서 해당 모듈의 샘플을 실행하고 확인 포인트와 종료 코드를 검토한다.
3. 개인 검증이 필요하면 [로컬 테스트 하네스](docs/harness/README.md)를 따른다. 기존 개인 설정을 보존하고 등록·실행·통과·실패·SKIP 수와 미실행 사유를 기록한다.

### 모듈별 샘플 매핑

| 변경 모듈 | 실행할 샘플 | 주요 테스트 케이스 |
|-----------|------------|-------------------|
| Utilities (Logger, Converter, File, Folder, ArgumentParser) | 모든 샘플 (공통 의존) | 공통 검증 항목 |
| ThreadPool, Job, ThreadWorker | ThreadSample | TC-1.1 ~ TC-1.4 |
| Network (Server/Client/Session/DataHandler) | NetworkServerSample + NetworkClientSample | TC-2.1 ~ TC-2.10 |
| Database (PostgresDB) | DatabaseClient | TC-3.1 ~ TC-3.6 |
| FolderWatcher | FolderWatcherSample | TC-4.1 ~ TC-4.3 |
| Folder (compression/decompression) | FolderCompression | TC-5.1 ~ TC-5.7 |
| Kafka | KafkaSample | TC-6.1 ~ TC-6.4 |
| Redis | RedisSample 및 선택 통합 테스트 | TC-8.1 ~ TC-8.7 |
| RabbitMQ | 격리된 로컬 브로커 | 바이너리 본문 보존, 장애 후 재구독 및 중단 중 종료 |
| AWSService (S3, SQS) | AWSServiceSample (`BUILD_AWS=1`) | TC-7.1 ~ TC-7.7, FIFO 재수신은 `--retry_message` 지정 |

새로운 기능을 추가할 때는 관련 샘플에 테스트 시나리오를 추가하고, `docs/sample_test_cases.md`에 테스트 케이스를 함께 업데이트한다.
