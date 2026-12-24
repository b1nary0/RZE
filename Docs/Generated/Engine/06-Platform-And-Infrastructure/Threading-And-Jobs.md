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

A pool of workers pulling from two queues, one per [lane](#background-work). `Initialize` sizes it once, from the CPU's hardware threads (`JobScheduler::ComputeWorkerCount`):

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
| `Job` | A task (`std::function`, so captures must be copyable) plus its shared completion state. |
| `JobHandle` | Stays valid however long the job or scheduler lives. `IsComplete()`; `WasAbandoned()` if the scheduler shut down before the job ran. |
| `WorkerThread` | A thread that asks the scheduler for the next job and runs it. |

On shutdown, queued jobs are abandoned (never run), running ones finish, then the workers are joined. Started in `RZE_Engine::Init()`, stopped in `BeginShutDown()` ([Engine-Startup-And-Frame-Loop.md](../02-Architecture/Engine-Startup-And-Frame-Loop.md)).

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

Both are built on `Threading::TaskQueue`: post from any thread, run everything posted so far on one thread (tasks posted meanwhile wait for the next run), and close, which drops what's pending and refuses posts until it's opened again.

## Cancelling: `CancellationToken`

A shared, cooperative cancel flag. Copies share state, so it can be captured by value into jobs and checked from any thread. Long jobs should check it and stop early (the Editor's build job passes it to the process it runs).

## Who uses all this

- **Async operations** (`Engine\Src\EngineCore\Async\`): **scene loading** reads and parses on workers, then finalizes on the main thread a slice per frame; the Editor's **Build/Launch** runs as a worker job. See [Asset-Import-Runtime.md](../05-AssetPipeline/Asset-Import-Runtime.md#async-operations).
- **`AsyncResourceBatch`** runs each resource's `LoadCPU` as a worker job, in its operation's lane.
- **Editor thumbnails** load scenes and meshes, and encode PNGs, as background work ([Thumbnails-And-File-Browser.md](../07-Editor/Thumbnails-And-File-Browser.md)).

## Key files

- `Engine\Src\EngineCore\Threading\Threading.h`, `MainThreadDispatcher.h/.cpp`, `TaskQueue.h/.cpp`, `CancellationToken.h`
- `Engine\Src\EngineCore\Threading\JobSystem\Job.h/.cpp`, `WorkerThread.h/.cpp`, `JobScheduler.h/.cpp`
- `Engine\Src\EngineCore\Async\` — operations built on top of the job system
- Tests: `UnitTests\Src\Engine\MainThreadDispatcherTests.cpp` (posting order, posts made while draining, posts from several threads, `ShutDown`), `JobSchedulerTests.cpp` (background lane limit, shutdown abandoning queued jobs, restart, `WaitForIdle`), `CancellationTokenTests.cpp`, `TaskQueueTests.cpp` (order, posts made while running, closing), `JobAsyncOperationTests.cpp` (including posted tasks running before the completion callback on success, failure and cancel, at each tick, in idle ticks, and dropped at shutdown), `AsyncOperationManagerTests.cpp` (posting in the tick an operation finishes, and posted tasks staying out of the budget). Each cross-thread wait in them gives up after 5 s (`UnitTests\Src\TestWait.h`), so a broken hand-off fails a test instead of hanging the run.
