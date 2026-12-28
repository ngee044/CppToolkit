# Class Diagram

## ThreadPool

``` mermaid
classDiagram

class JobPriorities {
	<<enumeration>>
	Top
	High
	Normal
	Low
	LongTerm
}

class Job {
	+ Job(JobPriorities, const string&, bool)
	+ Job(JobPriorities, const vector~uint8_t~&, const string&, bool)
	+ Job(JobPriorities, const function~expected~void, string~(void)~&, const string&, bool)
	+ Job(JobPriorities, bool, const function~expected~void, string~(bool)~&, const string&, bool)
	+ Job(JobPriorities, int32_t, const function~expected~void, string~(const int&)~&, const string&, bool)
	+ Job(JobPriorities, const vector~uint8_t~&, const function~expected~void, string~(const vector~uint8_t~&)~&, const string&, bool)
	~Job(void)*

	+ get_ptr(void) shared_ptr~Job~

	+ job_pool(shared_ptr~JobPool~ pool) void
	+ priority(void) const JobPriorities

	+ title(const string& new_title) void
	+ title(void) const string

	+ data(const vector~uint8_t~&) void

	+ work(void) expected~void, string~

	+ destroy(void) void

	+ to_json(void) const string

	# save(const string& folder_name) void
	# load(void) void

	# get_data(void) vector~uint8_t~&
	# get_data(void) const vector~uint8_t~&
	# get_job_pool(void) shared_ptr~JobPool~

	# working(void)* expected~void, string~

	- callback_safe_caller(void) expected~void, string~

	- string title_
	- bool use_time_stamp_
	- vector~uint8_t~ data_
	- string temporary_file_
	- JobPriorities priority_
	- weak_ptr~JobPool~ job_pool_
	- function~expected~void, string~(void)~ callback1_
	- function~expected~void, string~(bool)~ callback2_
	- function~expected~void, string~(const int&)~ callback3_
	- function~expected~void, string~(const vector~uint8_t~&)~ callback4_
}

class JobPool {
	+ JobPool(const string&);
	+ ~JobPool(void)*

	+ get_ptr(void) shared_ptr~JobPool~

	+ clear(void) void
	+ clear(JobPriorities) void
	+ uncompleted_jobs(const string&) vector~vector~uint8_t~~

	+ push(shared_ptr~Job~) expected~void, string~
	+ pop(const vector~JobPriorities~&) shared_ptr~Job~

	+ notify_callback(const function~void(JobPriorities)~&) void

	+ job_pool_title(const string&) void
	+ job_pool_title(void) const string

	+ job_count(const vector~JobPriorities~&) const size_t

	+ lock(bool) void
	+ lock(void) const bool

	- mutex mutex_
	- string job_pool_title_
	- bool lock_condition_
	- function~void(JobPriorities)~ notify_callback_
	- extract_queue(JobPriorities) JobQueues::node_type
	- discard_queue(JobQueues::node_type) void
	- discard_queued(bool) void
	- map job_queues_
}

class ThreadWorker {
	+ ThreadWorker(const vector~JobPriorities~&, const string&)
	+ ~ThreadWorker(void)*

	+ get_ptr(void) shared_ptr~ThreadWorker~

	+ start(void) expected~void, string~
	+ pause(bool) void
	+ notify_one(JobPriorities) void
	+ stop(void) expected~void, string~

	+ job_pool(shared_ptr~JobPool~) void

	+ worker_title(const string&) void
	+ worker_title(void) string

	+ priorities(void) vector~JobPriorities~
	+ priorities(const vector~JobPriorities~&) void

	- attach(const shared_ptr~JobPool~&, bool, string) bool
	- detach(void) void
	- launch(bool) expected~void, string_view~
	- activate(void) void
	- request_stop(void) void
	- remove_priority(JobPriorities) bool
	- run(stop_token) void
	- do_run(const shared_ptr~Job~&) bool

	- mutex mutex_
	- bool pause_
	- bool stopping_
	- bool detaching_
	- bool deferred_
	- weak_ptr~JobPool~ job_pool_
	- string thread_worker_title_
	- condition_variable_any condition_
	- vector~JobPriorities~ priorities_
	- jthread thread_
}

class ThreadPool {
	+ ThreadPool(const string&)
	+ ~ThreadPool(void)*

	+ get_ptr(void) shared_ptr~ThreadPool~

	+ uncompleted_jobs(const string&) vector~vector~uint8_t~~
	+ push(shared_ptr~Job~) expected~void, string~
	+ push(shared_ptr~ThreadWorker~) void
	+ add_worker(shared_ptr~ThreadWorker~) expected~void, string~
	+ remove_workers(JobPriorities) expected~size_t, string~

	+ lock(bool) void
	+ lock(void) bool

	+ thread_title(const string&) void
	+ thread_title(void) const string

	+ start(void) expected~void, string~
	+ pause(bool) void
	+ stop(bool) expected~void, string~

	+ job_pool(void) shared_ptr~JobPool~

	# notify_callback(JobPriorities) void

	- bool pause_
	- bool working_
	- mutex mutex_
	- mutex lifecycle_mutex_
	- string thread_title_
	- shared_ptr~JobPool~ job_pool_
	- vector~shared_ptr~ThreadWorker~~ thread_workers_
}

Job "1" --> "1" JobPriorities
JobPool "1" o--> "0..n" Job
ThreadWorker "1..n" --> "1" JobPool
ThreadPool "1" o--> "0..n" ThreadWorker
ThreadPool "1" --> "1" JobPool
```


## ThreadPool 사용법

CMake에서 `Thread` 타깃을 링크합니다. [ThreadSample](../Samples/ThreadSample/ThreadSample.cpp)은 워커 등록, 시작, 워커 제거, 작업 등록, 종료 순서를 보여 줍니다.

1. `Thread::ThreadWorker`에 처리할 우선순위를 순서대로 지정하고 `ThreadPool::push(worker)` 또는 `add_worker(worker)`로 등록합니다. 빈 우선순위 목록은 시작할 수 없습니다. 워커 하나는 한 풀에만 등록합니다. 같은 풀에 같은 워커를 다시 등록해도 워커 수는 늘지 않습니다.
2. `start()` 결과를 검사합니다. 워커 생성이 모두 성공한 뒤 처리를 시작하므로 시작에 실패한 경우에도 대기 작업은 유지됩니다. 시작 전에 넣은 작업도 처리할 수 있으며 실행 중 다시 시작하면 오류를 반환합니다.
3. `push(job)`의 반환값은 등록 결과입니다. 작업 콜백은 `std::expected<void, std::string>`을 반환합니다. 처리 실패는 워커가 기록합니다.
4. 풀 외부에서 `stop()`을 호출합니다. 종료 후 워커를 재사용하려면 `start()`를 호출합니다.

| 호출 | 동작 |
|---|---|
| `push(worker)` | 반환형은 `void`입니다. 등록 실패 시 경고 로그를 남깁니다. |
| `add_worker(worker)` | `std::expected<void, std::string>`으로 등록 결과를 반환합니다. 실행 중인 풀에 추가할 때는 새 워커를 즉시 시작하고, 시작에 실패하면 등록을 취소합니다. |
| `pause(true)` / `pause(false)` | 새 작업을 꺼내는 동작을 중지하거나 재개합니다. |
| `stop(false)` 또는 `stop()` | 일시 정지 중에도 모든 워커를 먼저 깨운 뒤 각 워커가 처리할 수 있는 대기 작업을 마칠 때까지 기다립니다. |
| `stop(true)` | 대기 작업을 버리고 이미 실행 중인 콜백이 끝나기를 기다립니다. |
| `remove_workers(priority)` | 해당 우선순위의 대기 큐를 분리하고 워커의 담당 목록에서 그 우선순위를 제거합니다. 담당 목록이 빈 워커는 종료합니다. 제거 중인 워커는 새 작업을 가져오지 않으며, 분리가 끝난 뒤 우선순위를 다시 설정해 등록할 수 있습니다. |

`ThreadWorker::priorities()`는 변경 중인 내부 목록을 참조하지 않도록 호출 시점의 복사본을 반환합니다. 반환값을 `auto&`로 받던 코드는 `auto`로 바꾸고, 라이브러리와 사용하는 프로그램을 함께 다시 빌드하세요.

워커는 `std::jthread`와 `std::stop_token`으로 대기를 끝냅니다. 작업 콜백은 직접 반환해야 하므로 상주 작업에는 별도 종료 신호가 필요합니다. 같은 풀의 콜백 안에서 자신의 풀을 시작·종료하거나 워커를 제거하지 마세요. 종료 중에는 새 작업 등록이 실패합니다. 자세한 검증 절차는 [로컬 테스트 하네스](../docs/harness/README.md)를 참고하세요.
