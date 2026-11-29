# Plataformas

**[English](PLATFORMS.md)** | **[Español](PLATFORMS.es.md)**

## Sistemas y arquitecturas

|    | SO       | Arquitectura | ABI   | Notas |
|----|----------|--------------|-------|-------|
| ✅ | Linux    | x86-64       | gcc   | Verificados la suite, el fuzzing y el corpus AOT |
| ✅ | Windows  | x86-64       | MSVC  | Verificada la suite completa |
| ✅ | Windows  | x86-64       | MinGW | Probado en el proyecto original |
| ⚠️ | Linux    | aarch64      | gcc   | Suite, semillas 1–12 de fuzzing y corpus AOT superados en QEMU |
| ⚠️ | macOS    | aarch64      | Apple | Sin verificar en esta ronda |
| ⚠️ | macOS    | x86-64       | Apple | Sin verificar en esta ronda. Véase el [problema #3][mir-macos-x64]. |
| ⚠️ | Windows | x86 de 32 bits | MSVC | Solo AOT. Corpus correcto, histórico, en 0.3.0 (2026-11-27), SDK 2.39.0. |
| ⚠️ | Linux | i386 | gcc | Solo AOT. El corpus pasó en 0.3.0 (2026-11-27) y en pruebas locales posteriores. |
| ❓ | Linux    | riscv64, ppc64le | gcc | MIR lo admite, sin probar |
| ❌ | Linux    | s390x        | gcc   | No se admite big-endian |

## Notas

- En Windows x64 con MSVC compilaron los SDK de la 2.31.2 a la 2.39.0. A partir de la 2.33.0 se ejecuta el corpus
  completo. Los SDK 2.31.2 y 2.32.0 no pueden compilar cinco scripts del corpus porque carecen de la sintaxis
  necesaria. Los mismos cinco scripts tampoco compilan con el intérprete solo.
- En Windows x64 se ejecutaron las semillas 1–60 de fuzzing con las variables en registros activadas y desactivadas.
  Solo las semillas 18, 23, 36 y 44 dieron resultados distintos entre el JIT y la VM, en el signo de los NaN.
- En Linux x64 con gcc también se verificaron los SDK 2.35.1 y 2.36.1. Los SDK anteriores fallan con gcc 12 por
  un problema del proyecto original en `as_symboltable.h`. MSVC sí los compila hasta la 2.31.2.
- El SDK mínimo es el 2.31.2. El SDK 2.30.2 no compila. Las versiones anteriores a la 2.37.0 usan la interfaz
  versión 1 mediante `Jit::CompileFunction`. Un callback de datos de usuario elimina los registros del JIT
  cuando se destruye la función.
- El x86 de 32 bits no tiene backend en MIR, así que allí el JIT se compila sin él (`ASEA_NO_MIR`, automático con
  punteros de 32 bits) y solo funciona la vía AOT. Consulta [Benchmarks](BENCHMARKS.md). Alternativa en 32 bits:
  el [JIT de BlindMind Studios][blindmind-jit].
- Las funciones independientes compiladas con `asIScriptModule::CompileFunction` reciben una notificación del JIT
  a partir de AngelScript 2.35.1. Las versiones anteriores ejecutan esas funciones en la VM.
- Los trabajos de CI para macOS x64 y arm64 son experimentales. La verificación queda pendiente de CI.
  En esta ronda no había un equipo con macOS disponible.

## Estado y coste de compilación

La suite de pruebas se ejecuta en CI. Frente al [JIT de BlindMind Studios][blindmind-jit], el proyecto original
midió entre un 0 y un 40 % más de rendimiento en una aplicación. El tiempo de compilación y la memoria pueden
ser mayores.

- La compilación perezosa está activada por defecto: las funciones frías no se compilan nunca.
- La compilación asíncrona se activa con `Jit::SetCompileCallback`. Solo un hilo genera código a la vez, pero casi
  todo el proceso es asíncrono.
- Las funciones enormes (miles de líneas) se omiten por defecto, porque el coste de MIR crece rápido con el tamaño de
  la función. El límite se puede ajustar.

## Qué añade este fork, en detalle

- **Las excepciones de script que lanzan las funciones de la aplicación ya no se pierden.** `CScriptArray::At` (un
  índice fuera de rango) y cualquier función que llame a `asIScriptContext::SetException` se ignoraban en las
  llamadas directas al sistema, porque el JIT nunca fijaba `m_callingSystemFunction`, que `SetException` exige.
  Ahora el JIT la fija y la limpia alrededor de las llamadas directas y, como la VM, vuelve en cuanto el contexto
  deja de estar activo.
- **Lecturas y escrituras en aarch64 con desplazamientos sin alinear.** AngelScript alinea las propiedades de un
  objeto a 4 bytes, así que un `double` puede quedar en el desplazamiento 12. El backend aarch64 de MIR no sabía
  codificar ese acceso y abortaba. El arreglo está en `vendor/mir`.
- `hack_ignore_context_inspect` está **desactivado** por defecto, así que el puntero de programa se guarda antes de
  las llamadas directas y las excepciones indican la línea y la pila de llamadas correctas. Actívalo por velocidad si
  tus funciones nunca lanzan excepciones de script ni inspeccionan el contexto.
- AngelScript 2.37 vuelve a compilar: `asCScriptFunction::IsVariadic` existe desde la 2.38, y `GetDeclaredAt` de la
  2.37 lee fuera de rango en funciones sin sección.
- **Las variables de la VM viven en registros** (`experimental_register_locals`) y las llamadas a un destino conocido
  se preparan en línea. En mediciones históricas, los bucles numéricos aceleraron hasta 2,5 veces y el tiempo de
  `fib` se redujo entre un 16 y un 20 %.
  Consulta [Benchmarks](BENCHMARKS.md).
- **Interfaz JIT V1 y AOT.** Las versiones 2.31.2 a 2.36.1 funcionan mediante `asIJITCompiler`. `Jit::ExportModuleC`
  escribe el C de un módulo para compilarlo por adelantado con clang, gcc o MSVC en una biblioteca compartida, y
  `Jit::LoadAot` la instala sin compilar con MIR al arrancar. En una medición histórica en Windows x64, el tiempo de
  `nbody` con AOT se redujo un 25 % frente a MIR. Véase [DESIGN.md](DESIGN.md) (en inglés).
- Tres defectos de MIR corregidos en `vendor/mir` (renumeración de operandos tras un intercambio de propagación de
  copias, un desbordamiento de operandos en la reescritura de derrames y un aborto silencioso por aserción en
  aarch64).
- Una **prueba diferencial** (`tests/differential`). `generate.py --seed N` escribe programas aleatorios (aritmética,
  bucles, recursión, clases e interfaces, arreglos y cadenas, try/catch), de modo que un fallo se reproduce con la
  semilla.
- `vendor/mir` apunta a un fork de asumagic/mir que lleva el arreglo de aarch64, y `vendor/angelscript` está fijado a
  la v2.39.0.

[mir-macos-x64]: https://github.com/asumagic/angelsea/issues/3
[blindmind-jit]: https://github.com/BlindMindStudios/AngelScript-JIT-Compiler
