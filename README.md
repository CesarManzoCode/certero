# certero

certero es un solucionador SAT secuencial de aprendizaje de cláusulas dirigido por conflictos (CDCL), escrito desde cero en C y publicado bajo licencia MIT. Cada respuesta viene con un certificado que comprueban herramientas de terceros:

- **SAT**: el modelo lo acepta un comprobador independiente del solucionador.
- **UNSAT**: la prueba DRAT la acepta drat-trim y, en el conjunto de control, también cake_lpr, un verificador formalmente verificado.

Lo que no se certifica cuenta como no resuelto.

El repositorio incluye el banco que lo mide frente a MiniSat, Glucose, CaDiCaL y Kissat en la misma máquina, con instancias de SATLIB y del Main track 2025 de la SAT Competition, sin red y con versiones fijadas por hash, y el paquete para inscribirlo en la sub-pista de solucionadores generados por IA del Main track.

El código lo genera IA (Claude, de Anthropic); el proyecto lo declara así en su descripción para la competencia.

## Estado

| Fase | Contenido | Estado |
| --- | --- | --- |
| K0 | Fundación: contrato, investigación con fuentes fijadas, plan | Terminada |
| K1 | Solucionador certificado sobre SATLIB, diferencial contra Kissat y CaDiCaL, referencias compiladas | Pendiente |
| K2 | Rendimiento, medición del Main 2025 sin red, instancias inéditas | Pendiente |
| K3 | Informe publicado y paquete de inscripción | Pendiente |

## Compilar y usar

```sh
make
build/certero [opciones] INPUT [PROOF]
```

`make` deja el binario en `build/certero`; solo necesita `gcc`, GNU Make y libc. `INPUT` es una fórmula DIMACS CNF sin comprimir; si se da `PROOF`, certero escribe ahí la prueba DRAT. Opciones:

- `--proof-format=binary|text`: formato de la prueba (por omisión `binary`).
- `--proof-max-bytes=N`: responde `s UNKNOWN` antes de que la prueba pase de N bytes.
- `--time-limit=S`: responde `s UNKNOWN` tras S segundos de reloj.
- `--no-preprocess`: desactiva el preprocesamiento.
- `--version`: imprime la versión.

La respuesta sigue el formato de la SAT Competition y el código de salida es 10 (SAT), 20 (UNSAT), 0 (UNKNOWN) o 1 (error). `make check` compila y corre los tests.

## Documentos

- [`vault/CONTRACT.md`](vault/CONTRACT.md): qué hace el sistema y todas las decisiones de diseño.
- [`vault/RESEARCH.md`](vault/RESEARCH.md): fuentes primarias con su revisión fijada.
- [`LIMITATIONS.md`](LIMITATIONS.md): lo que el proyecto no demuestra.
- [`CHANGELOG.md`](CHANGELOG.md): historial de cambios.

## Resultados

Todavía no hay resultados: la medición se ejecuta al cerrar K2 y se publica en K3.
