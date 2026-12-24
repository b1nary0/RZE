# Memory Management

RZE has two independent pieces of custom memory management: an unused general allocator in `Engine`, and `MemArena` in `Utils`, which backs every render command. They don't share code and are worth telling apart.

## `Engine\Src\EngineCore\Platform\Memory\BlockAllocator` — early-stage, not wired in

- `IAllocator` — interface: `Init`, `Allocate`, `Free`.
- `BlockAllocator : public IAllocator` — a source comment describes it as a "Buddy Block allocation algorithm," but the current implementation is closer to a simple bump/stack allocator (`mStackPtr`, tagged "tmp for testing" in a comment) over a fixed pool (`mPool`, default `ALLOCATOR_DEFAULT_FIXED_SIZE_KB` = 64KB, 32-byte alignment).
- **Not currently used anywhere else in the engine** — `ResourceHandler` and general engine allocations still use raw `new`/`delete`. Treat this as scaffolding for a future allocation strategy, not the engine's actual memory model today.
- `Memory.h` defines `RZE_NEW`/`RZE_DEL` macros, currently just plain `new;`/`delete;` — placeholders for future allocation tracking, not yet doing anything beyond what a bare `new`/`delete` would do.

## MemArena

`Utils\Src\Utils\Memory\MemArena` is a general-purpose linear arena, for memory that's all freed together. Allocations come one after another from a single buffer.

- `MemArena(name, size)` makes the buffer. The name identifies the arena in the log.
- `Alloc(size[, alignment])` returns zeroed memory. `AllocType<T>()` makes a `T` in it.
- `Reset()` frees everything at once. It doesn't call destructors, so the owner must if a type needs it. The render thread destroys each command after running it.
- Allocations that don't fit come from the heap until the next `Reset()`, which logs a warning. Running out costs speed, not correctness.
- `GetUsedBytes()` and `GetPeakBytes()` include what came from the heap. `Reset()` doesn't clear the peak.
- There's no lock, so only one thread may use an arena at a time. Moving or swapping arenas doesn't move their allocations.

`Renderer` is its only user so far. It owns two and swaps them each frame: [Low-Level-Renderer-Module.md](../04-Rendering/Low-Level-Renderer-Module.md#arena-allocations).

## `Utils\Src\Utils\Memory\` — shared low-level helpers

- `ByteStream.h/.cpp` — `ByteStream(name[, streamLength])`, `ReadFromFile(Filepath)`, cursor-based `PeekBytes()`/`PeekBytesAdvance(sizeBytes)`, `ReadBytes`/`WriteBytes`, `GetNumBytesWritten()`. Backs the binary mesh/material asset formats ([Asset-Burning-Pipeline.md](../05-AssetPipeline/Asset-Burning-Pipeline.md)).
- `MemoryUtils.h/.cpp` — `Kilobytes`/`Megabytes`/`Gigabytes(size_t)` helpers (`Megabytes` sizes the render command arenas, 64 MB each), and `AlignSize(size_t size, size_t boundary)`, which rounds a size up to a power-of-2 boundary. It aligns `MemArena`'s allocations and constant-buffer sizes (`Rendering::Renderer::InternalUploadDataToBuffer`, `DX11ConstantBuffer::Allocate`, `GLConstantBuffer::Allocate`).

## Summary

| System | Status | Used for |
|---|---|---|
| `BlockAllocator` (Engine) | Scaffolding, not wired in | Nothing yet — general engine code still uses raw `new`/`delete` |
| `MemArena` (Utils) | Actively used, load-bearing | Every `RenderCommand` and the data it copies |
| `ByteStream`/`MemoryUtils` (Utils) | Actively used | Binary asset serialization, GPU buffer alignment |

## Key files

- `Engine\Src\EngineCore\Platform\Memory\BlockAllocator.h/.cpp`, `Memory.h`
- `Utils\Src\Utils\Memory\MemArena.h/.cpp`, `ByteStream.h/.cpp`, `MemoryUtils.h/.cpp`
