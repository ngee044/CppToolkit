# 샘플 프로젝트 동작 테스트 케이스

CppToolkit 프레임워크 코드 변경 시, 아래 테스트 케이스를 통해 각 모듈의 정상 동작을 검증한다.
기본 빌드는 실행 파일을 `build/bin/`에 생성한다. 아래 명령은 저장소 루트에서 실행한다.

## 시험 환경과 판정

| 항목 | 내용 |
|---|---|
| 문서 ID | `CPPTK-STP-001` |
| 기준 | ISO/IEC/IEEE 29119-3 시험 절차 및 결과 추적 |
| 범위 | C++23 모듈별 공개 샘플과 개발자가 선택한 로컬 시험 |
| 판정 | 사례 ID, 빌드 옵션, 종료 코드와 확인 포인트의 실제 결과를 기록한다. 자동화한 경우 등록·실행·통과·실패·SKIP 수와 미실행 사유도 남긴다. |

`./build.sh` 실행 후 검증할 모듈의 사례를 선택한다. 샘플이 연결하는 서비스와 데이터는 전용 환경에 준비하고 이번 실행이 생성한 자원만 정리한다.

테스트 소스와 실행 환경은 각 개발자가 `Tests/`에 구성한다. [로컬 테스트 하네스](harness/README.md)에 CMake 예시, 에이전트용 요청문, 모듈별 추가 검증 항목이 있다. 기본 빌드는 개인 테스트를 등록하지 않는다.

`USE_ENCRYPT_LIBS=OFF` 경로는 별도 빌드 디렉터리에서 확인한다. `Job::to_json()`의 `job_data`는 기본 구성에서 Base64 문자열이며 이 구성에서는 바이트 값의 JSON 배열이다.

---

## 공통 입력 검증

아래 명령은 실제 서비스에 연결하거나 작업을 시작하기 전에 종료 코드 1을 반환해야 한다. 잘못된 값을 생략한 옵션의 기본값으로 대체하지 않는지 확인한다.

| 사례 | 명령 | 확인 포인트 |
|---|---|---|
| TC-0.1 | `./build/bin/ThreadSample --max_count -1` | `High:` 작업이 실행되지 않는다. |
| TC-0.2 | `./build/bin/ThreadSample --write_console_log 9` | 0~8 범위 안내가 표시된다. |
| TC-0.3 | `./build/bin/NetworkClientSample --server_port 65536` | 기본 포트로 재시도하지 않는다. |
| TC-0.4 | `./build/bin/RedisSample --ttl_seconds invalid` | 기본 TTL로 쓰기를 수행하지 않는다. |
| TC-0.5 | `./build/bin/FolderCompression --compress true --file_extensions " , "` | 확장자를 지정하라는 안내가 표시된다. |
| TC-0.6 | `./build/bin/AWSServiceSample --mode sqs --fail_handler tru` | AWS 선택 빌드에서 잘못된 실패 모의 옵션을 거부한다. SDK를 초기화하거나 메시지를 삭제하지 않는다. |

## 1. ThreadSample

**검증 모듈:** ThreadPool, Job, ThreadWorker, Logger, ArgumentParser

### TC-1.1: ThreadPool 기본 생명주기 (생성 → 시작 → 작업 → 중지)

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/ThreadSample` |
| 기대 결과 | 10회 반복하여 ThreadPool 생성/시작/작업실행/중지가 에러 없이 완료된다 |
| 확인 포인트 | `High: 0` ~ `High: 9` 로그가 Information 레벨로 출력된다 |

### TC-1.2: 반복 횟수 커스텀

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/ThreadSample --max_count 3` |
| 기대 결과 | 3회만 반복 후 정상 종료 |
| 확인 포인트 | `High: 0` ~ `High: 2` 까지만 출력된다 |

### TC-1.3: Worker 제거 동작

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/ThreadSample` |
| 기대 결과 | Normal 우선순위 Worker가 `remove_workers`로 제거된 후에도 High 우선순위 Job이 정상 실행된다 |
| 확인 포인트 | Error 로그 없이 `High:` 로그가 출력된다 |

### TC-1.4: 로그 레벨 인자 파싱

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/ThreadSample --write_console_log 6 --max_count 1` |
| 기대 결과 | 콘솔 로그 레벨이 Sequence로 변경되어 더 상세한 로그가 출력된다 |
| 확인 포인트 | 프로그램이 정상 종료되며 ArgumentParser가 값을 올바르게 파싱한다 |

---

## 2. NetworkServerSample + NetworkClientSample

**검증 모듈:** NetworkServer, NetworkClient, NetworkSession, DataHandler, ThreadPool, Converter

> 서버와 클라이언트를 별도 터미널에서 함께 실행해야 한다.

### TC-2.1: 기본 연결 및 메시지 에코

| 항목 | 내용 |
|------|------|
| 실행 | 터미널1: `./build/bin/NetworkServerSample` <br> 터미널2: `./build/bin/NetworkClientSample` |
| 기대 결과 | 클라이언트가 서버(127.0.0.1:9090)에 접속하고, 메시지/바이너리 에코 루프가 동작한다 |
| 확인 포인트 - 서버 | `received condition message` 로그에 연결 상태 출력, `received_message: echo` 로그 출력 |
| 확인 포인트 - 클라이언트 | `received condition of connection: true` 로그, `received_binary: echo` 로그가 반복 출력 |

### TC-2.2: 메시지 → 바이너리 → 메시지 에코 체인

| 항목 | 내용 |
|------|------|
| 실행 | TC-2.1과 동일 |
| 기대 결과 | 클라이언트: `send_message("echo")` → 서버: `send_binary()` 응답 → 클라이언트: `send_message()` 응답 → 반복 |
| 확인 포인트 | 서버의 `received_message: echo`와 클라이언트의 `received_binary: echo`가 각각 반복 출력된다 |

### TC-2.3: 커스텀 포트 설정

| 항목 | 내용 |
|------|------|
| 실행 | 터미널1: `./build/bin/NetworkServerSample --server_port 8080` <br> 터미널2: `./build/bin/NetworkClientSample --server_ip 127.0.0.1 --server_port 8080` |
| 기대 결과 | 포트 8080에서 정상 통신이 이루어진다 |
| 확인 포인트 | TC-2.1과 동일한 로그가 출력된다 |

### TC-2.4: Heartbeat 동작 검증

| 항목 | 내용 |
|------|------|
| 실행 | 터미널1: `./build/bin/NetworkServerSample --heartbeat_enable true --heartbeat_interval 2 --heartbeat_missed 2` <br> 터미널2: `./build/bin/NetworkClientSample --pong_enable true` |
| 기대 결과 | 서버가 2초 간격으로 heartbeat를 보내고, 클라이언트가 pong 응답을 보낸다 |
| 확인 포인트 | 연결이 유지되며 heartbeat 타임아웃이 발생하지 않는다 |

### TC-2.5: Heartbeat 타임아웃 세션 정리

| 항목 | 내용 |
|------|------|
| 실행 | 터미널1: `./build/bin/NetworkServerSample --heartbeat_enable true --heartbeat_interval 2 --heartbeat_missed 2` <br> 터미널2: `./build/bin/NetworkClientSample --pong_enable false` |
| 기대 결과 | 클라이언트가 pong을 보내지 않아 서버가 약 4초(2초 x 2회) 후 세션을 끊는다 |
| 확인 포인트 | 서버에서 세션 정리 로그, 클라이언트에서 `received condition of connection: false` 로그가 출력된다 |

### TC-2.6: 서버 미기동 상태에서 클라이언트 재접속

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/NetworkClientSample` (서버 미실행 상태) |
| 기대 결과 | `cannot connect to server : 127.0.0.1:9090` 에러 로그를 출력하며 1초 간격으로 재접속을 시도한다 |
| 확인 포인트 | 크래시 없이 재접속 루프가 동작한다 |

### TC-2.7: SIGINT 시그널 정상 종료

| 항목 | 내용 |
|------|------|
| 실행 | 서버 또는 클라이언트 실행 중 `Ctrl+C` 입력 |
| 기대 결과 | 메인 스레드가 종료 신호를 처리하고 `stop()`으로 워커를 정리한 뒤 Logger를 종료한다 |
| 확인 포인트 | 연결 상태와 서버 미기동 재시도 중 모두 SIGINT 또는 SIGTERM을 보내면 `[STOP]`을 남기고 코드 0으로 종료된다 |

### TC-2.8: Worker 스레드 수 설정

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/NetworkServerSample --high_priority_count 1 --normal_priority_count 1 --low_priority_count 1` |
| 기대 결과 | 최소 워커 구성에서도 서버가 정상 동작한다 |
| 확인 포인트 | 클라이언트 연결 시 TC-2.1과 동일하게 동작한다 |

두 실행 파일에 모두 `--low_priority_count 0`을 지정해 반복한다. 프레임 처리용 Low 워커가 최소 한 개 생성되고 에코가 이어져야 한다. 파일 시작 프레임의 수량이 0 또는 1,024 이상이면 해당 전송을 등록하지 않는지도 확인한다.

### TC-2.9: 연결 승인과 동시 전송

로컬 하네스에서 클라이언트가 연결하는 동안 서버가 전체 세션에 메시지를 전송한다. 클라이언트가 승인 프레임을 먼저 받고 일반 메시지를 수신하는지 확인한다. 빈 ID와 ASCII 제어 문자가 포함된 ID는 거부해야 한다. 10초 제한 시간이 지나 타이머 콜백이 이미 실행 대기 중인 경우에는 승인 프레임을 보내지 않아야 한다.

### TC-2.10 세션 종료·재시작과 파일 송신 대기 한도

격리된 루프백 환경에서 [로컬 하네스](harness/README.md)로 다음 순서를 제어한다.

| 조건 | 기대 결과 |
|---|---|
| 한 세션의 메시지 콜백 실행 중 두 클라이언트를 종료하고 콜백을 반환한다. | 서버가 각 세션의 종료를 한 번씩 통지한다. |
| 클라이언트의 종료 콜백이 실행 중일 때 다른 제어 스레드에서 `wait_stop()`을 호출한다. | 콜백과 워커가 종료된 뒤 대기가 끝나고 같은 객체로 다시 접속할 수 있다. |
| 한 `NetworkSession`을 중지한 뒤 새 소켓으로 시작한다. 이전 읽기 완료를 재시작 뒤에 처리하는 경우와 이미 실행 중인 경우를 각각 시험한다. | 이전 소켓의 완료 통지가 새 연결을 만료시키지 않는다. |
| 송신 워커를 일시 정지하고 한 파일의 시작 프레임을 등록한다. 파일 읽기 작업을 꺼낸 뒤 메시지를 1,022개 등록한다. | 다음 메시지는 거부하고 파일 결과는 수용한다. 결과 등록 후 대기 중인 송신 프레임은 1,024개이다. |
| 전용 임시 디렉터리를 사용하는 서버·클라이언트 샘플에 각각 바이너리 파일을 보낸다. | 각 샘플이 파일 설명을 회신하고 수신 임시 파일을 지운다. 송신 원본은 그대로 유지한다. |

---

## 3. DatabaseSample (실행 파일 `DatabaseClient`)

**검증 모듈:** PostgresDB, DatabaseInterface, File, ArgumentParser

> PostgreSQL 전용 테스트 DB를 준비한다. 아래 예시는 5432 포트를 사용한다. TC-3.2를 실행하기 전에 테스트 DB에서 `CREATE TABLE test_table (id integer, name text)`를 실행한다.

### TC-3.1: SELECT 쿼리 실행

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/DatabaseClient --user <user> --dbname <db> --password <pass> --host localhost --port 5432 --query "SELECT 1 AS test" --operation select` |
| 기대 결과 | 쿼리 결과가 `Row:` 로그로 출력된다 |
| 확인 포인트 | `Row: 1` 형태의 출력이 확인된다 |

### TC-3.2: INSERT/UPDATE/DELETE 쿼리 실행

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/DatabaseClient --user <user> --dbname <db> --password <pass> --host localhost --port 5432 --query "INSERT INTO test_table VALUES (1, 'data')" --operation insert` |
| 기대 결과 | `Query executed successfully.` 로그가 출력된다 |
| 확인 포인트 | Error 로그가 출력되지 않는다 |

### TC-3.3: 쿼리 파일에서 읽기

| 항목 | 내용 |
|------|------|
| 사전 조건 | `echo "SELECT 1 AS test" > /tmp/test_query.sql` |
| 실행 | `./build/bin/DatabaseClient --user <user> --dbname <db> --password <pass> --host localhost --port 5432 --query_file /tmp/test_query.sql --operation select` |
| 기대 결과 | 파일에서 쿼리를 읽어 실행하고 결과를 출력한다 |
| 확인 포인트 | TC-3.1과 동일한 결과가 출력된다 |

쿼리 파일에 `SELECT 1;` 다음으로 NUL 바이트와 `SELECT 2;`를 이어서 저장한다. `--operation select`와 `--operation insert` 모두 앞부분을 실행하지 않고 내장 NUL 오류를 표시하며 코드 1로 종료해야 한다.

### TC-3.4: 결과를 파일에 저장

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/DatabaseClient --user <user> --dbname <db> --password <pass> --host localhost --port 5432 --query "SELECT 1 AS test" --output_file /tmp/db_result.txt` |
| 기대 결과 | 쿼리 결과가 `/tmp/db_result.txt`에 기록된다 |
| 확인 포인트 | `Results written to file:` 로그 출력, 파일 내용 확인 |

### TC-3.5: 필수 인자 누락 시 도움말 출력

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/DatabaseClient` |
| 기대 결과 | `Error: Invalid database connection details.` 출력 후 help 메시지가 표시된다 |
| 확인 포인트 | 크래시 없이 종료된다 |

### TC-3.6: 잘못된 연결 정보로 실행

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/DatabaseClient --user wrong --dbname wrong --password wrong --host localhost --port 5432 --query "SELECT 1"` |
| 기대 결과 | `Query execution failed:` Error 로그가 출력된다 |
| 확인 포인트 | 오류를 기록하고 종료 코드 1을 반환한다 |

TC-3.3에서 존재하지 않는 쿼리 파일과 빈 파일을 각각 지정하고 TC-3.4에서 출력 경로로 디렉터리를 지정한다. 모두 코드 1로 종료하고 저장 성공 로그를 출력하지 않아야 한다. 쿼리 파일을 읽지 못하면 함께 전달한 `--query`도 실행하지 않는다. 인자 없이 실행한 경우와 `--help`는 코드 0으로 종료한다.

---

## 4. FolderWatcherSample

**검증 모듈:** FolderWatcher, Folder, File, Converter

### TC-4.1: 파일 시스템 이벤트 감지

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/FolderWatcherSample` |
| 기대 결과 | 실행별 임시 디렉터리와 하위 폴더에서 각각 `test.json` 추가 이벤트를 5초 안에 감지한다. 한쪽 이벤트가 누락되면 코드 1로 종료한다 |
| 확인 포인트 - 디렉토리 생성 | `create temp directory:` 로그 출력 |
| 확인 포인트 - 파일 생성 감지 | `has added on` 로그가 출력된다 (test.json 파일 생성 감지) |
| 확인 포인트 - 하위 폴더 감지 | `test_folder` 하위 디렉토리의 파일 변경도 감지된다 (recursive 모드) |

### TC-4.2: 정상 종료

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/FolderWatcherSample` |
| 기대 결과 | FolderWatcher.stop() → Logger.stop() → Logger.destroy() 순서로 정상 종료된다 |
| 확인 포인트 | 프로세스 종료 코드 0, 크래시 없음 |

### TC-4.3: File/Folder 유틸리티 동작

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/FolderWatcherSample` |
| 기대 결과 | Folder.create_folder(), File.open(), File.write_bytes(), File.close()가 모두 성공한다 |
| 확인 포인트 | Error 로그 없이 `create temp directory`, `create sub temp directory`, `create temp file` 로그가 순서대로 출력된다 |

---

## 5. FolderCompressionSample (실행 파일 `FolderCompression`)

**검증 모듈:** Folder (compression/decompression), File, ArgumentParser

### TC-5.1: 폴더 압축

| 항목 | 내용 |
|------|------|
| 사전 조건 | 테스트용 폴더 생성: `mkdir -p /tmp/compress_test && echo "test" > /tmp/compress_test/a.txt` |
| 실행 | `./build/bin/FolderCompression --compress true --source /tmp/compress_test --compressed_file /tmp/compressed.dat` |
| 기대 결과 | `Successfully compressed folder to:` 로그가 출력된다 |
| 확인 포인트 | `/tmp/compressed.dat` 파일이 생성되고 크기가 0보다 크다 |

### TC-5.2: 파일 압축 해제

| 항목 | 내용 |
|------|------|
| 사전 조건 | TC-5.1에서 생성된 `/tmp/compressed.dat` 파일 |
| 실행 | `./build/bin/FolderCompression --decompress true --compressed_file /tmp/compressed.dat --destination /tmp/decompress_test` |
| 기대 결과 | `Successfully decompressed file to:` 로그가 출력된다 |
| 확인 포인트 | `/tmp/decompress_test/` 에 원본 파일(`a.txt`)이 복원된다 |

### TC-5.3: 압축 → 해제 라운드트립

| 항목 | 내용 |
|------|------|
| 실행 | TC-5.1 실행 후 TC-5.2 실행 |
| 기대 결과 | 해제된 파일 내용이 원본과 동일하다 |
| 확인 포인트 | `diff /tmp/compress_test/a.txt /tmp/decompress_test/a.txt` 결과가 동일 |

### TC-5.4: 특정 확장자만 압축

| 항목 | 내용 |
|------|------|
| 사전 조건 | `echo "json" > /tmp/compress_test/b.json && echo "xml" > /tmp/compress_test/c.xml` |
| 실행 | `./build/bin/FolderCompression --compress true --source /tmp/compress_test --compressed_file /tmp/compressed_ext.dat --file_extensions txt,json` |
| 기대 결과 | txt, json 파일만 압축에 포함된다 |
| 확인 포인트 | 해제 시 a.txt, b.json만 존재하고 c.xml은 없다 |

### TC-5.5: 존재하지 않는 소스 폴더

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/FolderCompression --compress true --source /tmp/nonexistent --compressed_file /tmp/out.dat` |
| 기대 결과 | `Source folder does not exist:` 오류를 기록하고 종료 코드 1을 반환한다 |
| 확인 포인트 | 크래시 없이 종료된다 |

### TC-5.6: 모드 미지정 시 도움말 출력

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/FolderCompression` |
| 기대 결과 | `FolderCompression Usage:` 도움말이 출력된다 |
| 확인 포인트 | 크래시 없이 종료된다 |

### TC-5.7: 폴더 복원 오류와 빈 파일 구분

전용 디렉터리에 파일 1개로 만든 아카이브를 준비하고 마지막 바이트를 제거한 사본으로 TC-5.2를 실행한다. 잘린 항목은 코드 1로 거부하고 해당 항목과 이름이 같은 기존 파일의 내용을 유지한다. 정상적인 0바이트 파일은 복원되어야 한다. 로컬 하네스에서는 절대 경로, 상위 경로, 하위 심볼릭 링크와 여러 이름으로 연결된 파일도 거부하는지 확인한다. 이미 복원된 앞선 항목은 유지된다.

---

## 6. KafkaSample

**검증 모듈:** KafkaQueueEmitter, KafkaQueueConsume, KafkaConfig, KafkaMessage

> Kafka 브로커가 `127.0.0.1:9092`에서 실행 중이어야 한다.

### TC-6.1: 메시지 produce 및 consume

| 항목 | 내용 |
|------|------|
| 사전 조건 | Kafka 브로커 실행, `test_topic` 토픽 존재 (auto-create 또는 수동 생성) |
| 실행 | `./build/bin/KafkaSample` |
| 기대 결과 | Producer가 메시지를 전송하고, Consumer가 해당 메시지를 수신한다 |
| 확인 포인트 - Producer | `Message delivered: test_topic-0@<offset>` 형식의 성공 메시지 출력 |
| 확인 포인트 - Consumer | `[Consumer] Received: topic=test_topic, key=myKey` 출력 및 본문 `Hello Kafka from sample code!` 확인 |

### TC-6.2: 브로커 미기동 시 전송 실패 처리

| 항목 | 내용 |
|------|------|
| 사전 조건 | Kafka 브로커 미실행 |
| 실행 | `./build/bin/KafkaSample` |
| 기대 결과 | 생성 시 지연 연결을 사용하므로 첫 전송에서 `Send failed:`를 출력하고 소비를 시작하기 전에 종료한다. 샘플의 메시지 제한 시간은 3초이다 |
| 확인 포인트 | 전송 재시도 없이 `-1`을 반환한다. POSIX 셸에서는 종료 코드 255로 확인한다 |

### TC-6.3: Consumer subscribe 및 poll

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/KafkaSample` (Kafka 정상 실행 상태) |
| 기대 결과 | 소비자가 `test_topic`을 구독하고 5초 기한 내에 250ms씩 폴링해 이번 실행에서 보낸 메시지를 확인한다 |
| 확인 포인트 | `Polling messages...` 이후 토픽·키·본문·`sample-id` 헤더가 모두 일치하는 메시지만 출력한다. 이전 실행의 메시지만 수신하면 실패한다 |

### TC-6.4: 정상 종료 (flush → stop)

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/KafkaSample` (Kafka 정상 실행 상태) |
| 기대 결과 | Producer flush → stop, Consumer stop 순서로 정상 종료된다 |
| 확인 포인트 | `Sample main completed.` 출력, 프로세스 종료 코드 0 |

---

## 7. AWSServiceSample

**검증 모듈:** AWSS3Client, AWSSQSPublisher, AWSSQSConsumer, AWSSQSBase

> `BUILD_AWS_LIB` 기본 OFF이므로 `BUILD_AWS=1 ./build.sh`로 빌드해야 실행 파일이 생성된다.
> LocalStack(`http://localhost:4566`)에서 `s3`, `sqs` 서비스가 실행 중이어야 하며, 아래 "외부 서비스 환경 구성 > LocalStack" 참고. 위험한 실제 자원 변경을 피하기 위해 검증 전용 로컬 엔드포인트와 모의 계정을 사용한다.

### TC-7.1: S3 전체 흐름 (버킷 생성 → 업로드 → 목록 → 다운로드 → presigned URL → 삭제)

| 항목 | 내용 |
|------|------|
| 사전 조건 | LocalStack 실행(`s3`) |
| 실행 | `./build/bin/AWSServiceSample --mode s3 --endpoint http://localhost:4566 --access_key test --secret_key test --bucket demo-bucket` |
| 기대 결과 | 버킷 생성 → 업로드 → 목록 → 다운로드 → presigned URL 생성 → 삭제가 순서대로 성공한다 |
| 확인 포인트 | `bucket created:`(또는 `already exists`), `uploaded:`, `object: sample.txt`, `downloaded to:`, `presigned GET url (1h): generated`, `deleted object: sample.txt` 로그가 출력되고 Error 로그가 없다 |

`HeadBucket`에서 본문 없는 HTTP 404가 오면 생성을 시도한다. 400, 403은 조회 오류로 처리해 생성하지 않는다. 서명 URL 본문은 기록하지 않는다. 전용 버킷과 아직 사용하지 않은 객체 키를 사용한다. 이미 같은 키가 있다면 코드 1로 종료하고 기존 객체의 내용이 유지되는지 확인한다. 실행 파일 옆의 `aws_sample_upload.txt`와 `aws_sample_download.txt`는 그대로 두고 임시 폴더에서 전송한다. 실행이 끝나면 로그에 나온 임시 폴더가 제거되는지 확인한다. 별도 로컬 하네스에서 `AWSS3Client::download_file()`의 대상에 디렉터리를 지정하면 오류가 반환되어야 한다.

### TC-7.2: SQS publish + consume

| 항목 | 내용 |
|------|------|
| 사전 조건 | LocalStack 실행(`sqs`) 및 테스트 전용 빈 큐 생성(아래 환경 구성 참고) |
| 실행 | `./build/bin/AWSServiceSample --mode sqs --endpoint http://localhost:4566 --access_key test --secret_key test --queue_url http://localhost:4566/000000000000/demo-queue --consume_seconds 5` |
| 기대 결과 | 메시지 1건 전송 후 consumer가 해당 메시지를 수신·삭제한다 |
| 확인 포인트 | `message sent:` 로그, 이어서 `[consumer] received: Hello from CppToolkit AWSService sample` 로그가 출력되고 `SQS demo finished.`로 종료된다. 큐에서 메시지가 삭제되었는지도 확인한다 |

전송한 본문을 수신하지 못하거나 메시지 삭제가 실패하면 종료 코드는 1이다. 다른 본문은 삭제하지 않는다. 지연 시간이 소비 시간보다 긴 전용 큐에서 수신 실패를 확인할 수 있다.

### TC-7.3: S3 모드만 실행 (sqs 건너뜀)

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/AWSServiceSample --mode s3 --endpoint http://localhost:4566 --access_key test --secret_key test` |
| 기대 결과 | S3 데모만 수행되고 SQS 데모는 실행되지 않는다 |
| 확인 포인트 | `=== S3 demo ===`만 출력되고 `=== SQS demo ===`는 출력되지 않는다 |

### TC-7.4: SQS 모드에서 --queue_url 누락

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/AWSServiceSample --mode sqs --endpoint http://localhost:4566 --access_key test --secret_key test` |
| 기대 결과 | 큐 URL이 없으므로 SQS 데모를 건너뛴다 |
| 확인 포인트 | `SQS demo skipped: --queue_url is required.` 로그와 함께 코드 1로 종료된다 |

### TC-7.5: 도움말 / 잘못된 mode

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/AWSServiceSample --help` 또는 `--mode invalid` |
| 기대 결과 | 사용법(`Usage: AWSServiceSample [OPTIONS]`)이 출력된다 |
| 확인 포인트 | 도움말은 코드 0, 잘못된 모드는 코드 1로 종료된다 |

`--endpoint=`, 값이 빠진 `--endpoint`, 키 쌍 중 하나만 명시한 경우에는 SDK 초기화 전에 코드 1로 종료한다. `--endpoint=http://localhost:4566`은 공백으로 값을 전달한 경우와 같은 로컬 서비스를 사용한다.

### TC-7.6: AWS SDK 생명주기 (InitAPI/ShutdownAPI)

| 항목 | 내용 |
|------|------|
| 실행 | 임의의 정상 실행(예: TC-7.1) |
| 기대 결과 | `Aws::InitAPI` → 데모 → `Aws::ShutdownAPI` → Logger 정리 순서로 종료된다 |
| 확인 포인트 | `AWSServiceSample completed.` 로그 출력, 프로세스 종료 코드 0, 크래시/hang 없음 |

### TC-7.7: 종료할 때 처리하지 못한 메시지 반환 (FIFO)

| 항목 | 내용 |
|------|------|
| 사전 조건 | LocalStack 실행(`sqs`) + FIFO 큐 생성(아래 환경 구성 참고) |
| 실행 | 공통 인자 `--mode sqs --endpoint http://localhost:4566 --access_key test --secret_key test --queue_url http://localhost:4566/000000000000/demo.fifo --message_group_id demo`로 두 번 이어서 실행한다. 1) `--message first --fail_handler true --consume_seconds 8` 2) `--message second --retry_message first --consume_seconds 5` |
| 기대 결과 | 첫 실행이 처리에 실패해 남긴 메시지를 종료하면서 되돌려, 두 번째 실행이 가시성 시간(30초)을 기다리지 않고 바로 받는다 |
| 확인 포인트 | 두 번째 실행에서 `[consumer] received: first`, `[consumer] received: second`가 순서대로 출력되고 코드 0으로 종료된다. 다른 본문은 삭제하지 않는다. |

두 번째 실행은 `--retry_message`로 지정한 이전 본문까지 수신해야 성공한다. 같은 큐에서 시험을 반복할 때는 중복 제거로 전송이 생략되지 않도록 매번 새로운 두 본문을 사용한다.

로컬 하네스에서는 같은 그룹의 두 메시지를 한 번에 수신하도록 최대 수신 개수를 10으로 설정한다. 첫 핸들러가 실행 중일 때 제어 스레드에서 종료를 요청한 뒤 첫 핸들러를 성공으로 마친다. 핸들러는 한 번만 실행되고, 재시작하면 두 번째 메시지만 바로 수신해야 한다.

> 실제 AWS에서는 `sqs:ChangeMessageVisibility` 권한이 필요하다. 권한이 없으면 되돌리지 못한 메시지는 가시성 시간이 지난 뒤 다시 수신된다.

---

## 8. RedisSample

**검증 모듈:** RedisClient, RedisConnector, TLSOptions, ArgumentParser, Logger

> Redis 서버가 `127.0.0.1:6379`에서 실행 중이어야 하며, 아래 "외부 서비스 환경 구성 > Redis" 참고.
> `BUILD_REDIS_LIB` 기본 ON이므로 `./build.sh`로 빌드하면 실행 파일이 생성된다.
> 이번 시험에만 쓸 키를 지정한다. 샘플은 `SET NX`로 값과 TTL을 설정한다. 이미 키가 존재하면 코드 1로 종료하고 해당 키의 값과 만료 시각을 유지한다.
> 샘플은 기본값 `TLSOptions()`로 평문 접속한다. TLS 경로는 이 샘플에서 검증되지 않는다.

### TC-8.1: 전체 흐름 (connect → set → get → set_ttl → del → get 실패 확인 → disconnect)

| 항목 | 내용 |
|------|------|
| 사전 조건 | Redis 서버 실행 |
| 실행 | `./build/bin/RedisSample` |
| 기대 결과 | 7단계가 순서대로 성공하고 종료된다 |
| 확인 포인트 - 로그 | `connector ready for 127.0.0.1:6379 (db 0)`, `set 'cpptoolkit:sample:greeting' = 'hello redis' (ttl 60s)`, `get 'cpptoolkit:sample:greeting' = 'hello redis'`, `set_ttl 'cpptoolkit:sample:greeting' -> 120s`, `del 'cpptoolkit:sample:greeting' removed 1 key(s)`, `removal confirmed - get() reports:`, `disconnected` 가 Information 레벨로 순서대로 출력된다 |
| 확인 포인트 - 종료 | Error 로그 없이 프로세스 종료 코드 0 |

### TC-8.2: 키/값/TTL 커스텀

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/RedisSample --key demo:key --value demo-value --ttl_seconds 300` |
| 기대 결과 | 지정한 키/값으로 저장되고, set_ttl 단계에서 TTL이 2배(600초)로 갱신된다 |
| 확인 포인트 | `set 'demo:key' = 'demo-value' (ttl 300s)`, `set_ttl 'demo:key' -> 600s` 로그가 출력된다 |

### TC-8.3: DB 인덱스 지정

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/RedisSample --db_index 1` |
| 기대 결과 | 1번 DB에 대해서만 전체 흐름이 수행된다 |
| 확인 포인트 | `connector ready for 127.0.0.1:6379 (db 1)` 로그가 출력되고, `docker exec redis-test redis-cli -n 0 keys "cpptoolkit:*"` 결과가 비어 있다 |

### TC-8.4: 삭제 후 조회 실패를 기대 결과로 처리

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/RedisSample` |
| 기대 결과 | `get()`은 키가 없을 때 빈 값이 아니라 `std::unexpected`를 돌려주므로, 6단계의 실패가 정상 경로로 처리된다 |
| 확인 포인트 | `removal confirmed - get() reports: failed to get value cpptoolkit:sample:greeting` 가 Information 레벨로 출력되고, `still holds` Error 로그가 없으며 종료 코드는 0이다 |

### TC-8.5: Redis 미기동 상태 처리 (connect 성공 → set 실패)

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/RedisSample --host 127.0.0.1 --port 1` |
| 기대 결과 | `connect()`는 소켓/PING을 열지 않으므로 성공하고, 첫 쓰기 트랜잭션에서 연결 실패가 드러난다 |
| 확인 포인트 | `connector ready for 127.0.0.1:1 (db 0)` Information 로그 뒤에 `failed to set 'cpptoolkit:sample:greeting': ... Connection refused` Error 로그가 출력된다. 크래시 없이 `[STOP]` 로그 출력 후 종료 코드 1 |

### TC-8.6: --ttl_seconds 유효성 가드

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/RedisSample --ttl_seconds 0` (또는 음수 값) |
| 기대 결과 | Redis 접속 이전 단계에서 중단된다. EXPIRE에 0 이하를 주면 만료가 아니라 즉시 삭제이고 `set_ttl()`이 이를 성공으로 보고하기 때문이다 |
| 확인 포인트 | `Error: --ttl_seconds must be greater than 0.` 출력 후 도움말이 표시되고 종료 코드 0. Logger가 시작되지 않아 로그가 출력되지 않는다 |

명시한 `--key`에 값이 없거나 올바르지 않은 숫자 형식의 TTL을 입력한 경우에는 Redis 연결 전에 코드 1로 종료한다. `--ttl_seconds 5000000000000000`과 `--ttl_seconds 10000000000000000`도 각각 두 배로 갱신할 때와 최초 설정할 때 만료 시각 범위를 벗어나므로 쓰기 전에 거부한다. 전용 키에 미리 저장해 둔 값과 만료 시간이 보존되는지 확인한다.

### TC-8.7: 도움말 출력

| 항목 | 내용 |
|------|------|
| 실행 | `./build/bin/RedisSample --help` |
| 기대 결과 | `Usage: RedisSample [OPTIONS]` 와 Flow/Notes/Examples가 출력된다 |
| 확인 포인트 | 종료 코드 0, Logger 미초기화로 로그 파일이 생성되지 않는다 |

---

## 데이터 보존과 종료 회귀 시험

전용 서비스와 임시 디렉터리에서 아래 조건을 추가로 확인한다. 파일 크기 제한은 시험용 자식 프로세스에만 적용한다. 명령의 성공 여부와 함께 원본 바이트, 메시지 수, 재전달 여부를 대조한다.

| 관련 사례 | 추가 조건 | 합격 기준 |
|---|---|---|
| TC-1.1~1.4 | 첫 반복에서 시작·워커 제거·작업 등록·종료 오류를 각각 한 번 반환하고 두 번째 반복은 성공시킨다. | 각 오류 경로에서 정리 후 종료 코드 1, 정상 대조군은 0이다. |
| TC-2.2 | 빈 설명과 0바이트 본문을 양방향으로 보낸다. 잘린 필드와 여분 바이트가 있는 프레임도 각각 전달한다. | 정상 빈 본문의 콜백은 한 번 호출하고 손상된 프레임은 거부한다. |
| TC-2.4·2.5 | 허용 횟수 1과 2에서 자동 응답을 켜고 끈다. | 활성화 시 세 주기 이상 유지한다. 비활성화 시 첫 ping 후 허용 주기만큼 기다린 뒤 만료한다. 송신 큐가 가득 차 등록에 실패한 주기도 포함한다. |
| TC-2.9·2.10 | 없는 ID, 불일치하는 하위 ID, 하위 ID만 지정한 경우에 메시지·바이너리·파일 송신을 요청한다. | 지정 송신은 오류를 반환한다. 두 ID를 모두 생략한 전체 송신은 빈 세션 목록에서도 성공한다. |
| TC-3.1·3.3 | 따옴표·쉼표·중괄호·역슬래시·공백·NULL·문자열 "NULL"을 담은 `text[]`를 조회한다. 세 SQL API에 쓰기문과 내장 NUL, 후속 문자열을 전달한다. | 배열 경계와 원소를 보존한다. SQL NULL은 빈 문자열로 반환한다. 내장 NUL 요청은 오류를 반환하고 임시 테이블 행 수가 유지된다. |
| TC-3.3·3.4 | 0행과 다행 조회에서 입력 파일 자체, 심볼릭 링크, 하드 링크를 결과 경로로 지정한다. | 조회 전에 종료 코드 1로 거부하고 SQL 원본을 유지한다. 별도 파일에는 행 수대로 저장한다. |
| TC-5.3·2.10 | `a.txt`와 첫 문자 U+FEFF 뒤에 `a.txt`가 오는 파일을 각각 다른 내용으로 준비한다. | 폴더 왕복 후 두 파일이 구분되며 상대 경로 송신의 본문도 일치한다. 내장 NUL 경로는 거부한다. |
| TC-5.7·7.1 | 아카이브와 원본 간 경로 충돌, 읽기 거부, 임시 파일 쓰기 실패를 유도한다. 파일 변환, 줄 제한 로그, S3 다운로드에서도 쓰기 한도 초과를 유도한다. | 기존 대상의 바이트가 유지되고 임시 파일이 남지 않는다. 먼저 복원한 정상 항목은 유지한다. S3는 로컬 목적지를 확인한다. |
| TC-6.4 | 생산자와 소비자에서 시작 전·동작 중·정지 후 대기와 재시작을 시험한다. | 정지 후 대기는 즉시 반환하며 동시 두 번째 대기는 오류로 거부한다. 첫 대기자는 해당 실행의 종료를 확인한다. |
| TC-8.1·8.6 | 영구 문자열 키에 `lpush`, `rpush`, `zadd`를, 스트림에 중복 ID로 `xadd`를 양수 TTL과 함께 호출한다. 기존 만료가 있는 키도 비교한다. | 실패 시 값과 만료 상태가 유지된다. 정상 쓰기는 TTL을 적용한다. 대량 인자가 Lua 전개 한도를 넘으면 부분 기록 없이 오류를 반환한다. |
| RabbitMQ | 한 채널에 두 큐를 등록한다. 첫 수신 콜백에 예외를 한 번 발생시킨다. TLS 시험은 신뢰하지 않는 인증서와 호스트명 불일치를 각각 준비한다. | 재연결 후 두 큐를 수신하고 미확인 메시지를 재전달한다. CA 경로가 비어 있어도 발행·소비 모두 요청한 검증에 실패하면 AMQP 연결을 진행하지 않는다. |

---

## 공통 검증 항목

각 샘플에서 사용하는 기능에 대해 아래 항목을 추가로 확인한다.

### Logger 생명주기

| 항목 | 내용 |
|------|------|
| 확인 포인트 | `Logger::handle().start()` → 작업 수행 → `Logger::handle().stop()` → `Logger::destroy()` 순서가 지켜진다 |
| 실패 시 | 로그가 출력되지 않거나, 종료 시 크래시/hang이 발생한다 |

### ArgumentParser 공통

| 항목 | 내용 |
|------|------|
| 확인 포인트 | 두 로그 옵션을 제공하는 샘플에서 `--write_console_log`와 `--write_file_log`를 확인한다. KafkaSample은 표준 출력과 표준 오류를 사용한다 |
| 실패 시 | 로그 레벨이 변경되지 않는다 |

### 메모리 안정성

| 항목 | 내용 |
|------|------|
| 확인 포인트 | 프로세스 종료 시 shared_ptr/unique_ptr이 정상 해제되어 메모리 누수가 없다 |
| 검증 방법 | macOS: `leaks --atExit -- ./build/bin/<Sample>` 또는 Instruments Allocations |

### 시그널 처리 (NetworkServerSample, NetworkClientSample)

| 항목 | 내용 |
|------|------|
| 확인 포인트 | SIGINT, SIGTERM 수신 시 graceful shutdown이 수행된다 |
| 검증 방법 | 실행 중 `kill -SIGINT <pid>` 또는 `Ctrl+C` |

---

## 외부 서비스 환경 구성

일부 테스트 케이스(TC-3, TC-6, TC-7, TC-8)는 외부 서비스(PostgreSQL, Kafka, LocalStack, Redis)가 필요하다.
로컬에 해당 서비스가 설치되어 있지 않은 경우 Docker를 사용하여 테스트 환경을 구성할 수 있다.

### PostgreSQL (TC-3)

```bash
docker run -d --name postgres-test \
  -p 5432:5432 \
  -e POSTGRES_USER=testuser \
  -e POSTGRES_PASSWORD=testpass \
  -e POSTGRES_DB=testdb \
  postgres:14

# 접속 확인
psql -U testuser -d testdb -h localhost -p 5432
```

### Kafka (TC-6)

```bash
docker run -d --name kafka-test \
  -p 9092:9092 \
  -e KAFKA_CONTROLLER_LISTENER_NAMES=CONTROLLER \
  -e KAFKA_NODE_ID=1 \
  -e KAFKA_PROCESS_ROLES=broker,controller \
  -e KAFKA_LISTENERS=PLAINTEXT://:9092,CONTROLLER://:9093 \
  -e KAFKA_LISTENER_SECURITY_PROTOCOL_MAP=CONTROLLER:PLAINTEXT,PLAINTEXT:PLAINTEXT \
  -e KAFKA_CONTROLLER_QUORUM_VOTERS=1@localhost:9093 \
  -e KAFKA_CONTROLLER_LISTENER_NAMES=CONTROLLER \
  -e KAFKA_ADVERTISED_LISTENERS=PLAINTEXT://127.0.0.1:9092 \
  -e KAFKA_OFFSETS_TOPIC_REPLICATION_FACTOR=1 \
  -e KAFKA_TRANSACTION_STATE_LOG_REPLICATION_FACTOR=1 \
  -e KAFKA_TRANSACTION_STATE_LOG_MIN_ISR=1 \
  -e CLUSTER_ID=MkU3OEVBNTcwNTJENDM2Qk \
  apache/kafka:latest

# 브로커 초기화 대기 (약 15~20초)
sleep 20

# 토픽 생성
docker exec kafka-test /opt/kafka/bin/kafka-topics.sh \
  --create --topic test_topic \
  --bootstrap-server localhost:9092 \
  --partitions 1 --replication-factor 1
```

### LocalStack (TC-7)

```bash
docker run -d --name localstack-test \
  -p 4566:4566 \
  -e SERVICES=s3,sqs \
  localstack/localstack

# SQS 큐 생성 (TC-7.2용). 계정 ID는 LocalStack 기본값 000000000000
aws --endpoint-url=http://localhost:4566 --region us-east-1 \
  sqs create-queue --queue-name demo-queue

# FIFO 큐 생성 (TC-7.7용)
aws --endpoint-url=http://localhost:4566 --region us-east-1 \
  sqs create-queue --queue-name demo.fifo --attributes FifoQueue=true,ContentBasedDeduplication=true
```

> LocalStack에서는 자격증명이 검증되지 않으므로 `--access_key test --secret_key test`처럼 임의 값을 넘기면 된다. S3 커스텀 엔드포인트는 path-style 주소가 필요하며, 샘플/`AWSS3Client`가 이를 자동 처리한다.

### Redis (TC-8)

```bash
docker run -d --name redis-test \
  -p 6379:6379 \
  redis:7

# 접속 확인 (PONG 출력)
docker exec redis-test redis-cli ping

# 키 확인 (TC-8.3 등)
docker exec redis-test redis-cli -n 0 keys "cpptoolkit:*"
```

### 환경 정리

```bash
docker rm -f postgres-test kafka-test localstack-test redis-test
```

> Kafka 브로커가 준비되어 `test_topic`을 조회할 수 있는지 확인한 뒤 정상 전송 시험을 시작한다.
