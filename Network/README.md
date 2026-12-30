# Class Diagram

## Network

``` mermaid
classDiagram

class ConnectConditions{
	<<enumeration>>
	None
	Waiting
	Expired
	Confirmed
}

class DataModes{
	<<enumeration>>
	Binary
	File
	Message
	Connection
}

class FileModes{
	<<enumeration>>
	Start
	Success
	Failure
}

class SessionState{
	<<enumeration>>
	Create
	Handshaking
	Authenticated
	InGame
	Closing
	Closed
}

class DataHandler {
	+ DataHandler(uint16_t, uint16_t, uint16_t)
	+ ~DataHandler(void)*

	+ id(const string& new_id) void

	+ id(void) const string
	+ sub_id(void) const string

	+ start_code(char, char, char, char) void
	+ end_code(char, char, char, char) void

	+ condition(ConnectConditions, bool) void
	+ condition(void) const ConnectConditions

	+ send_binary(const vector~uint8_t~&, const string&) expected~void, string~
	+ send_message(const string&) expected~void, string~
	+ send_files(const vector~pair~string, string~~&) expected~void, string~

	# sub_id(const string&) void

	# set_self_guard(const weak_ptr~void~&) void
	# alive(void) bool
	# strand(void) shared_ptr~strand~

	# create_thread_pool(const string&) expected~void, string~
	# thread_pool(void) shared_ptr~Thread::ThreadPool~
	# destroy_thread_pool(void) void

	# buffer_size(size_t) void
	# buffer_size(void) const size_t

	# socket(shared_ptr~socket~) void
	# socket(void) shared_ptr~socket~
	# destroy_socket(void) void

	# send(DataModes, const vector~uint8_t~&) expected~void, string~

	# read_start_code(uint8_t) void
	# read_length_code(void) void
	# read_data(size_t) void
	# read_end_code(uint8_t) void

	# disconnected(bool)* void
	# received_data(DataModes, const vector~uint8_t~&)* expected~void, string~

	# finish_handshake(ConnectConditions) bool
	# handle_binary(const vector~uint8_t~&, callback) expected~void, string~
	# handle_file(const vector~uint8_t~&, FileManager&, callback) expected~void, string~
	- read_exactly(size_t, function) void

	- encode_frame(DataModes, const vector~uint8_t~&) expected~vector~uint8_t~, string~
	- enqueue_frame(const shared_ptr~ThreadPool~&, DataModes, const vector~uint8_t~&, const vector~shared_ptr~Job~~&) expected~void, string~
	- decompress_message(const vector~uint8_t~&) expected~void, string~

	# mutex mutex_
	# mutex io_completion_mutex_

	- string id_
	- string sub_id_
	- size_t buffer_size_
	- atomic~ConnectConditions~ condition_
	- uint16_t high_priority_count_
	- uint16_t normal_priority_count_
	- uint16_t low_priority_count_

	- shared_ptr~Thread::ThreadPool~ thread_pool_
	- size_t pending_file_results_
	- shared_ptr~socket~ socket_
	- shared_ptr~strand~ strand_
	- weak_ptr~void~ self_guard_

	- shared_ptr~uint8_t[]~ receiving_buffers_
	- vector~uint8_t~ start_code_tag_
	- vector~uint8_t~ end_code_tag_
	- vector~uint8_t~ received_data_
}

class NetworkClient {
	+ NetworkClient(const string&, uint16_t, uint16_t, uint16_t);
	+ ~NetworkClient(void)*

	+ get_ptr(void) shared_ptr~NetworkClient~

	+ auto_pong(bool) void

	+ start(const string&, uint16_t, size_t) bool
	+ wait_stop(uint32_t) void
	+ stop(void) void

	+ register_key(const string&) void

	+ received_connection_callback(const function~expected~void, string~(bool, bool)~&) void
	+ received_binary_callback(const function~expected~void, string~(const string&, const vector~uint8_t~&)~&) void
	+ received_message_callback(const function~expected~void, string~(const string&)~&) void
	+ received_file_callback(const function~expected~void, string~(const string&, const vector~uint8_t~&)~&) void
	+ received_files_callback(const function~expected~void, string~(const vector~string~&, const vector~pair~string, string~~&)~&) void

	# disconnected(bool) void
	# received_data(DataModes, const vector~uint8_t~&) expected~void, string~
	# request_connection(void) void

	- create_io_context(void) expected~void, string~
	- destroy_io_context(void) void

	- create_socket(const string&, uint16_t) bool
	# run(void) expected~void, string~

	- received_connection(const vector~uint8_t~&) expected~void, string~
	- received_binary(const vector~uint8_t~&) expected~void, string~
	- received_message(const vector~uint8_t~&) expected~void, string~
	- received_file(const vector~uint8_t~&) expected~void, string~
	- received_files(const vector~string~&, const vector~pair~string, string~~&) expected~void, string~

	- string server_id_
	- string registered_key_

	- unique_ptr~FileManager~ file_manager_

	- shared_ptr~io_context~ io_context_
	- map~DataModes, const function~expected~void, string~(const vector~uint8_t~&)~~ message_handlers_

	- mutex start_mutex_
	- condition_variable stop_condition_
	- bool waiting_for_stop_
	- bool tearing_down_

	- function~expected~void, string~(bool, bool)~ received_connection_callback_
	- function~expected~void, string~(const string&)~ received_message_callback_
	- function~expected~void, string~(const string&, const vector~uint8_t~&)~ received_file_callback_
	- function~expected~void, string~(const string&, const vector~uint8_t~&)~ received_binary_callback_
	- function~expected~void, string~(const vector~string~&, const vector~pair~string, string~~&)~ received_files_callback_

	- bool auto_pong_enabled_
}

class NetworkSession {
	+ NetworkSession(const string&, uint16_t, uint16_t, uint16_t, bool, uint32_t);
	+ ~NetworkSession(void)*

	+ session_id(void) SessionId
	+ session_id(SessionId) void
	+ state(void) SessionState
	+ get_ptr(void) shared_ptr~NetworkSession~

	+ heartbeat(bool, uint32_t) void
	+ set_max_missed_heartbeats(uint32_t) void

	+ start(shared_ptr~socket~, size_t) void
	+ stop(void) void

	+ register_key(const string&) void

	+ received_connection_callback(const function~expected~void, string~(const vector~uint8_t~&)~&) void
	+ received_binary_callback(const function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~&) void
	+ received_message_callback(const function~expected~void, string~(const string&, const string&, const string&)~&) void
	+ received_file_callback(const function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~&) void
	+ received_files_callback(const function~expected~void, string~(const string&, const string&, const vector~string~&, const vector~pair~string, string~~&)~&) void

	# disconnected(bool) void
	# received_data(DataModes, const vector~uint8_t~&) expected~void, string~

	- received_connection(const vector~uint8_t~&) expected~void, string~
	- received_binary(const vector~uint8_t~&) expected~void, string~
	- received_message(const vector~uint8_t~&) expected~void, string~
	- received_file(const vector~uint8_t~&) expected~void, string~
	- received_files(const vector~string~&, const vector~pair~string, string~~&) expected~void, string~

	- response_connection(bool) expected~void, string~
	- start_heartbeat(void) void

	- mutex connection_event_mutex_
	- bool server_managed_
	- SessionId session_id_
	- SessionState state_
	- string server_id_
	- string registered_key_
	- map~DataModes, const function~expected~void, string~(const vector~uint8_t~&)~~ message_handlers_

	- unique_ptr~FileManager~ file_manager_

	- shared_ptr~steady_timer~ handshake_timer_
	- atomic~bool~ stopped_

	- bool heartbeat_enabled_
	- uint32_t heartbeat_interval_sec_
	- shared_ptr~steady_timer~ heartbeat_timer_

	- atomic~uint64_t~ unanswered_pings_
	- uint32_t max_missed_heartbeats_

	- function~expected~void, string~(const vector~uint8_t~&)~ received_connection_callback_
	- function~expected~void, string~(const string&, const string&, const string&)~ received_message_callback_
	- function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~ received_file_callback_
	- function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~ received_binary_callback_
	- function~expected~void, string~(const string&, const string&, const vector~string~&, const vector~pair~string, string~~&)~ received_files_callback_
}

class NetworkServer {
	+ NetworkServer(const string&, uint16_t, uint16_t, uint16_t);
	+ ~NetworkServer(void)*

	+ get_ptr(void) shared_ptr~NetworkServer~

	+ id(const string&) void

	+ id(void) const string

	+ register_key(const string&) void

	+ heartbeat_mode(bool, uint32_t) void
	+ heartbeat_tolerance(uint32_t) void
	+ maintenance_interval(uint32_t) void

	+ start(uint16_t, size_t) expected~void, string~
	+ send_binary(const vector~uint8_t~&, const string&, const string&, const string&) expected~void, string~
	+ send_message(const string&, const string&, const string&) expected~void, string~
	+ send_files(const vector~pair~string, string~~&, const string&, const string&) expected~void, string~
	+ wait_stop(uint32_t) expected~void, string~
	+ stop(void) expected~void, string~

	+ received_connection_callback(const function~expected~void, string~(const string&, const string&, bool)~&) void
	+ received_binary_callback(const function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~&) void
	+ received_message_callback(const function~expected~void, string~(const string&, const string&, const string&)~&) void
	+ received_file_callback(const function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~&) void
	+ received_files_callback(const function~expected~void, string~(const string&, const string&, const vector~string~&, const vector~pair~string, string~~&)~&) void

	+ drop_session(const string&, const string&) void
	+ drop_sessions(const string&) void

	# received_connection(const vector~uint8_t~&) expected~void, string~
	# received_binary(const string&, const string&, const string&, const vector~uint8_t~&) expected~void, string~
	# received_message(const string&, const string&, const string&) expected~void, string~
	# received_file(const string&, const string&, const string&, const vector~uint8_t~&) expected~void, string~
	# received_files(const string&, const string&, const vector~string~&, const vector~pair~string, string~~&) expected~void, string~

	- create_io_context(uint16_t) expected~void, string~
	- destroy_io_context(void) void

	- create_thread_pool(void) expected~void, string~
	- destroy_thread_pool(void) void

	- remove_sessions(function) size_t
	- send_to_sessions(const string&, const string&, function) expected~void, string~

	- wait_connection(void) void
	- received_connection_handler(const vector~uint8_t~&) expected~void, string~
	# run(void) expected~void, string~

	- start_maintenance_job(void) void
	- stop_maintenance_job(void) void

	- string id_
	- string registered_key_

	- size_t buffer_size_

	- uint16_t high_priority_count_
	- uint16_t normal_priority_count_
	- uint16_t low_priority_count_

	- bool heartbeat_enabled_
	- uint32_t heartbeat_interval_sec_

	- mutex mutex_
	- vector~shared_ptr~NetworkSession~~ sessions_
	- size_t pending_removals_

	- condition_variable stop_condition_
	- bool waiting_for_stop_
	- bool tearing_down_

	- shared_ptr~Thread::ThreadPool~ thread_pool_
	- shared_ptr~io_context~ io_context_
	- shared_ptr~acceptor~ acceptor_
	- shared_ptr~steady_timer~ maintenance_timer_

	- uint32_t maintenance_interval_sec_
	- uint32_t heartbeat_missed_tolerance_

	- function~expected~void, string~(const string&, const string&, bool)~ received_connection_callback_
	- function~expected~void, string~(const string&, const string&, const string&)~ received_message_callback_
	- function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~ received_file_callback_
	- function~expected~void, string~(const string&, const string&, const string&, const vector~uint8_t~&)~ received_binary_callback_
	- function~expected~void, string~(const string&, const string&, const vector~string~&, const vector~pair~string, string~~&)~ received_files_callback_
}

class SendingJob{
	+ SendingJob(shared_ptr~socket~, const vector~uint8_t~&, const vector~uint8_t~&, const vector~uint8_t~&, size_t)
	+ ~SendingJob(void)*

	- working(void) expected~void, string~

	- send_start(void) expected~void, string~
	- send_length(const uint64_t&) expected~void, string~
	- send_data(const vector~uint8_t~&) expected~void, string~
	- send_end(void) expected~void, string~

	- vector~uint8_t~ start_code_
	- vector~uint8_t~ end_code_
	- size_t buffer_size_
	- shared_ptr~socket~ socket_
}

class ReceivingJob{
	+ ReceivingJob(const vector~uint8_t~&, const function~expected~void, string~(DataModes, const vector~uint8_t~&)~&)
	+ ~ReceivingJob(void)*

	- working(void) expected~void, string~

	- function~expected~void, string~(DataModes, const vector~uint8_t~&)~ receiving_callback_
}

class ConnectionJob{
	+ ConnectionJob(bool, bool, const function~expected~void, string~(bool, bool)~&)
	+ ~ConnectionJob(void)*

	- working(void) expected~void, string~

	- bool condition_
	- bool by_itself_
	- function~expected~void, string~(bool, bool)~ connection_callback_
}

class FileSendingJob{
	+ FileSendingJob(const vector~uint8_t~&, const function~expected~void, string~(DataModes, const vector~uint8_t~&)~&)
	+ ~FileSendingJob(void)*
	- make_packet(guid, index, message, contents) vector~uint8_t~

	- working(void) expected~void, string~

	- function~expected~void, string~(DataModes, const vector~uint8_t~&)~ sending_callback_
}

DataHandler <|-- NetworkClient
DataHandler <|-- NetworkSession

DataModes o-- DataHandler
SendingJob o-- DataHandler
ReceivingJob o-- DataHandler
ConnectionJob o-- DataHandler
FileSendingJob o-- DataHandler

ConnectConditions o-- DataHandler
ConnectConditions o-- NetworkServer

NetworkServer --o NetworkSession
```

다이어그램은 암호화 옵션을 끈 구성입니다. `USE_ENCRYPT_LIBS=ON`에서는 [NetworkSession 생성자](NetworkSession.h)의 두 번째 인자로 `bool encrypt`를 전달합니다. `DataHandler`를 상속한 코드는 `create_thread_pool()`의 반환형이 `std::expected<void, std::string>`으로 변경되었으므로 라이브러리와 함께 다시 빌드하고 기동 결과를 확인하세요.

## 서버와 클라이언트 실행

저장소 루트에서 `./build.sh`를 실행한 뒤 두 터미널에서 각각 아래 명령을 실행합니다.

```bash
./build/bin/NetworkServerSample --server_port 9090
```

```bash
./build/bin/NetworkClientSample --server_ip 127.0.0.1 --server_port 9090
```

[서버 예제](../Samples/NetworkServerSample/NetworkServerSample.cpp)는 받은 메시지의 ID와 세션별 하위 ID를 사용해 해당 클라이언트에 바이너리로 응답합니다. [클라이언트 예제](../Samples/NetworkClientSample/NetworkClientSample.cpp)는 연결이 확인되면 `echo`를 전송하고 바이너리 응답을 받을 때마다 메시지를 다시 보냅니다. 서버에서 `received_message: echo`, 클라이언트에서 `received_binary: echo`를 확인합니다.

## 애플리케이션에서 사용하는 순서

1. `std::make_shared`로 서버와 클라이언트를 만들고 같은 등록 키, 콜백, 하트비트 옵션을 설정합니다. 서버는 빈 ID와 ASCII 제어 문자가 들어 있는 ID를 거부합니다. 승인 응답을 송신 큐에 넣은 뒤에 해당 세션으로 일반 메시지를 보낼 수 있습니다. 각 콜백은 `std::expected<void, std::string>`을 반환합니다.
2. `NetworkServer::start(port, buffer_size)`의 결과는 `std::expected<void, std::string>`입니다. `NetworkClient::start(host, port, buffer_size)`의 결과는 `bool`입니다. 각자 워커를 시작하지 못하면 오류 또는 `false`를 반환합니다. 클라이언트의 연결 콜백에서 승인 여부를 확인한 다음 데이터를 보냅니다.
3. 서버에서 `send_message`, `send_binary`, `send_files` 호출 시 ID와 하위 ID를 모두 생략하면 전체 세션으로 보냅니다. 대상이 0개여도 전체 송신은 성공합니다. ID만 지정하면 해당 ID의 모든 세션을, 하위 ID도 지정하면 해당 세션을 선택합니다. 일치하는 세션이 없거나 하위 ID만 지정하면 오류를 반환합니다.
4. 종료 요청은 제어 스레드에서 처리합니다. 샘플은 `boost::asio::signal_set`으로 SIGINT와 SIGTERM을 받아 `stop()`을 호출합니다. 콜백에서 현재 워커를 조인하는 `stop()`, `drop_session()`, `drop_sessions()`를 직접 호출하면 교착할 수 있습니다.
5. 별도 스레드가 `wait_stop(seconds)`으로 대기 중이면 `stop()`이 종료를 통지하고 대기 스레드가 정리합니다. 0초는 무기한 대기입니다. 양수이면 시간 만료 시에도 정리합니다. 클라이언트는 정리가 시작된 뒤에 대기해도 해당 연결의 정리가 끝난 후 반환합니다. 서버의 중복 대기 요청은 오류를 반환합니다.
6. 서버는 세션별 연결과 종료 통지를 서버 워커에서 순서대로 처리합니다. `NetworkSession`을 직접 생성하는 경우 콜백은 세션 워커에서 실행됩니다. 같은 세션 객체를 재사용할 때는 `stop()`을 마친 뒤 새 소켓으로 `start()`를 호출합니다.

하트비트를 활성화하면 서버는 연결 승인 직후 첫 ping을 보내고 한 주기 동안 pong을 기다립니다. pong을 받으면 미응답 횟수를 초기화합니다. 응답 없이 `heartbeat_tolerance`에 지정한 횟수만큼 주기가 지나면 세션을 종료합니다. 송신 큐가 가득 차 ping을 등록하지 못한 주기도 포함합니다. 주기 2초, 허용 횟수 2라면 첫 ping부터 약 4초입니다.

## 프레임과 파일 수신

`start`의 `buffer_size`는 한 번에 읽고 쓰는 데이터 크기입니다. 최솟값은 8바이트이며 TCP 송수신 버퍼 관리는 운영체제에 맡깁니다. 클라이언트와 서버의 각 세션은 수신 프레임을 복원해야 하므로 `low_priority_count`를 0으로 지정해도 `Low` 워커를 1개 사용합니다.

- `send_message`와 `send_binary`는 호출 중에 프레임을 만들고 크기를 검사합니다. 각 세션에서 성공은 송신 큐 등록을 뜻합니다. 소켓 쓰기는 워커가 수행하며 상대방의 수신 여부는 별도로 확인해야 합니다.
- 바이너리 프레임은 설명과 본문 필드를 각각 하나씩 포함해야 합니다. 두 필드 모두 0바이트를 허용합니다. 필드가 잘리거나 뒤에 바이트가 남은 프레임은 수신 콜백을 호출하지 않고 거부합니다.
- 전송 프레임과 압축을 푼 데이터의 한도는 각각 8 MiB입니다. 모드, 길이, 파일 설명, 암호화와 압축에 따른 크기 변화까지 반영하므로 파일을 담을 수 있는 실제 크기는 이보다 작습니다.
- `send_files`는 시작 프레임과 각 파일의 결과 프레임을 합쳐 연결당 송신 대기 한도 1,024개를 적용합니다. 파일을 읽고 인코딩하는 동안에도 해당 결과가 차지할 자리를 유지합니다. 파일 목록이 비거나, 실패 통지에 필요한 설명을 한 프레임에 담을 수 없으면 전송 시작 전에 오류를 반환합니다.
- `send_files`는 상대 경로 첫 글자인 U+FEFF를 파일명의 일부로 보존합니다.
- 송수신 양쪽에서 한 번에 1~1,023개의 파일을 허용합니다. 수신 측은 각 인덱스를 한 번씩 처리합니다. 빈 파일에는 길이가 0인 본문 필드가 필요합니다. 읽지 못했거나 한도를 넘긴 파일은 실패 목록에 포함됩니다.
- `received_file_callback`은 파일별로 실행되며 완료 순서는 달라질 수 있습니다. `received_files_callback`에서 실패한 설명과 성공한 설명·임시 경로 쌍을 확인합니다. 전달받은 임시 파일은 사용 후 애플리케이션에서 옮기거나 삭제합니다. 두 샘플은 파일별 콜백에서 임시 파일을 삭제하므로 전체 완료 시점에는 경로만 남습니다.

[로컬 테스트 하네스](../docs/harness/README.md)와 [샘플 시험 절차](../docs/sample_test_cases.md)의 TC-2.1~2.10에서 전송, 재접속, 타이머, 종료를 확인할 수 있습니다.
