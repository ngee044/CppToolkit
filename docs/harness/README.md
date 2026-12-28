# CppToolkit 로컬 테스트 하네스

개발자 또는 코딩 에이전트가 필요한 검증만 구성할 수 있도록 절차와 판정 기준을 제공합니다. 테스트 프레임워크는 자유롭게 선택합니다. 공개 빌드는 라이브러리와 선택한 샘플을 만들며 개인 테스트를 검색하거나 등록하지 않습니다.

| 항목 | 관리 위치 |
|---|---|
| 공유할 검증 시나리오와 기대 결과 | 이 문서와 [샘플 시험 절차](../sample_test_cases.md) |
| 개인용 테스트 소스, CMake 설정, 추가 의존성 | 저장소 루트의 `Tests/` |
| 임시 데이터, 빌드, 로그, 보고서 | `Tests/fixtures/`, `Tests/build/`, `Tests/reports/` 등 |

## 1. 환경 준비

저장소 루트에서 실행합니다. C++23을 지원하는 컴파일러와 표준 라이브러리, CMake 3.20 이상, Ninja, `../vcpkg`가 필요합니다. [기본 빌드 안내](../../README.md)에 따라 Boost를 준비합니다.

```sh
./build.sh
./build/bin/ThreadSample --max_count 3
mkdir -p Tests
git check-ignore -v Tests/CMakeLists.txt Tests/ThreadPoolTests.cpp
git ls-files -- Tests/
```

샘플에서 `High: 0`부터 `High: 2`까지 확인합니다. `git check-ignore`는 `/Tests/` 규칙을 표시하고 `git ls-files`의 출력은 비어 있어야 합니다. 이미 추적 중인 파일에는 무시 규칙이 적용되지 않습니다. 기존 개인 파일을 덮어쓰거나 강제로 스테이징하지 마세요.

## 2. 개인용 CMake 프로젝트 예시

기존 테스트 환경이 있으면 그 구성을 유지합니다. 새로 구성할 때는 `Tests/ThreadPoolTests.cpp`에 `main`을 포함한 검증 코드를 직접 작성하거나 아래 요청문으로 생성합니다. 성공 시 0, 실패 시 0 이외의 값을 반환합니다. Release에서도 판정이 동작하도록 `assert`에만 의존하지 마세요.

다음은 `Tests/CMakeLists.txt`에 넣을 수 있는 최소 설정입니다. `ThreadPool/`의 실제 링크 타깃은 `Thread`이며 헤더는 `#include "ThreadPool.h"`처럼 사용합니다.

```cmake
cmake_minimum_required(VERSION 3.20)
project(LocalChecks LANGUAGES CXX)
enable_testing()

set(BUILD_SAMPLES OFF CACHE BOOL "Build CppToolkit samples")
add_subdirectory(.. toolkit EXCLUDE_FROM_ALL)

add_executable(LocalThreadTest ThreadPoolTests.cpp)
target_link_libraries(LocalThreadTest PRIVATE Thread)
add_test(NAME ThreadPool.Lifecycle COMMAND LocalThreadTest)
set_tests_properties(ThreadPool.Lifecycle PROPERTIES TIMEOUT 15)
```

루트의 `./build.sh`가 준비한 의존성을 재사용합니다. vcpkg 경로나 설치 위치를 변경했다면 아래 명령에도 적용합니다. 설치된 Boost를 별도로 지정했다면 동일한 `Boost_DIR`을 전달합니다. 루트 빌드가 이미 소스를 내려받았다면 CMake 명령에 `-DFETCHCONTENT_SOURCE_DIR_BOOST="$PWD/build/_deps/boost-src"`를 추가해 다운로드를 생략할 수 있습니다.

```sh
cmake -S Tests -B Tests/build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/../vcpkg/scripts/buildsystems/vcpkg.cmake" \
  -DVCPKG_MANIFEST_DIR="$PWD" -DVCPKG_INSTALLED_DIR="$PWD/vcpkg_installed" \
  -DVCPKG_MANIFEST_INSTALL=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build Tests/build --target LocalThreadTest
ctest --test-dir Tests/build -N
ctest --test-dir Tests/build --output-on-failure --no-tests=error
git status --short --untracked-files=all
```

`ctest -N`은 목록만 보여 줍니다. 실제 실행에서 `ThreadPool.Lifecycle`이 통과하고 종료 코드가 0인지 확인합니다. 다른 모듈은 해당 타깃을 링크하고 사례별 제한 시간을 정합니다. 별도 테스트 도구를 쓸 때도 그 의존성은 `Tests/`에서 관리합니다.

## 3. 코딩 에이전트에 전달할 요청문

```text
CppToolkit의 ThreadPool을 로컬에서 검증해 주세요.
ThreadPool/의 공개 헤더, Samples/ThreadSample, docs/harness/README.md를 먼저 확인하세요.
개인 파일은 보존하고 테스트 소스, 빌드 설정, 실행 결과는 Tests/ 아래에만 작성하세요.
루트 CMakeLists.txt, vcpkg.json, 제품 코드, Git 인덱스는 수정하지 마세요.
기존 테스트 환경이 없으면 위 최소 CMake 설정과 C++23만 사용하세요.
Normal 워커 하나를 등록하고 start, 작업 1건 push, stop(false) 결과를 확인하세요.
콜백 반환형은 std::expected<void, std::string>입니다. 종료 후 실행 횟수는 정확히 1이어야 합니다.
실패를 프로세스 종료 코드에 반영하고 시간 제한을 두세요.
빌드와 실제 시험을 실행한 후 명령, 종료 코드, 등록·실행·통과·실패·SKIP 수,
미실행 사유와 git check-ignore 결과를 보고하세요. 커밋하지 마세요.
```

## 4. 검증 범위를 넓힐 때

| 모듈과 타깃 | 확인할 동작 |
|---|---|
| [ThreadPool](../../ThreadPool/README.md) · `Thread` | 시작 전 등록, 실행 중 `add_worker()` 실패 처리, 우선순위, 일시 정지, 재시작을 확인합니다. `stop(false)`는 일시 정지된 상태에서도 워커가 처리할 수 있는 작업을 마칩니다. `stop(true)`는 대기 작업을 버립니다. 두 경우 모두 진행 중인 콜백 반환까지 기다립니다. 두 우선순위의 작업이 서로 다른 워커에서 실행될 때의 종료도 확인합니다. |
| [Utilities](../../Utilities/README.md) · `Utilities` | 로그 종료 시 잔여 기록, 숫자 범위 초과, UTF 변환, 파일 보존, 압축 왕복과 잘린 입력을 확인합니다. `USE_ENCRYPT_LIBS=OFF`는 별도 빌드 디렉터리에서 확인합니다. |
| [Network](../../Network/README.md) · `Network` | 루프백에서 빈 파일과 바이너리 전송, 연결 승인과 동시 전송 순서, 빈 ID와 제어 문자 거부, `low_priority_count=0`일 때의 수신, 재접속과 종료를 확인합니다. |
| `AWSService` (선택) | 전용 로컬 모의 서비스에서 S3의 빈 객체와 파일 오류, SQS의 수신·삭제 실패 및 종료·재시작을 확인합니다. [샘플 시험 절차](../sample_test_cases.md)의 TC-7.1~7.7을 따릅니다. FIFO 시험의 두 번째 실행에서는 `--retry_message`로 이전 본문을 지정하고 수신 순서와 다른 메시지의 보존을 확인합니다. 첫 핸들러 실행 중 종료를 요청하면 같은 배치의 다음 메시지가 재시작 후 전달되는지도 확인합니다. |
| `Redis` | 격리된 Redis에서 재접속, 스트림 역순 조회와 그룹 삭제를 확인합니다. `RedisSample`에 두 배로 늘리면 만료 시각 범위를 넘는 TTL을 지정하고 쓰기 전에 실패해 키가 남지 않는지 확인합니다. 정상 TTL과 기존 키를 지정하면 값과 만료 시각이 유지되어야 합니다. |
| `Database`, `Kafka` | 격리된 서비스에서 정상 쿼리, 내장 NUL이 있는 쿼리 파일 거부, 전송 순서 및 타임아웃을 확인합니다. |
| `RabbitMQ` | 전용 브로커를 중단하고 재접속 실패를 확인합니다. 브로커를 복구했을 때 기존 구독에서 바이너리 메시지를 받는지, 중단 중에 소비자를 종료했을 때 콜백이 보유하던 객체가 해제되는지 각각 확인합니다. 종료 뒤 `wait_stop()`은 다음 실행을 기다리지 않아야 합니다. |

macOS에서 AddressSanitizer로 검사할 때는 Crypto++를 포함해 같은 C++ 컨테이너 구현을 공유하는 의존성에도 동일한 검사 옵션을 적용합니다. 검사되지 않은 정적 라이브러리를 함께 링크했다면 링크 맵에서 어떤 구현이 선택됐는지 확인합니다.

동시성 시험에서는 고정 지연 대신 완료 신호와 제한 시간을 사용합니다. 풀의 시작·종료·워커 제거는 풀 외부에서 호출합니다. 상주 작업에는 콜백이 반환될 수 있도록 별도의 종료 신호를 마련합니다.

워커를 제거하면서 폐기할 작업의 캡처가 해제될 때 같은 워커와 새 워커를 각각 등록해 봅니다. 제거 중인 워커는 재등록이 거부되고, 새 워커용 작업은 큐에 남아 재개 후 정확히 한 번 실행되어야 합니다. 풀 시작 전과 실행 중 일시 정지 상태에서 모두 확인합니다. 네트워크 종료와 파일 대기열은 [TC-2.10](../sample_test_cases.md)의 순서를 따릅니다.

통합 시험은 전용 계정과 임시 포트를 사용하고 이번 실행이 만든 자원만 정리합니다. 운영 자원이나 실제 인증 정보를 사용하지 않습니다. AWS 모듈은 로컬 모의 엔드포인트를 명시합니다. 서비스가 준비되지 않았으면 미실행 사유를 기록합니다. 결과에는 사례 ID, 환경과 옵션, 기대값, 관측값, 종료 코드 및 판정을 남기고 인증 정보를 제외합니다.
