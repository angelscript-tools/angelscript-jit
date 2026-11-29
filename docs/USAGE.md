# Usage

**[English](USAGE.md)** | **[Español](USAGE.es.md)**

The JIT implements the [`asIJITCompilerV2`](https://www.angelcode.com/angelscript/sdk/docs/manual/classas_i_j_i_t_compiler_v2.html) interface (and version 1 for AngelScript 2.31.2 to 2.36.1).

```cpp
#include <angelsea.hpp>

engine->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, true);
engine->SetEngineProperty(asEP_JIT_INTERFACE_VERSION, 2);
engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES, true);

angelsea::JitConfig config;
angelsea::Jit jit(config, *engine);
assert(engine->SetJITCompiler(&jit) >= 0);
```

Check the [`JitConfig` tunables](../include/angelsea/config.hpp) and adjust them for your application. The defaults suit a semi-heavily scripted commercial application.

To disable lazy compilation:

```cpp
angelsea::JitConfig config {
    .triggers = {
        .hits_before_func_compile = 0,
    }
};
```

Per-function tunables can be set with a callback. For an example that uses script builder metadata, see [`tests/configtest.cpp`](../tests/configtest.cpp).

> [!WARNING]
> The JIT compiler is not thread-safe with regard to multithreaded AngelScript contexts or engines.

## Inline primitive array indexing

Set `config.array_access` before constructing the JIT if your host registers a single-argument array template with
a side-effect-free index method. The method must take exactly one `uint` by value and return a reference to the
element.
Leave `template_name` empty to disable the optimization. Use an empty `template_namespace` for a global registration.

For example, if you register `containers::sequence<T>` and own the standard-layout types `HostArray` and
`HostBuffer`, compute offsets from those types on each target. `HostArray::storage` holds the pointer to the
buffer, `HostBuffer::length` is an `asUINT`, and `HostBuffer::first_element` marks the start of the elements.

```cpp
config.array_access = {
    .template_name = "sequence",
    .template_namespace = "containers",
    .index_method = "opIndex", // Also the default.
    .buffer_offset = offsetof(HostArray, storage),
    .count_offset = offsetof(HostBuffer, length),
    .data_offset = offsetof(HostBuffer, first_element),
};
```

Use naturally aligned fields and contiguous element storage with the size the SDK reports for each primitive type.
The fast path covers `bool`, signed and unsigned integers, `float`, and `double`. A null receiver or buffer and
an out-of-range index replay the original VM instruction. Strict suspension (`hack_ignore_suspend = false`)
disables the array fast path and uses the regular VM system call. Object and handle elements use the regular call
path. Use the same descriptor and `hack_ignore_suspend` setting when exporting and loading AOT code for these
functions.

## Ahead of time

`Jit::ExportModuleC` writes `<base>.c` and `<base>.externs`. Build the C with gcc, clang or MSVC into a shared library, then install it with `Jit::LoadAot`. See [DESIGN.md](DESIGN.md).
