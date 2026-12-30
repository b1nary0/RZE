# Threading & Job System

RZE runs on a few kinds of threads:

```mermaid
%%{init: {'flowchart': {'subGraphTitleMargin': {'top': 6, 'bottom': 10}}, 'themeCSS': '.labelBkg, .edgeLabel { background-color: var(--background-primary) !important; } .messageText, .labelText, .loopText { paint-order: stroke; stroke: var(--background-primary); stroke-width: 12px; stroke-linejoin: round; }'}}%%
flowchart TD
    subgraph Main["Main thread, each frame"]
        D["Step 1<br/>MainThreadDispatcher::Drain()<br/>runs tasks posted by workers"]
        U["Step 2<br/>AsyncOperationManager::Tick()<br/>then the UI, app and scene"]
        R["Step 3<br/>RenderEngine queues<br/>this frame's draw commands"]
        I["Step 4<br/>TickIdle() with spare time,<br/>then sleep until the next frame"]
        D --> U --> R --> I
    end
    J["Worker threads (4 to 16)<br/>JobScheduler jobs:<br/>file I/O, parsing, builds"]
    X["Render thread<br/>runs last frame's<br/>commands on D3D11"]
    U -->|"PushJob"| J
    J -.->|"Post(task)"| D
    R -->|"DevicePresent"| X
```

- The **main thread** owns the engine: scenes, components, `ResourceHandler`, ImGui and render submission. Most engine state is main-thread only.
- **Worker threads** do work that doesn't touch engine state: reading and parsing files, decoding textures, running build scripts.
- The **render thread** owns the D3D11 device and executes queued render commands (see [Low-Level-Renderer-Module.md](../04-Rendering/Low-Level-Renderer-Module.md)).

**Which thread is the main thread** is recorded once, in `Utils/Threading.h` (namespace `Threading`, the home for threading concepts every module shares). `RZE_Engine::Run` calls `Threading::SetMainThread()` before anything else (the unit tests' `main` does too); calling it again from another thread asserts. `Threading::IsMainThread()` is lock-free, so it's cheap enough for every log line (`TraceLogLine` uses it to send worker lines through the dispatcher) and every main-thread assert. Rendering uses the same identity, since it can see Utils but not the Engine: `RenderThread`'s controlling calls and `Renderer`'s use of its command arenas assert it ([Low-Level-Renderer-Module.md](../04-Rendering/Low-Level-Renderer-Module.md#threads)).

## The job system (`Engine\Src\EngineCore\Threading\JobSystem\`)

A pool of workers pulling from two queues, one per [lane](#background-work). `Initialize` sizes it once, from the CPU's hardware threads (`JobScheduler::ComputeWorkerCount`) unless `-workers` [gives the number](#choosing-the-number--workers):

- Each **dedicated thread** keeps one. They're listed in `EDedicatedThread` (`JobScheduler.h`): main and render today. A new thread of that kind, such as audio, gets a line there, and the pool adjusts.
- **One more stays free** (`k_spareThreadCount`) for the OS, the graphics driver and other programs.
- **The workers get the rest,** from 4 (`k_minWorkerCount`) to 16 (`k_maxWorkerCount`).

| Hardware threads | Workers | Background jobs at once |
|---|---|---|
| 4, or unknown | 4 | 2 |
| 8 | 5 | 2 |
| 16 | 13 | 6 |
| 32 | 16 | 8 |

It's only a count: no thread is pinned, and the OS decides what runs where. On a 4-thread CPU the minimum wins, so there are more threads than the CPU has. Idle workers sleep. The log says what was chosen: "Job system started: 16 workers for 32 hardware threads".

| Type | What it is |
|---|---|
| `JobScheduler` | Singleton (`JobScheduler::Get()`). `PushJob(task, lane = Foreground)` from any thread returns a `JobHandle` (ignore it for fire-and-forget). `Wait(handle)` blocks until a job is done; `WaitForIdle()` until both queues are empty and nothing is running. |
| `Job` | A task (`UniqueFunction<void()>`) plus its shared completion state. The task is move-only, so it can capture things that can't be copied, and queuing it never copies its captures. A task kept in a variable has to be moved in: `PushJob(std::move(task))`. |
| `JobHandle` | Stays valid however long the job or scheduler lives. `IsComplete()`; `WasAbandoned()` if the scheduler shut down before the job ran. |
| `WorkerThread` | A thread that asks the scheduler for the next job and runs it. |

On shutdown, queued jobs are abandoned (never run), running ones finish, then the workers are joined. Started in `RZE_Engine::Init()`, stopped in `BeginShutDown()` ([Engine-Startup-And-Frame-Loop.md](../02-Architecture/Engine-Startup-And-Frame-Loop.md)).

### Choosing the number: `-workers`

`-workers <n>` starts that many workers instead, in the Editor, the Game and EditorHarness, in every build configuration. It's limited to 2 (`k_fewestWorkerCount`) to 16, so the background lane always has a worker and so does the foreground. 0, or a value that isn't a number, leaves the CPU's own count.

It's for testing. The engine always counts the whole CPU's threads, even when it's only allowed to run on some of them, so a test that imitates a smaller CPU has to give the worker count too.

### No thread has a priority

Every thread runs at the priority the OS gives it. That was decided from measurements on Linux ([RZE-388](https://linear.app/rze/issue/RZE-388)), with Sponza drawn at 144 fps (6.94 ms a frame) while the workers decoded textures:

| Hardware threads | Workers | p99 with background jobs | p99 with foreground jobs |
|---|---|---|---|
| 4 | 4 | 6.95 ms | 7.56 ms |
| 8 | 5 | 6.95 ms | 6.95 ms |
| 16 | 13 | 6.95 ms | 6.95 ms |

- **Background jobs didn't move p99 at any size.** Their limit of half the workers leaves room for the main and render threads.
- **At 4 hardware threads, foreground jobs make a few frames 1 to 3 ms late.** Two workers brought p99 to 7.04 ms, but ran 36% fewer jobs a second, so the minimum stays at 4.
- **Beside another program that uses the whole CPU,** p99 rose at every size, to between 9.8 and 11.6 ms.
- **Lowering a priority has a risk.** A worker that holds a lock, such as the log file's, can be kept off the CPU while the main thread waits for that lock. On Linux an ordinary user also can't raise a priority, or undo most ways of lowering one.

**Windows looks different at 4 hardware threads** ([RZE-401](https://linear.app/rze/issue/RZE-401)). These numbers are only indicative: the Editor's window was without the focus in all but the first run at 8 hardware threads, and Windows favours the focused program.

| Hardware threads | Workers | p99 with background jobs | p99 with foreground jobs |
|---|---|---|---|
| 4 | 4 | 6.96 ms | 17.73 ms |
| 8 | 5 | 6.96 ms | 6.96 ms |
| 16 | 13 | 6.96 ms | 6.97 ms |

- **At 4, the main thread waited for a CPU** about half of the time while foreground jobs ran. Three short trials with the focus gave a p99 of 7, 20 and 33 ms, so it varies a lot from run to run.
- **Raising the main thread by one step** brought p99 to 7.04 ms, with 3% fewer jobs a second. It's proposed for Windows only, once runs with the focus confirm the problem ([RZE-425](https://linear.app/rze/issue/RZE-425)).
- **Lowering the workers** helped as much, but beside another busy program their jobs almost stopped (from 105 a second to 1).

The CPU was the same model on both, a fast one limited to fewer threads, so a real 4-thread CPU has less time to spare. To measure again, use [`threadtest`](../07-Editor/EditorHarness-And-Drivers.md#threads-under-load-threadtest), which both drivers have.

### Waiting from a worker

Don't `Wait()` from a worker on a job that might be queued behind you; if every worker does that, none is left to run it, and they deadlock.

## Background work

Some work nobody is waiting on, such as rendering thumbnails, shouldn't slow down work someone is waiting on, such as opening a scene. Two things keep it out of the way:

| | Foreground | Background |
|---|---|---|
| **Jobs** (`Threading::EJobLane`) | Taken first | A worker only takes one when no foreground job is queued, and background jobs run on **at most half the workers** (`GetMaxActiveBackgroundJobs()`), which leaves the rest for foreground jobs. Long foreground jobs can still fill the pool |
| **Async operations** (`EAsyncOperationFlags::Background`) | Ticked first, sharing the 8 ms budget | Ticked after, with 2 ms and a quarter of the upload allowance of their own; their `PushWorkerJob`s go to the background lane |

An operation flagged `Background` gets both automatically. A paced frame's spare time also goes to async operations (`AsyncOperationManager::TickIdle`), foreground first, so background work takes up idle time before the main thread sleeps. See [Asset-Import-Runtime.md](../05-AssetPipeline/Asset-Import-Runtime.md#async-operations) for the flags.

## Getting back to the main thread

Worker code hands results back by posting a task to run on the main thread, so it never touches main-thread-only state. There are two places to post, depending on whether the work belongs to an async operation.

**An operation's own work: `AsyncOperation::PostToMainThread`**

```cpp
operation.PostToMainThread(task);   // any thread; from a JobAsyncOperation's work: context.PostToMainThread(task)
```

The operation keeps its own queue. `AsyncOperationManager` runs every operation's queue at the start of `Tick()` and `TickIdle()`, before the frame's budgets start timing, so the tasks don't take the operations' time. Once an operation's worker jobs have ended, it runs the queue again until it's empty (at most 64 rounds, then an assert), closes it, and finishes the operation. So every task a job posted runs **before the completion callback**, whether the operation succeeds, fails or is cancelled, and while the operation still exists: tasks can capture it. A post after that asserts and is dropped. At shutdown the queue is dropped without running. The Editor's build posts its output lines this way, so "Build Game succeeded" always comes after the last of them.

**Anything else: `MainThreadDispatcher`**

```cpp
Threading::MainThreadDispatcher::Get().Post(task);   // any thread
```

Posted tasks run on the main thread, in the order they were posted, at the start of the next frame (`RZE_Engine::PreUpdate`). Tasks posted while draining run the following frame. The engine's log marshalling uses it: log lines from worker threads reach `DebugServices` this way. After `ShutDown()` it drops what's pending and refuses posts until `Initialize()`.

Both are built on `Threading::TaskQueue` (in Utils, so Rendering can use it too): post from any thread, run everything posted so far on one thread (tasks posted meanwhile wait for the next run), and close, which drops what's pending and refuses posts until it's opened again.

## Results that arrive later: `AsyncResult`

`Threading::AsyncResult<T>` (in Utils) is the result of work that finishes later. **Nothing uses it yet:** async operations, jobs and GPU readbacks move to it in later steps ([RZE-347](https://linear.app/rze/issue/RZE-347)).

| Type | What it is |
|---|---|
| `AsyncResultWriter<T>` | Held by the code doing the work. Resolves the result once: `Succeed(value)`, `Fail(error)` or `Cancel()`. If it's destroyed first, the result is cancelled, so dropped work never leaves anyone waiting. Any thread can use it, but only one at a time. |
| `AsyncResult<T>` | Held by whoever is waiting. Copies refer to the same result. `IsResolved()` is true once it succeeded, failed or was cancelled, from any thread. `Then(queue, function)` runs the function from that `TaskQueue`, on the main thread, whatever the outcome. |
| `AsyncContinuation` | What `Then` returns. Destroying it detaches the function, even if it was already queued. |

- **Resolving never calls a continuation.** It only queues it, so a worker can resolve a result safely.
- **The `AsyncContinuation` is the only owner of the function.** So whatever the function captured is always destroyed on the main thread, and detaching needs no lock.
- **An empty result never resolves.** A default-constructed one has no work behind it (`IsValid()`). An empty `JobHandle` is the opposite: it counts as complete.

## Cancelling: `CancellationToken`

A shared, cooperative cancel flag. Copies share state, so it can be captured by value into jobs and checked from any thread. Long jobs should check it and stop early (the Editor's build job passes it to the process it runs).

## Who uses all this

- **Async operations** (`Engine\Src\EngineCore\Async\`): **scene loading** reads and parses on workers, then finalizes on the main thread a slice per frame; the Editor's **Build/Launch** runs as a worker job. See [Asset-Import-Runtime.md](../05-AssetPipeline/Asset-Import-Runtime.md#async-operations).
- **`AsyncResourceBatch`** runs each resource's `LoadCPU` as a worker job, in its operation's lane.
- **Editor thumbnails** load scenes and meshes, and encode PNGs, as background work ([Thumbnails-And-File-Browser.md](../07-Editor/Thumbnails-And-File-Browser.md)).

## Key files

- `Engine\Src\EngineCore\Threading\Threading.h`, `MainThreadDispatcher.h/.cpp`, `CancellationToken.h`
- `Utils\Src\Utils\Threading\TaskQueue.h/.cpp`, `AsyncResult.h/.cpp`, and `Utils\Src\Utils\UniqueFunction.h`
- `Engine\Src\EngineCore\Threading\JobSystem\Job.h/.cpp`, `WorkerThread.h/.cpp`, `JobScheduler.h/.cpp`
- `Engine\Src\EngineCore\Async\` — operations built on top of the job system
- Tests: `UnitTests\Src\Engine\MainThreadDispatcherTests.cpp` (posting order, posts made while draining, posts from several threads, `ShutDown`), `JobSchedulerTests.cpp` (worker counts, background lane limit, shutdown abandoning queued jobs, restart, `WaitForIdle`), `CancellationTokenTests.cpp`, `JobAsyncOperationTests.cpp` (including posted tasks running before the completion callback on success, failure and cancel, at each tick, in idle ticks, and dropped at shutdown), `AsyncOperationManagerTests.cpp` (posting in the tick an operation finishes, and posted tasks staying out of the budget). Each cross-thread wait in them gives up after 5 s (`UnitTests\Src\TestWait.h`), so a broken hand-off fails a test instead of hanging the run.
- Tests in `UnitTests\Src\Utils\`: `TaskQueueTests.cpp` (order, posts made while running, closing, never copying a task), `UniqueFunctionTests.cpp`, `AsyncResultTests.cpp` (outcomes, order, detaching, closed queues, main-thread asserts, and threads resolving results while others attach, detach or poll)
