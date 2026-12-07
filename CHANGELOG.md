# Changelog

Historial de cambios y decisiones de certero, en términos del producto. Formato basado en Keep a Changelog; versiones según SemVer.

## [Unreleased]

### Añadido

- Ejecutor del banco (`bench/runner.py`): corre un solucionador sobre una lista de instancias con 4 GiB de `RLIMIT_AS`, sesión propia, SIGTERM al límite y SIGKILL 5 s después, 3 huecos simultáneos y la verificación en el mismo hueco; guarda `.out`, `.err` y `.vlog` crudos, escribe `runs.csv` y `meta.json` y reutiliza las filas mientras no cambien el binario, los límites ni las opciones. Las respuestas UNSAT de certero se verifican con drat-trim o con la cadena `drat-trim -L` + cake_lpr y las SAT con `tools/modelcheck.py`. Subcomandos nuevos: `format`, `modelcheck-selftest`, `uf20`, `rnd50`, `rnd100`, `rnd250`, `verified` y `determinism`. Tests nuevos en `tests/test_runner.py`.

- Herramientas y banco de medición, primera parte: `tools/modelcheck.py` (comprobador de modelos independiente del solucionador, lee la CNF por líneas), `tools/randcnf.py` (generador del anexo D) y el paquete `bench/` con los datos fijados en `bench/pins.py` (tarballs de SATLIB, fuentes de las referencias y de los verificadores, selección del Main 2025, estado esperado del conjunto DIMACS e instancias inéditas), el hash GBD y los subcomandos `license`, `fetch`, `tools` y `refs`. Las fuentes de drat-trim y cake_lpr se guardan junto a las de las referencias en `work/dl/refs/`. Tests nuevos en `tests/test_tools.py`.

- Preprocesamiento certificado, activo por omisión y desactivable con `--no-preprocess`: subsunción, autosubsunción y eliminación acotada de variables sobre listas de apariciones de la fórmula leída. Cada cláusula fortalecida y cada resolvente se escriben en la prueba antes de borrar sus antecedentes; si aparece la cláusula vacía la respuesta es UNSAT sin búsqueda. Las variables eliminadas no se deciden y el modelo impreso se completa con la pila de reconstrucción. El preprocesamiento respeta `--time-limit` y la salida `c` resume lo que hizo. Tests nuevos en `tests/test_simplify.c`.

- Heurísticas finales de búsqueda: modos enfocado y estable alternados por fases de 1000·2^i conflictos; reinicios por medias móviles del LBD en modo enfocado y de Luby (unidad 1024) en modo estable, que reemplazan los reinicios provisionales; fase objetivo en modo estable; aprendidas en tres niveles por LBD con reducción periódica que nunca borra razones y compactación de la arena; simplificación en nivel 0 con sus líneas DRAT. `--proof-max-bytes` corta también en las líneas de borrado. La salida `c` informa cambios de modo, reducciones y simplificaciones. Tests nuevos en `tests/test_search.c`.

- Primer solucionador CDCL (`build/certero`, versión 0.1.0): lectura DIMACS por tokens, prueba DRAT binaria o en texto, aprendizaje 1-UIP con minimización recursiva, EVSIDS, guardado de fase y reinicios de Luby. Opciones `--proof-format`, `--proof-max-bytes`, `--time-limit` y `--no-preprocess` (aceptada; el preprocesamiento llega después). `make check` compila y corre los tests en C.

- Fundación del proyecto: contrato con las decisiones de diseño cerradas (solucionador CDCL en C11, pruebas DRAT binarias verificadas con drat-trim y con cake_lpr, comprobador de modelos independiente en Python), investigación con fuentes fijadas por commit y sha256, licencia MIT y CI que corre `make check`.
