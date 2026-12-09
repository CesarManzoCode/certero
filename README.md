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
| K2 | Rendimiento, medición del Main 2025 sin red, instancias inéditas | Cerrada |
| K3 | Informe publicado y paquete de inscripción | Cerrada |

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
- [`competition/README.md`](competition/README.md): paquete de inscripción a la SAT Competition y pasos pendientes.

## Resultados

### Main 2025 (K3)

El informe completo está en [`results/REPORT.md`](results/REPORT.md): conclusión, condiciones de medición, respuestas no contadas y resultados por instancia. Lo genera `python3 -m bench report` desde [`results/main2025.csv`](results/main2025.csv) (las filas crudas de `work/runs/main/`, publicadas con `python3 -m bench publish`) y [`results/conditions.json`](results/conditions.json). Midió certero 1.0.0 frente a MiniSat, Glucose, CaDiCaL y Kissat sobre las 60 instancias del subconjunto del Main 2025, con 600 s y 4 GiB por corrida. Las filas de certero son de la medición al cerrar K3 (2026-12-09) y las de las referencias, de la de K2 (2026-12-07); el banco las reutilizó porque sus binarios no cambiaron.

| solver | sat | unsat | solved | par2 |
| --- | --- | --- | --- | --- |
| certero | 13 | 14 | 27 | 43003.3 |
| minisat | 11 | 9 | 20 | 50121.4 |
| glucose | 11 | 17 | 28 | 42012.5 |
| cadical | 10 | 23 | 33 | 36004.6 |
| kissat | 18 | 25 | 43 | 27580.0 |

`sat`, `unsat` y `solved` cuentan instancias resueltas; `par2` está en segundos. En esta medición el pico de memoria de certero fue 519 760 KiB y el de drat-trim 1 892 000 KiB; la prueba UNSAT más grande midió 2 617 040 716 bytes y la verificación más larga tardó 633.829 s. Límites de esta comparación: [`LIMITATIONS.md`](LIMITATIONS.md).

Veredictos al cerrar K3 (2026-12-09), con certero 1.0.0, sobre lo publicado:

| Criterio | Veredicto |
| --- | --- |
| `results/main2025.csv` y `results/conditions.json` | copia exacta de `work/runs/main/` |
| `report` | `PASA informe` |
| `vs-minisat` | `PASA certero>=minisat` (27 frente a 20) |
| `proof-columns` | `PASA columnas-prueba` |
| `description` | `PASA descripcion` (2 páginas) |
| `competition/submission.json` | campos obligatorios, cake_lpr y las 20 instancias inéditas |
| `published` | `PASA push` |

- Las 60 corridas de certero 1.0.0 terminaron sin señal; sus 13 SAT tienen el modelo aceptado y sus 14 UNSAT la prueba verificada por drat-trim. Las 33 restantes son `UNKNOWN` por el límite de 600 s.
- El paquete de inscripción está en [`competition/`](competition/README.md): `description.pdf` (2 páginas) y `submission.json`, con los pasos que faltan para la convocatoria de 2027.

`make check` pasa: 810 comprobaciones de los tests en C y 85 tests en Python.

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

### K2: medición del Main 2025 e instancias inéditas

Medido al cerrar K2 (2026-12-09) con certero 0.2.0, en un AMD Ryzen 5 5600G con kernel 7.3.7-arch1-1, gobernador `powersave`, turbo activo y gcc 16.2.1, dentro de un espacio de nombres sin red (solo `lo`), con 600 s y 4 GiB por corrida y 3 corridas simultáneas; las UNSAT de certero se verificaron con drat-trim con 3000 s. Las filas de esta medición quedan en el historial de git (`results/main2025.csv` del commit `adb5dbb`); la tabla de la sección «Main 2025 (K3)» es la de certero 1.0.0.

| Subcomando | Veredicto |
| --- | --- |
| `instances` | `PASA instancias 60/60` |
| `measure` | `PASA medicion` |
| `main-correct` | `PASA main incorrectas=0` |
| `main-cert` | `PASA main certificadas=26` |
| `crashes` | `PASA caidas=0` |
| `vs-minisat` | `PASA certero>=minisat` |
| `proof-columns` | `PASA columnas-prueba` |
| `memory` | `PASA memoria` |
| `conditions` | `PASA condiciones` |
| `newbench` | `PASA benchmarks 20 interesantes>=10` |

- En el Main, el pico de memoria de certero fue 516 096 KiB y el de drat-trim 1 891 748 KiB. La prueba UNSAT más grande midió 2 617 040 716 bytes y su verificación más larga tardó 508.265 s.
- Instancias inéditas (`competition/benchmarks/`, 20 fórmulas 3-SAT de 340 variables): MiniSat no terminó ninguna en 60 s; certero dio 6 SAT con modelo aceptado y 14 UNSAT verificadas por drat-trim, las 20 de acuerdo con el anexo E del contrato, con un máximo de 441.317 s de solución y 584.442 s de verificación.

`make check` pasa: 810 comprobaciones de los tests en C y 71 tests en Python.
