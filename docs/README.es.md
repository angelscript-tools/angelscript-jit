# angelscript-jit

**[English](../README.md)** | **[Español](README.es.md)**

Un compilador JIT para AngelScript, escrito en C++20 sobre el runtime [MIR](https://github.com/vnmakarov/mir).
En las [pruebas de rendimiento en x64](BENCHMARKS.md), `loops` se ejecutó entre 26,5 y 44,3 veces más rápido que
en el intérprete y `matmul` fue 14,6 veces más rápido en ambas plataformas. Este fork mantenido de
[asumagic/angelsea](https://github.com/asumagic/angelsea) (BSD-2-Clause) mantiene el JIT funcionando en la versión
actual de AngelScript. Es software en fase alfa, igual que el original.

La biblioteca, el destino de CMake (`angelsea`) y el espacio de nombres de C++ conservan los nombres del original, para poder enviar los cambios de vuelta.

## Versiones compatibles

Interfaces: `asIJITCompilerV2` (AngelScript 2.37.0 y posteriores) y `asIJITCompiler` versión 1 (2.31.2 a 2.36.1).

| AngelScript | Windows x64 | Linux x64 | Linux arm64 | macOS arm64 | macOS x64 | x86 de 32 bits |
| --- | --- | --- | --- | --- | --- | --- |
| 2.39.0 (actual) | ✅ | ✅ | ⚠️ | ⚠️ | ⚠️ | solo AOT |
| 2.38.0 | ✅ | ✅ | ⚠️ | ⚠️ | ⚠️ | ❌ |
| 2.37.0 | ✅ | ✅ | ⚠️ | ⚠️ | ⚠️ | ❌ |
| 2.36.1 y 2.35.1 (interfaz V1) | 🧪 | 🧪 | | | | ❌ |
| 2.34.0 a 2.31.2 (interfaz V1) | 🧪 | | | | | ❌ |
| 2.30.2 y anteriores | ❌ | ❌ | ❌ | ❌ | ❌ | ❌ |

✅ cubierto por las pruebas regulares de CI. ⚠️ trabajo experimental de CI. 🧪 comprobado fuera de CI.
❌ no compatible.
**Solo AOT** carga una biblioteca generada con `Jit::ExportModuleC` sin compilador en tiempo de ejecución.
Linux arm64 superó las pruebas en QEMU. macOS x64 y arm64 quedan pendientes de verificación en CI.
Consulta [Plataformas](PLATFORMS.es.md) para ver qué scripts del corpus se ejecutan en cada SDK y plataforma.

## Qué añade este fork

- Las excepciones de script que lanzan las funciones de la aplicación ya no se pierden.
- Lecturas y escrituras en aarch64 con desplazamientos sin alinear, y tres defectos de MIR, corregidos en `vendor/mir`.
- Las variables de la VM pueden quedar en registros. Las llamadas de interfaz y por puntero a funciones de
  script ya resueltas pueden preparar la pila en línea.
- Los lotes de compilación anticipada del JIT y las exportaciones AOT pueden llamar directamente a funciones
  de script conocidas del mismo módulo.
- La aplicación puede activar la indexación de arreglos de tipos primitivos con `JitConfig::array_access`.
  La suspensión estricta desactiva la ruta rápida.
- Interfaz V1 (2.31.2 a 2.36.1) y **AOT**. `Jit::ExportModuleC` escribe el C de un módulo para gcc, clang o MSVC.
  `Jit::LoadAot` comprueba la exportación e instala las funciones compatibles.
- x86 de 32 bits mediante AOT, con thiscall de MSVC.
- Una prueba diferencial con programas aleatorios (`tests/differential`).

## Uso

```cpp
#include <angelsea.hpp>

engine->SetEngineProperty(asEP_INCLUDE_JIT_INSTRUCTIONS, true);
engine->SetEngineProperty(asEP_JIT_INTERFACE_VERSION, 2);
engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES, true);

angelsea::JitConfig config;
angelsea::Jit jit(config, *engine);
if (engine->SetJITCompiler(&jit) < 0) {
    // the engine rejected the JIT: check the interface version set above
}
```

Los parámetros, las funciones de configuración por función y el límite de hilos están en [USAGE.es.md](USAGE.es.md). Un proyecto completo está en [`example/hello/`](../example/hello).

## Compilar desde el código fuente

```bash
git clone --recurse-submodules https://github.com/angelscript-tools/angelscript-jit.git
cd angelscript-jit
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Para usar tus propias dependencias o añadirlo como subdirectorio de CMake, consulta [BUILDING.es.md](BUILDING.es.md).

## Documentación

- [Compilar](BUILDING.es.md) — dependencias, incluidas o propias, biblioteca estática y subdirectorio.
- [Uso](USAGE.es.md) — `JitConfig`, compilación perezosa y asíncrona.
- [Plataformas](PLATFORMS.es.md) — sistemas y arquitecturas compatibles.
- [Diseño](DESIGN.md) (en inglés) — el backend en C, las convenciones de llamada, MIR y los otros JIT.
- [Benchmarks](BENCHMARKS.md) (en inglés) — velocidad frente al intérprete, a C++ nativo y a otros JIT.
- [Pruebas](TESTS.md) — cómo ejecutar la suite.
- [Hoja de ruta](ROADMAP.md) (en inglés) — planes y límites, escrita para agentes LLM.
- [CHANGELOG.md](../CHANGELOG.md) — historial de versiones.

## Hoja de ruta

- Verificar macOS x64 y arm64 en CI y añadir AOT con `.dylib`.
- x86 de 32 bits: verificar 2.37, 2.38 y la interfaz V1.
- Rendimiento: inlining de funciones de script pequeñas, sacar las comprobaciones de límites de arreglos de los bucles y sustituir los opcodes que aún usan respaldo.

La lista completa está en [ROADMAP.md](ROADMAP.md).

## Soporte

Abre una [incidencia](https://github.com/angelscript-tools/angelscript-jit/issues) con la versión de AngelScript, la plataforma y un script corto que reproduzca el problema. Los problemas del ejecutable van a [angelscript-cli](https://github.com/angelscript-tools/angelscript-cli/issues). Para colaborar, lee [CONTRIBUTING.es.md](CONTRIBUTING.es.md).

## Relacionados

| Proyecto | Uso |
| --- | --- |
| [angelscript-lsp](https://github.com/angelscript-tools/angelscript-lsp) | Soporte del editor para VS Code |
| [angelscript-cli](https://github.com/angelscript-tools/angelscript-cli) | Ejecuta, comprueba y depura scripts desde la terminal. Sus compilaciones con JIT usan este repositorio |
| [angelscript-mcp](https://github.com/angelscript-tools/angelscript-mcp) | Servidor MCP para que los agentes de IA comprueben y naveguen scripts |
| [angelscript-agent-kit](https://github.com/angelscript-tools/angelscript-agent-kit) | Skill e instalación en un paso para Claude Code, Codex, Gemini CLI y Antigravity |
| [angelscript-dap](https://github.com/angelscript-tools/angelscript-dap) | Núcleo del depurador |
| [angelscript-debugger-example](https://github.com/angelscript-tools/angelscript-debugger-example) | Una aplicación que muestra cómo usar el depurador |
| [angelscript-engine](https://github.com/angelscript-tools/angelscript-engine) | Compilaciones del SDK parcheado de versiones anteriores de AngelScript |
| [tree-sitter-angelscript](https://github.com/angelscript-tools/tree-sitter-angelscript) | Gramática de Tree-sitter que usa el servidor de lenguaje |
| [angelscript-api-dumper](https://github.com/angelscript-tools/angelscript-api-dumper) | Escribe stubs `.as.predefined` desde un motor en ejecución |

### Proyectos similares

- [asumagic/angelsea](https://github.com/asumagic/angelsea): el proyecto original del que es fork este repositorio.
- [JIT de BlindMind Studios](https://github.com/BlindMindStudios/AngelScript-JIT-Compiler): el otro JIT de AngelScript, con un backend para x86 de 32 bits.

## Créditos

Los avisos de terceros están en [THIRD_PARTY.md](THIRD_PARTY.md).

| Proyecto | Licencia | Uso |
| --- | --- | --- |
| [asumagic/angelsea](https://github.com/asumagic/angelsea) | BSD-2-Clause | El JIT del que este repositorio es fork |
| [MIR](https://github.com/vnmakarov/mir) de Vladimir Makarov | MIT | Generador de código en tiempo de ejecución y compilador de C |
| [AngelScript](https://github.com/anjo76/angelscript) de Andreas Jönsson | zlib | El lenguaje y su motor de ejecución |
| [{fmt}](https://github.com/fmtlib/fmt) | MIT | Formato de texto |
| [Catch2](https://github.com/catchorg/Catch2), [nanobench](https://github.com/martinus/nanobench) | BSL-1.0, MIT | Pruebas y benchmarks |

## Licencia

Este repositorio está bajo la [licencia BSD de 2 cláusulas](../LICENSE), como el original.
