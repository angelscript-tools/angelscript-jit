# Uso

**[English](USAGE.md)** | **[Español](USAGE.es.md)**

El JIT implementa la interfaz [`asIJITCompilerV2`](https://www.angelcode.com/angelscript/sdk/docs/manual/classas_i_j_i_t_compiler_v2.html) (y la versión 1 para AngelScript 2.31.2 a 2.36.1).

```cpp
#include <angelsea.hpp>

engine->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, true);
engine->SetEngineProperty(asEP_JIT_INTERFACE_VERSION, 2);
engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES, true);

angelsea::JitConfig config;
angelsea::Jit jit(config, *engine);
assert(engine->SetJITCompiler(&jit) >= 0);
```

Revisa los [parámetros de `JitConfig`](../include/angelsea/config.hpp) y ajústalos a tu aplicación. Los valores por defecto sirven para una aplicación comercial con una cantidad moderada de scripts.

Para desactivar la compilación perezosa:

```cpp
angelsea::JitConfig config {
    .triggers = {
        .hits_before_func_compile = 0,
    }
};
```

También se pueden fijar parámetros por función con una función de retorno. Para un ejemplo con metadatos del script builder, consulta [`tests/configtest.cpp`](../tests/configtest.cpp).

> [!WARNING]
> El compilador JIT no es seguro entre hilos con contextos o motores de AngelScript multihilo.

## Acceso directo a elementos de arreglos de tipos primitivos

Configura `config.array_access` antes de crear el JIT si la aplicación registra una plantilla de arreglo de un solo
parámetro con un método de indexación sin efectos secundarios. El método debe recibir exactamente un `uint` por
valor y devolver una referencia al elemento. Deja `template_name` vacío para desactivar la optimización.
Usa `template_namespace` vacío para una plantilla registrada en el espacio de nombres global.

Por ejemplo, si registras `containers::sequence<T>` y tus tipos `HostArray` y `HostBuffer` tienen disposición
estándar,
calcula los desplazamientos a partir de esos tipos en cada plataforma. `HostArray::storage` guarda el puntero al
búfer, `HostBuffer::length` es un `asUINT` y `HostBuffer::first_element` marca el comienzo de los elementos.

```cpp
config.array_access = {
    .template_name = "sequence",
    .template_namespace = "containers",
    .index_method = "opIndex", // También es el valor predeterminado.
    .buffer_offset = offsetof(HostArray, storage),
    .count_offset = offsetof(HostBuffer, length),
    .data_offset = offsetof(HostBuffer, first_element),
};
```

Usa campos con alineación natural y almacena los elementos de forma contigua con el tamaño que indica el SDK para
cada tipo primitivo. La ruta rápida admite `bool`, enteros con y sin signo, `float` y `double`. Con un objeto o búfer
nulo, o un índice fuera de los límites, la VM ejecuta la instrucción original. La suspensión estricta
(`hack_ignore_suspend = false`) desactiva la ruta rápida de los arreglos y usa la llamada habitual de la VM. Los
elementos de tipo objeto o manejador usan la llamada habitual. Usa el mismo descriptor y valor de
`hack_ignore_suspend` al exportar y al cargar código AOT para estas funciones.

## Por adelantado (AOT)

`Jit::ExportModuleC` escribe `<base>.c` y `<base>.externs`. Compila el C con gcc, clang o MSVC en una biblioteca compartida e instálala con `Jit::LoadAot`. Consulta [DESIGN.md](DESIGN.md) (en inglés).
