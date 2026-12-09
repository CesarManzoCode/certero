# Changelog

Historial de cambios y decisiones de certero, en términos del producto. Formato basado en Keep a Changelog; versiones según SemVer.

## [1.0.0] - 2026-12-09 (K3)

certero 1.0.0 publica la medición del Main 2025: las filas crudas de los cinco solucionadores en `results/main2025.csv`, las condiciones de la máquina en `results/conditions.json` y el informe regenerable `results/REPORT.md`. El solucionador no cambia respecto de 0.2.0 salvo el número de versión, pero ese número va dentro del binario y cambia su sha256, así que al cerrar K3 el banco volvió a medir certero 1.0.0 en el Main y reutilizó las filas de K2 de las referencias. Conclusión declarada antes de medir: comparable. En las 60 instancias, con 600 s y 4 GiB por corrida: certero resolvió 27 con respuesta certificada (13 SAT y 14 UNSAT; PAR-2 43003.3), MiniSat 20 (50121.4), Glucose 28 (42012.5), CaDiCaL 33 (36004.6) y Kissat 43 (27580.0). Frente a la medición de 0.2.0, la única instancia que cambió de estado fue `4c037368864330bff3940837ac28ac14.cnf`: `UNKNOWN` a los 600.457 s con 0.2.0 y SAT con modelo aceptado a los 542.024 s con 1.0.0. Ninguna corrida de certero terminó por una señal, sus 13 SAT tienen el modelo aceptado y sus 14 UNSAT la prueba verificada por drat-trim; sus 14 pruebas son idénticas byte a byte a las de 0.2.0. El paquete de inscripción a la sub-pista de solucionadores generados por IA queda preparado en `competition/`, salvo los correos que debe llenar César. Los límites de la comparación están en `LIMITATIONS.md`.

### Añadido

- Publicación de resultados (K3): `python3 -m bench publish` copia los `runs.csv` del Main de los cinco solucionadores a `results/main2025.csv` (una cabecera, orden certero, minisat, glucose, cadical, kissat y, dentro de cada uno, por instancia; filas byte a byte) y `conditions.json` a `results/conditions.json`. `python3 -m bench report` escribe `results/REPORT.md` de forma determinista: la conclusión, la tabla de resueltas y PAR-2 por solucionador, las respuestas que no cuentan y por qué, las condiciones de medición, los sha256 de los binarios y, por instancia, la respuesta y el tiempo de cada solucionador con el tamaño de la prueba y el tiempo y la memoria de verificación de certero. Después vuelve a contar resueltas y PAR-2 desde el CSV por un camino propio (lectura de líneas y PAR-2 en milisegundos enteros, sin `bench/scoring.py`) y lo compara con la tabla escrita; `report --check` solo compara. Tests nuevos en `tests/test_report.py`.

- Paquete de inscripción a la sub-pista de solucionadores generados por IA del Main track (K3): `competition/make_description.py`, un escritor de PDF 1.4 propio con la biblioteca estándar, genera de forma determinista `competition/description.pdf` (en inglés, a dos columnas en Times de 10 puntos) con las técnicas, los certificados, los resultados de `results/REPORT.md` y la declaración de IA, cuyas líneas cuenta del repositorio (versión del `Makefile` y líneas de `src/*.c` y `src/*.h`). `competition/submission.json` reúne los datos de la inscripción con cake_lpr como verificador y las 20 instancias inéditas; los correos quedan vacíos para César. `competition/README.md` explica cómo regenerarlo y los pasos pendientes al abrirse la convocatoria de 2027. Subcomandos nuevos: `description` (regenera el PDF y comprueba sus páginas y la declaración) y `published` (árbol limpio y rama publicada en `origin`). Tests nuevos en `tests/test_description.py`.

### Corregido

- `results/main2025.csv`, `results/conditions.json`, `results/REPORT.md` y `competition/description.pdf` publicaban las filas de certero 0.2.0 después de pasar a 1.0.0; ahora publican la medición de certero 1.0.0, y la descripción ya no dice que el binario medido fue 0.2.0.

## [0.2.0] - 2026-12-09 (K2)

certero 0.2.0 añade inprocesamiento certificado y lectura de instancias grandes, y se mide por primera vez en instancias del Main 2025 de la SAT Competition, sin red, frente a MiniSat, Glucose, CaDiCaL y Kissat. Al cierre, con 600 s y 4 GiB por corrida en 60 instancias: certero resolvió 26 con su respuesta certificada (12 SAT con modelo aceptado y 14 UNSAT con la prueba verificada por drat-trim), MiniSat 20, Glucose 28, CaDiCaL 33 y Kissat 43; PAR-2 de certero 43248.6 frente a 50121.4 de MiniSat. Ninguna respuesta de certero contradice a GBD ni a una referencia, ninguna corrida terminó por una señal y ningún pico de memoria pasó de 4 GiB. En las 20 instancias inéditas de 340 variables, MiniSat no terminó ninguna en 60 s y certero dio respuesta certificada en las 20, en 441.317 s o menos. Las condiciones y los límites de esta comparación están en `LIMITATIONS.md`.

### Añadido

- Inprocesamiento certificado (K2, versión 0.2.0). Después de cada reducción, la vivificación recorre en orden de la arena las aprendidas de nivel núcleo y nivel 2 que aún no probó: asigna en nivel 1 la negación de sus literales uno a uno y propaga; si aparece un conflicto o un literal de la cláusula queda verdadero, la versión fortalecida (RUP) se añade a la prueba antes de borrar la original. Su presupuesto es el 10 % de las propagaciones de la búsqueda desde la vivificación anterior, y sus propagaciones se cuentan aparte. En modo estable, el rephasing alterna la mejor fase vista (la del trail más largo sin conflicto) y la fase original negativa; el rephasing j llega 1000·j conflictos de modo estable después del anterior. La salida `c` informa ambas técnicas.

- Lectura de instancias grandes: la entrada se lee en bloques de 1 MiB; la cabecera reserva de entrada espacio para las cláusulas leídas (hasta 2^24 cláusulas); la arena del preprocesamiento y la del solucionador se reservan con el tamaño de la fórmula, y las listas de apariciones y de vigilancia empiezan con el promedio por literal y crecen geométricamente. Cada fase de cada ronda del preprocesamiento (subsunción, eliminación) tiene un tope de pasos de 10 por literal vivo más uno por variable (al menos 10^6), además del tope global; el recorrido que quita una aparición también se cobra a ese tope.

- Medición del Main 2025 (K2): `instances` comprueba por hash GBD las 60 instancias del subconjunto; `measure` corre certero, MiniSat, Glucose, CaDiCaL y Kissat sobre ellas dentro de un espacio de nombres de usuario sin red (solo `lo`), intercalados por instancia, con 3 huecos, 600 s, 3000 s de verificación y 4 GiB, registra las condiciones de la máquina en `conditions.json`, no arranca una corrida con menos de 50 GiB libres y retoma las filas ya hechas. Los criterios `main-correct`, `main-cert`, `crashes`, `vs-minisat`, `proof-columns`, `memory` y `conditions` solo leen esas filas; la definición de instancia resuelta y el PAR-2 viven en `bench/scoring.py`. Tests nuevos en `tests/test_measure.py`.

- Instancias inéditas para la inscripción (K2): 20 fórmulas 3-SAT aleatorias de 340 variables en `competition/benchmarks/`, generadas por el generador propio del proyecto y publicadas bajo la licencia MIT del repositorio. `newbench` comprueba su hash GBD, que ninguna esté en la base de GBD, corre MiniSat con 60 s y certero con 3600 s y verificación de la prueba, y exige al menos 10 instancias en las que MiniSat no termina en 60 s y certero da una respuesta certificada. Tests nuevos en `tests/test_newbench.py`.

- Tests nuevos en `tests/test_inprocess.c`: vivificación sobre una base hecha a mano (cláusulas fortalecidas y orden adición-borrado en la prueba), orden del rephasing, lectura de una CNF de 200 000 variables y 800 000 cláusulas, y 200 fórmulas 3-SAT aleatorias de 60 variables resueltas con y sin inprocesamiento, con modelos comprobados y pruebas revisadas por un comprobador RUP propio del test.

## [0.1.0] - 2026-12-07 (K1)

Primera versión de certero: un solucionador CDCL cuyas respuestas se certifican fuera de él. Los modelos se comprueban con un comprobador independiente; las respuestas UNSAT, con su prueba DRAT, que verifica drat-trim y, en uuf50-218, también cake_lpr. Al cierre: uf20-91 1000/1000; uf50-218 y uuf50-218 2000/2000; uf100-430 y uuf100-430 2000/2000; uf250-1065 y uuf250-1065 200/200; ninguna respuesta incorrecta en los 240 archivos DIMACS; cake_lpr verifica 1000/1000 pruebas de uuf50-218 y rechaza 20/20 pruebas alteradas; ningún desacuerdo con Kissat y CaDiCaL en 1000 fórmulas aleatorias; pruebas idénticas en dos corridas de uuf50-218 (1000/1000); las cuatro referencias se compilan desde fuentes fijadas.

### Añadido

- Solucionador certificado (K1): certero resuelve fórmulas DIMACS CNF con CDCL y preprocesamiento, y cada respuesta queda certificada fuera del solucionador: los modelos por un comprobador independiente y las respuestas UNSAT por su prueba DRAT, verificada con drat-trim y, en uuf50-218, también con cake_lpr. Una prueba LRAT alterada (se borra un lema citado por la cláusula vacía) debe ser rechazada por cake_lpr: subcomando `reject`.

- Banco de SATLIB (K1): `python3 -m bench` descarga por hash los conjuntos aleatorios y el conjunto DIMACS de SATLIB y mide la certificación de certero sobre ellos (`uf20`, `rnd50`, `rnd100`, `rnd250`, `verified`, `determinism`) y sobre los 240 archivos DIMACS contra su estado esperado publicado (`dimacs`).

- Prueba diferencial (K1): `diff` genera 1000 fórmulas 3-SAT aleatorias reproducibles y compara las respuestas de certero con las de Kissat y CaDiCaL; cualquier diferencia, respuesta faltante o respuesta de certero sin certificar cuenta como desacuerdo.

- Referencias fijadas (K1): MiniSat, Glucose, CaDiCaL, Kissat, drat-trim y cake_lpr se compilan desde fuentes fijadas por commit y sha256, así que cada medición se repite con los mismos binarios.

- Subcomandos `dimacs`, `reject` y `diff` del banco (`bench/criteria.py`), que completan los criterios de K1. Tests nuevos en `tests/test_criteria_k1.py`.

- Ejecutor del banco (`bench/runner.py`): corre un solucionador sobre una lista de instancias con 4 GiB de `RLIMIT_AS`, sesión propia, SIGTERM al límite y SIGKILL 5 s después, 3 huecos simultáneos y la verificación en el mismo hueco; guarda `.out`, `.err` y `.vlog` crudos, escribe `runs.csv` y `meta.json` y reutiliza las filas mientras no cambien el binario, los límites ni las opciones. Las respuestas UNSAT de certero se verifican con drat-trim o con la cadena `drat-trim -L` + cake_lpr y las SAT con `tools/modelcheck.py`. Subcomandos nuevos: `format`, `modelcheck-selftest`, `uf20`, `rnd50`, `rnd100`, `rnd250`, `verified` y `determinism`. Tests nuevos en `tests/test_runner.py`.

- Herramientas y banco de medición, primera parte: `tools/modelcheck.py` (comprobador de modelos independiente del solucionador, lee la CNF por líneas), `tools/randcnf.py` (generador del anexo D) y el paquete `bench/` con los datos fijados en `bench/pins.py` (tarballs de SATLIB, fuentes de las referencias y de los verificadores, selección del Main 2025, estado esperado del conjunto DIMACS e instancias inéditas), el hash GBD y los subcomandos `license`, `fetch`, `tools` y `refs`. Las fuentes de drat-trim y cake_lpr se guardan junto a las de las referencias en `work/dl/refs/`. Tests nuevos en `tests/test_tools.py`.

- Preprocesamiento certificado, activo por omisión y desactivable con `--no-preprocess`: subsunción, autosubsunción y eliminación acotada de variables sobre listas de apariciones de la fórmula leída. Cada cláusula fortalecida y cada resolvente se escriben en la prueba antes de borrar sus antecedentes; si aparece la cláusula vacía la respuesta es UNSAT sin búsqueda. Las variables eliminadas no se deciden y el modelo impreso se completa con la pila de reconstrucción. El preprocesamiento respeta `--time-limit` y la salida `c` resume lo que hizo. Tests nuevos en `tests/test_simplify.c`.

- Heurísticas finales de búsqueda: modos enfocado y estable alternados por fases de 1000·2^i conflictos; reinicios por medias móviles del LBD en modo enfocado y de Luby (unidad 1024) en modo estable, que reemplazan los reinicios provisionales; fase objetivo en modo estable; aprendidas en tres niveles por LBD con reducción periódica que nunca borra razones y compactación de la arena; simplificación en nivel 0 con sus líneas DRAT. `--proof-max-bytes` corta también en las líneas de borrado. La salida `c` informa cambios de modo, reducciones y simplificaciones. Tests nuevos en `tests/test_search.c`.

- Primer solucionador CDCL (`build/certero`, versión 0.1.0): lectura DIMACS por tokens, prueba DRAT binaria o en texto, aprendizaje 1-UIP con minimización recursiva, EVSIDS, guardado de fase y reinicios de Luby. Opciones `--proof-format`, `--proof-max-bytes`, `--time-limit` y `--no-preprocess` (aceptada; el preprocesamiento llega después). `make check` compila y corre los tests en C.

- Fundación del proyecto: contrato con las decisiones de diseño cerradas (solucionador CDCL en C11, pruebas DRAT binarias verificadas con drat-trim y con cake_lpr, comprobador de modelos independiente en Python), investigación con fuentes fijadas por commit y sha256, licencia MIT y CI que corre `make check`.

### Corregido

- Una cláusula vacía en la entrada ya no se usa en la búsqueda: certero refuta el resto de la fórmula y esa refutación es la prueba. Así las pruebas de los `pret*.cnf` de SATLIB, cuya línea `0` final cae fuera del número de cláusulas de la cabecera (lo único que lee drat-trim), son verificables. Si el resto es satisfacible, la respuesta sigue siendo UNSAT y la prueba termina con esa cláusula vacía. Test nuevo en `tests/test_cli.py`.

- `refs` compila Glucose: el banco fija `PWD` al directorio de cada comando de compilación, como haría `cd`, porque el Makefile de Glucose obtiene su raíz de `$(PWD)`.

- El test de `model_print` comprobaba el final `" 0\n"` después de reemplazar cada salto de línea por un terminador nulo; ahora lo comprueba antes.
