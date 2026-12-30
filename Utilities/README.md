# Class Diagram

## Logger

``` mermaid
classDiagram

class LogTypes {
	<<enumeration>>
	None
	Exception
	Error
	Warning
	Information
	Debug
	Sequence
	Parameter
	Packet
}

class Log {
	+ Log(const LogTypes&, const optional~time_point~high_resolution_clock~~&)
	+ ~Log(void)*

	+ log_type(void) LogTypes
	+ to_json(void)* string
	+ to_string(void)* string

	# time_stamp(void) string
	# create_json(const string&) string
	# create_message(const string&) string
	# start_time_flag(void) optional~time_point~high_resolution_clock~~

	- LogTypes log_type_
	- time_point time_point_
	- time_point~high_resolution_clock~ end_time_flag_
	- optional~time_point~high_resolution_clock~~ start_time_flag_
}

class StringLog {
	+ StringLog(const LogTypes&, const string&,
		const optional~time_point~high_resolution_clock~~&)
	+ ~StringLog(void)*

	+ to_json(void)* string
	+ to_string(void)* string

	- string log_message_
}

class WStringLog {
	+ WStringLog(const LogTypes&, const wstring&,
		const optional~time_point~high_resolution_clock~~&)
	+ ~WStringLog(void)*

	+ to_json(void)* string
	+ to_string(void)* string

	- wstring log_message_
}

class U16StringLog {
	+ U16StringLog(const LogTypes&, const u16string&,
		const optional~time_point~high_resolution_clock~~&)
	+ ~U16StringLog(void)*

	+ to_json(void)* string
	+ to_string(void)* string

	- u16string log_message_
}

class U32StringLog {
	+ U32StringLog(const LogTypes&, const u32string&,
		const optional~time_point~high_resolution_clock~~&)
	+ ~U32StringLog(void)*

	+ to_json(void)* string
	+ to_string(void)* string

	- u32string log_message_
}

class Logger {
	- Logger(void)

	+ ~Logger(void)

	+ life_cycle(uint16_t) void
	+ life_cycle(void) uint16_t

	+ max_file_size(size_t) void
	+ max_file_size(void) size_t

	+ max_lines(size_t) void
	+ max_lines(void) size_t

	+ locale_mode(const locale&) void
	+ locale_mode(void) locale

	+ log_root(const string&) void
	+ log_root(void) string

	+ file_mode(const LogTypes&) void
	+ file_mode(void) LogTypes

	+ console_mode(const LogTypes&) void
	+ console_mode(void) LogTypes

	+ database_mode(bool) void
	+ database_mode(void) bool

	+ write_interval(uint16_t) void
	+ write_interval(void) uint16_t

	+ set_notification_for_database(const function~bool(const string&, const vector~string~&)~&) void

	+ start(const string&) void

	+ chrono_start(void) time_point~high_resolution_clock~

	+ write(const LogTypes&, const string&,
		const optional~time_point~high_resolution_clock~~&) void
	+ write(const LogTypes&, const wstring&,
		const optional~time_point~high_resolution_clock~~&) void
	+ write(const LogTypes&, const u16string&,
		const optional~time_point~high_resolution_clock~~&) void
	+ write(const LogTypes&, const u32string&,
		const optional~time_point~high_resolution_clock~~&) void

	+ stop(void) void

	- run(stop_token) void
	- write_log(const vector~shared_ptr~Log~~&) void
	- convert_log(const vector~shared_ptr~Log~~&, bool) tuple~vector~string~, vector~string~, vector~string~~
	- write_console(const vector~string~&) void
	- write_file(const string&, const vector~string~&) deque~string~
	- backup_file(const string&, const string&) void
	- backup_file(const deque~string~&, const string&) void
	- check_life_cycle(void) void

	- mutex mutex_
	- condition_variable_any condition_
	- optional~jthread::id~ joining_

	- atomic~bool~ database_mode_
	- bool file_backup_mode_
	- atomic~uint16_t~ write_interval_
	- atomic~size_t~ max_lines_

	- atomic~LogTypes~ file_mode_
	- atomic~LogTypes~ console_mode_

	- locale locale_
	- string log_name_
	- string log_root_
	- atomic~size_t~ max_file_size_
	- atomic~uint16_t~ life_cycle_period_
	- vector~shared_ptr~Log~~ messages_

	- shared_ptr~DatabaseNotification~ notification_
	- jthread thread_

	+ handle(void)$ Logger&
	+ destroy(void)$ void

	- unique_ptr~Logger~$ handle_
	- once_flag$ once_
}

class File {
	+ File(void)
	+ File(const string&, const openmode&)
	+ File(const string&, const openmode&, const locale&)
	+ ~File(void)

	+ open(const string&, const openmode&) expected~void, string~
	+ open(const string&, const openmode&, const locale&) expected~void, string~

	+ write_bytes(const uint8_t*, size_t) expected~void, string~
	+ write_bytes(const deque~uint8_t~&) expected~void, string~
	+ write_bytes(const vector~uint8_t~&) expected~void, string~
	+ write_lines(const deque~string~&, bool) expected~void, string~
	+ write_lines(const vector~string~&, bool) expected~void, string~
	+ read_bytes(void) expected~vector~uint8_t~, string~
	+ read_bytes(size_t, size_t) expected~vector~uint8_t~, string~
	+ read_lines(bool) expected~deque~string~, string~
	+ close(void) void
	+ replace(const string&, writer, openmode, const locale&)$ expected~void, string~

	+ compression(const string&, uint16_t)$ expected~void, string~
	+ decompression(const string&, uint16_t)$ expected~void, string~

	- fstream stream_
	- string file_path_
	- openmode openmode_
}

class Folder {
	+ Folder(void)
	+ ~Folder(void)

	+ create_folder(const string&) expected~void, string~
	+ delete_folder(const string&) expected~void, string~
	+ get_folders(const string&, bool) expected~vector~string~, string~
	+ get_files(const string&, bool, const vector~string~&) expected~vector~string~, string~

	+ compression(const string&, const string&, bool, const vector~string~&, uint16_t)$ expected~void, string~
	+ decompression(const string&, const string&, uint16_t)$ expected~void, string~
}

class Compressor {
	+ compression(const vector~uint8_t~&, uint16_t)$ expected~vector~uint8_t~, string~
	+ decompression(const vector~uint8_t~&, uint16_t)$ expected~vector~uint8_t~, string~
	+ decompression(const vector~uint8_t~&, uint16_t, size_t)$ expected~vector~uint8_t~, string~
}

StringLog --|> Log
WStringLog --|> Log
U16StringLog --|> Log
U32StringLog --|> Log

Log "1" --> "1" LogTypes

Logger "1" o--> "0..n" Log
Logger "1" --> "1" LogTypes
```

## Logger 사용법

```cpp
#include "Logger.h"

using namespace Utilities;

auto main(void) -> int
{
	auto& logger = Logger::handle();
	logger.file_mode(LogTypes::None);
	logger.console_mode(LogTypes::Information);
	logger.start("LogSample");
	logger.write(LogTypes::Information, "Ready");
	logger.stop();
	Logger::destroy();
	return 0;
}
```

- 로그 레벨은 `LogTypes`로 지정합니다. [Log.cpp](Log.cpp)의 `type_name()`은 레벨별 이름을 상수 배열에서 조회하고, 이름이 비어 있으면 JSON의 `message_type` 필드를 생략합니다.
- 파일과 콘솔을 모두 끈 상태에서 DB로만 보내려면 시작 전에 `database_mode(true)`와 `set_notification_for_database(...)`를 함께 설정합니다.
- `start()` 전에 전달한 메시지와 `stop()` 후의 메시지는 대기열에 저장하지 않습니다. `stop()`은 이미 받은 메시지의 처리를 기다립니다. 모든 워커가 종료된 뒤 프로세스를 마칠 때 한 번 `Logger::destroy()`를 호출합니다.
- `log_root()`의 보존 기간 정리는 현재 로그 이름에 해당하는 `<이름>_YYYY-MM-DD.log` 일반 파일에 적용합니다. 다른 이름의 로그와 심볼릭 링크는 유지합니다.

## 압축 및 파일 입출력

`Compressor::compression(data, block_bytes)`와 `Compressor::decompression(data, block_bytes)`는 성공 시 바이트 벡터를, 실패 시 오류 문자열을 담은 `std::expected`를 반환합니다. 기본 블록 크기는 1024바이트입니다. 잘린 블록과 길이 불일치는 오류이며 일부만 복원된 데이터를 반환하지 않습니다. `decompression(data, block_bytes, max_output_bytes)`로 누적 복원 크기를 제한할 수 있습니다.

`Folder::decompression()`에는 다른 프로세스가 변경하지 않는 전용 디렉터리를 지정합니다. 아카이브의 각 항목은 상대 경로와 데이터가 모두 유효할 때 복원합니다. 상위 디렉터리로 이동하거나 하위 심볼릭 링크 또는 다중 하드 링크를 거치는 항목은 거부합니다. 정상 항목은 같은 이름의 일반 파일을 덮어쓰며 이후 오류가 발생해도 앞서 복원한 항목은 유지합니다.

`File::replace(path, writer)`는 대상과 같은 디렉터리에 임시 파일을 배타적으로 생성합니다. `writer(File&)`가 성공을 반환하고 파일을 닫는 데 성공한 뒤에만 대상을 교체합니다. 콜백에서 파일을 다시 열거나 닫지 마세요. 파일 변환, 폴더 묶기와 복원, 줄 수 제한 로그, S3 다운로드, DatabaseClient의 결과 저장에 이 방식을 사용합니다.

대상은 쓰기 가능한 일반 파일이거나 새 경로여야 합니다. 심볼릭 링크·다중 하드 링크·특수 파일은 교체할 수 없습니다. 기존 파일의 일반 권한 비트를 적용하고 POSIX에서 소유자나 그룹이 바뀌면 거부합니다. ACL과 확장 속성은 복제하지 않습니다. 같은 디렉터리에 파일을 생성하고 교체할 권한이 필요하며, 다른 작성자가 경로를 바꾸지 않는 환경을 사용하세요. 정전 시 저장 장치의 영속성까지 보장하지 않습니다.

폴더 묶기와 복원은 파일 이름 첫 글자의 U+FEFF를 보존합니다. 아카이브가 입력이나 복원할 파일과 겹치면 오류를 반환합니다. `Folder::compression`과 `Folder::decompression`의 `block_bytes` 인자는 호환성을 위해 유지하며 현재 묶음 형식에는 사용하지 않습니다.

경로를 받는 `File` 생성자는 스트림을 열어 둡니다. 열기 실패를 직접 확인하려면 기본 생성 후 `open()` 결과를 검사합니다. `std::ios::in | std::ios::out`으로 연 파일은 끝까지 읽은 다음에도 쓸 수 있습니다.

바이너리 파일 전체를 읽는 `read_bytes()`와 줄을 읽는 `read_lines()`는 처음 확인한 파일 끝과 실제 읽기 결과가 다르면 오류를 반환합니다. 범위를 지정한 `read_bytes(index, size)`는 파일 끝까지 읽은 바이트만 반환할 수 있습니다. 검증 절차는 [로컬 테스트 하네스](../docs/harness/README.md)를 참고하세요.

## 문자열과 인자 처리

`Converter`는 Boost.Nowide의 UTF 변환을 사용합니다. UTF-8, UTF-16, UTF-32와 `wchar_t` 사이에서 문자열 길이를 기준으로 내장 NUL을 보존하고 유효하지 않은 입력을 U+FFFD로 대체합니다. 기존 `std::locale` 매개변수는 유지하지만 사용자 정의 `codecvt` 변환 규칙은 적용하지 않습니다.

`ArgumentParser`는 `--key value`와 `--key=value`를 인식합니다. 옵션 뒤에 값이 없거나 다음 옵션이 오면 빈 문자열로 저장합니다. 값 자체가 `--`로 시작할 때는 `--key=--value`로 전달하세요.

정수 변환은 앞뒤 공백과 선행 `+`를 허용합니다. 빈 값, 숫자 뒤의 문자, 범위 초과 또는 부호 없는 형식의 음수는 `std::nullopt`를 반환합니다. 옵션 생략과 잘못된 값을 구분할 때는 `to_string()`으로 입력 유무도 확인하세요.
