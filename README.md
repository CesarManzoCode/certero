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
| K1 | Solucionador certificado sobre SATLIB, diferencial contra Kissat y CaDiCaL, referencias compiladas | Cerrada |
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

### K1: corrección certificada

Veredictos del banco al cerrar K1 (2026-12-07), con certero 0.1.0. Cada uno lo imprime `python3 -m bench <subcomando>`; las corridas crudas quedan en `work/runs/`.

| Subcomando | Conjunto | Veredicto |
| --- | --- | --- |
| `license` | `LICENSE` | `PASA licencia MIT` |
| `refs` | MiniSat, Glucose, CaDiCaL y Kissat desde fuentes fijadas | `PASA referencias 4/4` |
| `format` | uf20-91 | `PASA formato 1000/1000` |
| `modelcheck-selftest` | 100 modelos correctos y 100 alterados | `PASA comprobador 100 aceptados 100 rechazados` |
| `uf20` | uf20-91 | `PASA uf20 1000/1000` |
| `rnd50` | uf50-218 y uuf50-218 (drat-trim) | `PASA 50 2000/2000` |
| `rnd100` | uf100-430 y uuf100-430 | `PASA 100 2000/2000` |
| `rnd250` | uf250-1065 y uuf250-1065 | `PASA 250 200/200` |
| `dimacs` | 240 archivos DIMACS de SATLIB | `PASA dimacs incorrectas=0` |
| `reject` | 20 pruebas LRAT alteradas | `PASA rechazo 20/20` |
| `verified` | uuf50-218 con cake_lpr | `PASA verificado 1000/1000` |
| `diff` | 1000 fórmulas 3-SAT contra Kissat y CaDiCaL | `PASA diferencial desacuerdos=0` |
| `determinism` | dos corridas de uuf50-218 | `PASA determinismo 1000/1000` |

`make check` pasa: 515 comprobaciones de los tests en C y 32 tests en Python.

La medición de rendimiento frente a las referencias se ejecuta al cerrar K2 y se publica en K3.
