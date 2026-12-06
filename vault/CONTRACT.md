# Contrato de certero

Este documento dice qué debe hacer el sistema y fija cada decisión de diseño. Las fuentes de cada hecho externo están en `vault/RESEARCH.md`; los límites de lo que el proyecto demuestra están solo en `LIMITATIONS.md`.

## 1. Qué es el sistema

certero es un solucionador SAT CDCL secuencial (un hilo), escrito desde cero en C, de código abierto (MIT). Lee una fórmula DIMACS CNF y responde con el formato de salida de la SAT Competition. Cada respuesta se certifica con herramientas ajenas al solucionador:

- SAT: el modelo lo acepta un comprobador de modelos independiente (sección 5.3).
- UNSAT: la prueba DRAT la acepta drat-trim; en el conjunto uuf50-218 también la acepta cake_lpr, verificado formalmente, tras convertirla a LRAT con `drat-trim -L`.
- Lo que no se certifica cuenta como no resuelto.

El repositorio incluye además el banco de medición (`bench/`), que fija por hash las instancias, los cuatro solucionadores de referencia (MiniSat, Glucose, CaDiCaL, Kissat) y los verificadores, mide en la máquina de César sin red, produce el CSV crudo y el informe, y prepara el paquete de inscripción a la sub-pista de solucionadores generados por IA del Main track.

Ninguna línea de certero se copia ni se adapta de otro solucionador. Las referencias solo se compilan y se ejecutan para medir.

## 2. Interfaz del solucionador

- Compilación: `make` en la raíz deja el binario en `build/certero`. Compilador `gcc`, `-std=c11 -O3 -DNDEBUG -Wall -Wextra -Werror`. Sin dependencias fuera de libc.
- Uso: `build/certero [opciones] INPUT [PROOF]`.
  - `INPUT`: archivo DIMACS CNF sin comprimir.
  - `PROOF`: si se da, certero escribe ahí la prueba DRAT (también si la respuesta es SAT o UNKNOWN). Si no se da, no escribe prueba.
  - `--proof-format=binary|text` (por omisión `binary`).
  - `--proof-max-bytes=N`: si la prueba fuera a superar N bytes, certero deja de buscar y responde `s UNKNOWN`. Por omisión sin límite.
  - `--time-limit=S`: segundos de reloj; al agotarse responde `s UNKNOWN`. Se comprueba cada 1024 conflictos y en el preprocesamiento.
  - `--no-preprocess`: desactiva el preprocesamiento (sección 3.4).
  - `--version`: imprime `certero <versión>`. La versión vive en la variable `VERSION` del `Makefile`: 0.1.0 durante K1, 0.2.0 desde K2 y 1.0.0 al publicar en K3.
- Salida estándar: líneas `c ` opcionales, exactamente una línea `s SATISFIABLE`, `s UNSATISFIABLE` o `s UNKNOWN`, y para SAT líneas `v ` con un literal por cada variable 1..n de la cabecera, cada línea de 4096 caracteres o menos y la última terminada en ` 0`.
- Código de salida: 10 SAT, 20 UNSAT, 0 UNKNOWN, 1 error de uso o de lectura (con `s UNKNOWN` impreso si se llegó a leer la entrada).
- Sin memoria: toda reserva comprueba el resultado; si falla, certero imprime `c out of memory` y `s UNKNOWN`, cierra la prueba y sale con 0. Nunca termina por señal por falta de memoria.
- Prueba: la última línea de toda prueba de una respuesta UNSAT es la cláusula vacía (`0` en texto, `a` seguido del byte 0 en binario).
- Determinismo: con la misma entrada y opciones (sin límite de tiempo alcanzado) la respuesta y los bytes de la prueba son idénticos. No hay decisiones que dependan del reloj ni de direcciones de memoria; el único generador pseudoaleatorio usa semilla fija.

### 2.1 Lectura DIMACS

- Semántica por tokens: la cabecera `p cnf V C` es obligatoria antes de la primera cláusula; las líneas que empiezan con `c` son comentarios; los literales se separan por espacios o saltos de línea y cada `0` termina una cláusula (una línea `0` sola es la cláusula vacía).
- Si el número de cláusulas no coincide con la cabecera, certero sigue con lo leído e imprime un `c` de aviso. Un literal con variable mayor que `V` es error de lectura. Literales finales sin `0` al final del archivo forman una última cláusula, con aviso.
- Literales repetidos se eliminan y las cláusulas tautológicas se descartan al leer (en la prueba se registran solo si cambian algo, con la semántica DRAT: añadir la versión reducida y borrar la original).

## 3. Arquitectura y heurísticas del solucionador

### 3.1 Código

`src/` en C11: `main.c` (opciones, salida, códigos), `dimacs.c` (lectura), `proof.c` (escritura DRAT texto y binaria con búfer de 1 MiB), `solver.c` (búsqueda CDCL), `heap.c` (montículo de actividades), `simplify.c` (preprocesamiento), `model.c` (extensión del modelo). Tests unitarios en `tests/` (`tests/test_*.c` para C y `tests/test_*.py` para Python), ejecutados por `make test`.

### 3.2 Estructuras de datos

- Literal: entero sin signo `2·v + s` (v desde 1, s = 1 negado).
- Cláusulas en una arena contigua de `uint32_t` con cabecera (tamaño, LBD, banderas aprendida/borrada/usada, actividad); referencias por desplazamiento. Compactación de la arena tras cada reducción.
- Dos literales vigilados con literal bloqueador; las cláusulas binarias se guardan implícitas en las listas de vigilancia.
- Trail, nivel y razón por variable; propagación por cola sobre el trail.

### 3.3 Búsqueda

- Análisis de conflictos 1-UIP con minimización recursiva de la cláusula aprendida y cálculo de LBD.
- Decisión: VSIDS exponencial (EVSIDS) con incremento multiplicado por 1/0.95 en cada conflicto y reescalado al pasar de 1e100; montículo binario.
- Fases: guardado de fase; fase inicial negativa. En modo estable se usa la fase objetivo (la del trail más largo sin conflicto desde el último reinicio).
- Modos: empieza en modo enfocado; alterna enfocado y estable con fases de 1000·2^i conflictos (i = 0, 1, 2, …).
- Reinicios en modo enfocado: medias móviles exponenciales del LBD, rápida α = 1/32 y lenta α = 1/4096 (con corrección de sesgo inicial); reinicia si hubo al menos 2 conflictos desde el último reinicio y rápida > 1.25 · lenta. En modo estable: secuencia de Luby con unidad de 1024 conflictos.
- Cláusulas aprendidas en tres niveles por LBD: núcleo (LBD ≤ 2, nunca se borran), nivel 2 (LBD 3 a 6; pasan a local si no participan en un conflicto durante 10 000 conflictos) y local (LBD > 6). La reducción ocurre cada 2000 + 300·k conflictos (k = reducciones previas) y borra la mitad de las locales no usadas desde la reducción anterior, ordenadas por LBD descendente y luego tamaño descendente, sin borrar razones. El LBD se recalcula al participar en un conflicto y la cláusula sube de nivel si baja.
- Simplificación en nivel 0: cada vez que aparecen unidades nuevas en nivel 0 y antes de cada reducción se eliminan las cláusulas satisfechas y los literales falsos (con su DRAT: añadir la versión reducida, borrar la original).

### 3.4 Preprocesamiento e inprocesamiento

- Preprocesamiento antes de la búsqueda (desactivable con `--no-preprocess`): subsunción, autosubsunción y eliminación acotada de variables (BVE) sobre la fórmula original. Se elimina una variable si el número de resolventes no tautológicos no supera el de cláusulas eliminadas y ningún resolvente pasa de 20 literales; solo se consideran variables con a lo sumo 10 apariciones por polaridad.
- Certificación: cada resolvente o cláusula fortalecida se añade a la prueba antes de usarse (es RUP respecto a sus antecedentes); las cláusulas eliminadas, subsumidas o reemplazadas se borran con `d`. Borrar es siempre válido en DRAT.
- Extensión del modelo: las cláusulas de cada variable eliminada se apilan; tras encontrar un modelo se recorren en orden inverso y se fija la variable para satisfacerlas. El modelo impreso es completo para la fórmula original.
- Inprocesamiento: además de la simplificación de nivel 0 y la reducción, en K2 se añade la vivificación de cláusulas aprendidas de nivel núcleo y nivel 2 (cada cláusula fortalecida es RUP; se añade antes de borrar la original) y el reordenamiento de fases (rephasing) en modo estable. Ninguna técnica sin certificación DRAT entra en certero.

## 4. Certificados

- Formato de prueba: DRAT, binario por omisión (unas 3 veces más pequeño que el texto, según drat-trim), texto con `--proof-format=text`. No hay LRAT nativo.
- Verificador principal: drat-trim en la revisión fijada, como `drat-trim CNF PROOF -t LIMITE -w` más `-i` para pruebas binarias. Acepta solo si su salida tiene la línea `s VERIFIED` (tras quitar `\r`). `s NOT VERIFIED` es rechazo; `s TIMEOUT` es tiempo agotado; `c MEMOUT` o morir sin línea `s` es falta de memoria o error. El código de salida no basta (sale 0 en TIMEOUT y MEMOUT).
- Verificador verificado formalmente: cake_lpr en la revisión fijada, tras `drat-trim CNF PROOF -L OUT.lrat`, como `cake_lpr --CML_HEAP_SIZE=2048 --CML_STACK_SIZE=512 CNF OUT.lrat`. Acepta solo si stdout contiene la línea exacta `s VERIFIED UNSAT` (cake_lpr sale con 0 también al rechazar).
- Modelos: `tools/modelcheck.py` (sección 5.3).

## 5. Banco de medición

### 5.1 Comandos

Todo se ejecuta desde la raíz con `python3 -m bench <subcomando>` (paquete `bench/`, solo biblioteca estándar de Python). Cada subcomando de criterio imprime como **última línea** su veredicto exacto y sale con 0 si es `PASA ...`, con 1 si es `FALLA ...`, y con 77 si falta un requisito del sistema que solo se arregla con privilegios. Todos son idempotentes y reanudables: no repiten una corrida cuya fila ya existe con el mismo sha256 del binario y los mismos límites.

| Subcomando | Qué hace | Veredicto exacto si pasa | Criterio |
| --- | --- | --- | --- |
| `license` | Comprueba que `LICENSE` es el texto MIT | `PASA licencia MIT` | C02 |
| `fetch` | Descarga SATLIB, la selección del Main, `meta.db` y las fuentes fijadas a `work/dl/`, verifica hashes y extrae instancias | `PASA fetch` | — |
| `tools` | Compila drat-trim y cake_lpr en `work/tools/` | `PASA tools` | — |
| `refs` | Compila las cuatro referencias desde los tarballs fijados | `PASA referencias 4/4` | C14 |
| `format` | Corre certero sobre uf20-91 y valida el formato de salida | `PASA formato 1000/1000` | C03 |
| `modelcheck-selftest` | 100 modelos correctos de uf20 y 100 alterados contra `tools/modelcheck.py` | `PASA comprobador 100 aceptados 100 rechazados` | C04 |
| `uf20` | uf20-91 certificado | `PASA uf20 1000/1000` | C05 |
| `rnd50` | uf50-218 y uuf50-218 certificados | `PASA 50 2000/2000` | C06 |
| `rnd100` | uf100-430 y uuf100-430 certificados | `PASA 100 2000/2000` | C07 |
| `rnd250` | uf250-1065 y uuf250-1065 certificados | `PASA 250 200/200` | C08 |
| `dimacs` | Conjunto DIMACS de SATLIB contra el anexo C | `PASA dimacs incorrectas=0` | C09 |
| `reject` | 20 pruebas alteradas (sección 5.6) rechazadas por cake_lpr | `PASA rechazo 20/20` | C10 |
| `verified` | uuf50-218 con cake_lpr | `PASA verificado 1000/1000` | C11 |
| `diff` | Diferencial con Kissat y CaDiCaL (anexo D) | `PASA diferencial desacuerdos=0` | C12 |
| `determinism` | Segunda corrida de uuf50-218 y comparación | `PASA determinismo 1000/1000` | C13 |
| `instances` | Verifica las 60 instancias del Main (anexo A) por hash GBD | `PASA instancias 60/60` | C15 |
| `measure` | Medición del Main con los cinco solucionadores, sin red | `PASA medicion` (77 si no hay espacios de nombres de usuario) | C16 |
| `main-correct` | Respuestas del Main contra GBD y las referencias | `PASA main incorrectas=0` | C17 |
| `main-cert` | Certificación de las respuestas de certero en el Main | `PASA main certificadas=<n>` | C18 |
| `crashes` | Señales en todas las corridas de certero | `PASA caidas=0` | C19 |
| `report` | Regenera `results/REPORT.md` desde `results/main2025.csv` | `PASA informe` (además recalcula PAR-2 y compara) | C20 |
| `vs-minisat` | Resueltas de certero frente a MiniSat | `PASA certero>=minisat` | C21 |
| `proof-columns` | Columnas de prueba completas en el CSV | `PASA columnas-prueba` | C22 |
| `memory` | Picos de memoria contra el límite | `PASA memoria` | C23 |
| `conditions` | Condiciones de medición registradas | `PASA condiciones` | C24 |
| `description` | Genera y comprueba `competition/description.pdf` | `PASA descripcion` | C25 |
| `newbench` | 20 instancias inéditas y su prueba de interés | `PASA benchmarks 20 interesantes>=10` | C26 |
| `published` | Árbol limpio y rama publicada | `PASA push` | C27 |

`vs-minisat`, `proof-columns` y `memory` leen `work/runs/main/` por omisión y `results/main2025.csv` con `--csv results/main2025.csv`.

### 5.2 Artefactos crudos (`work/`, ignorado por git)

- `work/dl/`: descargas (`satlib/<tarball>`, `main/<hash>.cnf.xz`, `refs/<nombre>.tar.gz`, `meta.db`).
- `work/build/`: árboles de compilación de las referencias y los verificadores.
- `work/tools/drat-trim/drat-trim`, `work/tools/cake_lpr/cake_lpr`.
- `work/refs/minisat/minisat`, `work/refs/glucose/glucose`, `work/refs/cadical/cadical`, `work/refs/kissat/kissat` (copias de los binarios compilados).
- `work/instances/<conjunto>/<nombre>.cnf`: instancias sin comprimir, con nombre plano (el nombre base del archivo dentro del tarball). Los archivos de los conjuntos aleatorios de SATLIB terminan con una línea `%` seguida de `0`; al extraerlos, el banco corta el archivo antes de la primera línea que empieza con `%` (D40). Ningún otro archivo se modifica. Conjuntos: `uf20`, `uf50`, `uuf50`, `uf100`, `uuf100`, `uf250`, `uuf250`, `dimacs`, `diff`, `main` (nombre = hash GBD). Las de `newbench` se leen de `competition/benchmarks/`.
- `work/runs/<corrida>/<solucionador>/`: por instancia `<nombre>.out` (stdout crudo), `<nombre>.err` (stderr) y, si hubo verificación, `<nombre>.vlog` (stdout y stderr crudos del verificador); además `runs.csv`. Corridas: los conjuntos anteriores más `uuf50-rep` (determinismo), `uuf50-cake` (cake_lpr), `reject` y `newbench`. Solucionadores: `certero`, `minisat`, `glucose`, `cadical`, `kissat`.
- `work/runs/reject/certero/<nombre>.drat`, `<nombre>.orig.lrat`, `<nombre>.altered.lrat`, `<nombre>.orig.vlog`, `<nombre>.altered.vlog`.
- `work/runs/main/conditions.json`.
- `work/proofs/`: pruebas temporales (política de disco, sección 5.5).

`runs.csv` tiene exactamente esta cabecera y una fila por instancia:

```
instance,solver,solver_sha256,expected,answer,exit_code,signal,time_limit_hit,wall_s,cpu_s,maxrss_kib,proof_bytes,proof_sha256,verifier,verify_result,verify_wall_s,verify_maxrss_kib,model_ok
```

- `instance`: nombre del archivo `.cnf`. `expected`: `sat`, `unsat` o `unknown`. `answer`: `SAT`, `UNSAT`, `UNKNOWN` o `NONE` (sin línea `s`).
- `signal`: número de la señal que terminó el proceso, o 0. `time_limit_hit`: 1 si el banco lo mató por el límite de tiempo (SIGTERM y, 5 s después, SIGKILL), si no 0.
- `wall_s`, `cpu_s`: tiempo de reloj y de CPU (usuario + sistema) del solucionador; `maxrss_kib`: pico de memoria residente (`ru_maxrss` de `os.wait4`).
- `proof_bytes`, `proof_sha256`: tamaño y hash de la prueba antes de borrarla; vacíos si no hubo prueba.
- `verifier`: `drat-trim`, `cake_lpr` o `none`. `verify_result`: `VERIFIED`, `REJECTED`, `TIMEOUT`, `MEMOUT`, `ERROR` o `NA`. `verify_wall_s`, `verify_maxrss_kib`: de la cadena de verificación completa (para cake_lpr, la suma del tiempo de `drat-trim -L` y de cake_lpr, y el mayor de los dos picos).
- `model_ok`: `1` o `0` según `tools/modelcheck.py` para respuestas SAT; `NA` en otro caso.
- Decimales con punto y tres cifras; filas ordenadas por `instance`.

`conditions.json` tiene las claves `cpu_model` (línea `model name` de `/proc/cpuinfo`), `kernel` (`uname -r`), `governor` (de `/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor`), `boost` (de `/sys/devices/system/cpu/cpufreq/boost`), `compiler` (primera línea de `gcc --version`), `network_interfaces` (interfaces de `/proc/net/dev` dentro del espacio de nombres), `isolation` (comando usado), `memory_limit_bytes`, `time_limit_s`, `verify_limit_s`, `parallel_runs`, `started`, `finished` (ISO 8601 UTC).

### 5.3 Comprobador de modelos

`tools/modelcheck.py CNF OUTPUT`: programa propio en Python, sin código común con el solucionador. Lee la CNF con la misma semántica por tokens de la sección 2.1, lee las líneas `v` de la salida, exige que no haya literales contradictorios y que cada cláusula tenga un literal verdadero (una variable sin valor no satisface nada). Sale con 0 si acepta y 1 si rechaza; imprime `MODEL OK` o `MODEL BAD <motivo>`. Lee por líneas, sin cargar todos los tokens en memoria a la vez.

### 5.4 Límites y paralelismo

| Conjunto | Límite del solucionador | Límite de verificación |
| --- | --- | --- |
| uf20, uf50, uuf50, uf100, uuf100, uf250, uuf250, uuf50-rep, uuf50-cake, reject, diff | 60 s | 600 s |
| dimacs | 300 s | 3000 s |
| main | 600 s | 3000 s |
| newbench | certero 3600 s; MiniSat 60 s | 3600 s |

- Memoria: 4 GiB de espacio de direcciones (`RLIMIT_AS`, fijado con `resource.setrlimit` en el hijo) para cada solucionador y cada verificador. Con 3 corridas simultáneas son 12 GiB, y quedan 2 GiB de los 14 GiB para el sistema.
- Corridas simultáneas: 3 en todos los conjuntos. La verificación de una corrida ocurre en el mismo hueco, después del solucionador, así que nunca hay más de 3 procesos medidos a la vez.
- certero recibe `--time-limit` igual al límite del conjunto; el banco además lo mata a los límite + 5 s.
- Referencias: se ejecutan sin generar prueba; sus respuestas SAT se comprueban con `tools/modelcheck.py`. Invocaciones exactas (verificadas en K0): `minisat -verb=0 INPUT <nombre>.res` (su respuesta cruda es el archivo `<nombre>.res`: primera línea `SAT`, `UNSAT` o `INDET`, y para SAT una segunda línea con los literales terminados en `0`; se guarda en el directorio de la corrida), `glucose -verb=0 -model INPUT`, `cadical -q INPUT` y `kissat -q INPUT` (estos tres escriben `s` y `v` en stdout). Las referencias no reciben límite propio: el banco las mata al llegar al límite.
- Orden: instancias por nombre, y en `main` los cinco solucionadores sobre la misma instancia antes de pasar a la siguiente, siempre en el orden certero, minisat, glucose, cadical, kissat.

### 5.5 Disco

- certero escribe la prueba binaria en `work/proofs/`. El banco calcula su tamaño y sha256 y la borra al terminar la verificación; si la respuesta no es UNSAT la borra enseguida. Solo `reject` conserva sus pruebas de texto y sus LRAT.
- En `main` y `newbench` certero corre con `--proof-max-bytes=42949672960` (40 GiB). El banco no arranca una corrida si quedan menos de 50 GiB libres en el disco de `work/` y termina con `FALLA disco`.

### 5.6 Prueba de rechazo (C10)

Para las 20 primeras instancias de uuf50-218 en orden de bytes del nombre de archivo (como `sorted()` de Python; empieza por `uuf50-01.cnf`, `uuf50-010.cnf`): certero escribe la prueba en texto (`<nombre>.drat`); `drat-trim CNF <nombre>.drat -L <nombre>.orig.lrat` la convierte a LRAT; la alteración, fijada de antemano, borra de `<nombre>.orig.lrat` la línea de adición cuyo ID es el mayor ID mayor que m (m = número de cláusulas de la CNF, es decir, un lema y no una cláusula original) entre las pistas de la última línea, la que deriva la cláusula vacía; el resultado es `<nombre>.altered.lrat`. cake_lpr (como en la sección 4) debe imprimir `s VERIFIED UNSAT` con la original y no imprimirlo con la alterada; sus salidas son `<nombre>.orig.vlog` y `<nombre>.altered.vlog`.

Razón: en LRAT cada paso cita sus antecedentes por ID y el verificador no busca alternativas, así que citar una cláusula que no existe invalida la prueba sin importar cómo la generó el solucionador. En K0 se comprobó con 20 pruebas de CaDiCaL: cake_lpr aceptó las 20 originales y rechazó las 20 alteradas (`clause index unavailable`). La alternativa de borrar en DRAT la última adición antes de la cláusula vacía no sirve: drat-trim aceptó las 20 pruebas de CaDiCaL así alteradas.

### 5.7 Medición del Main

- Edición y subconjunto: Main 2025. De las instancias con `result` sat o unsat en `meta.db`, las que miden 64 MiB o menos sin comprimir (`bytes` de `base.db`), ordenadas por hash GBD: las 30 primeras sat y las 30 primeras unsat. Son 60, listadas en el anexo A.
- Descarga: `https://benchmark-database.de/file/<hash>` → `work/dl/main/<hash>.cnf.xz`, se descomprime en `work/instances/main/<hash>.cnf` y se verifica que su hash GBD sea `<hash>`.
- Aislamiento: `python3 -m bench measure` se vuelve a ejecutar a sí mismo dentro de `unshare --user --map-current-user --net`, comprueba que solo exista la interfaz `lo` y lo registra. Si `unshare` falla, sale con 77.
- Resuelta: certero, si la respuesta es SAT con `model_ok = 1` o UNSAT con `verify_result = VERIFIED`, dentro de los límites. Referencias: respuesta SAT con modelo aceptado o UNSAT, dentro del límite y sin contradecir el `result` de GBD. Una UNSAT de certero cuya verificación no termina en el límite cuenta como no resuelta.
- PAR-2 por solucionador: suma sobre las 60 instancias de `wall_s` si está resuelta, o 2 · 600 si no (definición de la SAT Competition 2026).
- Conclusión permitida (declarada antes de medir): **comparable**. Misma pregunta, garantías distintas: certero genera prueba y las referencias no. La diferencia es un costo, nunca un "más rápido". Solo se concluye sobre instancias resueltas y PAR-2 en esta máquina, este subconjunto y estos límites.

### 5.8 Informe

`results/main2025.csv` es la concatenación, con una sola cabecera, de los `runs.csv` de los cinco solucionadores de `work/runs/main/`, en el orden certero, minisat, glucose, cadical, kissat y, dentro de cada uno, por `instance`; las filas se copian byte a byte. `results/conditions.json` es la copia de `work/runs/main/conditions.json`. `python3 -m bench report` escribe `results/REPORT.md` de forma determinista (sin fechas de generación) con:

- una tabla con la cabecera exacta `| solver | sat | unsat | solved | par2 |` y una fila por solucionador en el orden certero, minisat, glucose, cadical, kissat; `par2` con un decimal;
- las condiciones de medición de `conditions.json`;
- por instancia: respuesta y tiempo de cada solucionador, y para certero el tamaño de la prueba, el tiempo y la memoria de verificación.

### 5.9 Instancias inéditas (C26)

- Las 20 instancias del anexo E se generan con el generador del anexo D (k = 3, n = 340, razón 4.26) y se guardan versionadas en `competition/benchmarks/r340-<semilla>.cnf`.
- Se eligieron en K0 ejecutando MiniSat (revisión fijada) en esta máquina: todas tardaron más de 60 s.
- `python3 -m bench newbench`: comprueba los hashes GBD contra el anexo E, que ninguno aparezca en `work/dl/meta.db`, corre MiniSat con 60 s y certero con 3600 s y verificación de 3600 s, y cuenta como interesante la instancia en la que MiniSat no termina en 60 s y certero da una respuesta certificada en 3600 s o menos.

### 5.10 Paquete de inscripción

- `competition/description.pdf`, en inglés (es lo que publica la competencia), de 1 a 2 páginas, a dos columnas en Times de 10 puntos, generado por `competition/make_description.py` (un escritor de PDF propio con la biblioteca estándar, porque la máquina no tiene LaTeX). Su texto contiene las líneas `Code base: certero <versión>, written from scratch`, `Lines changed: <n>`, `Lines generated by AI: <n>`, `Heuristics tuned by AI: <lista>`, con los números contados del repositorio.
- `competition/submission.json`: campos obligatorios `solver_name`, `authors`, `affiliation`, `contact_email`, `registration_email`, `tracks`, `proof_checker`, `benchmarks`. Los que solo César puede dar (`contact_email`, `registration_email`) quedan como cadena vacía hasta que él los llene.

## 6. Decisiones cerradas

Cada decisión tiene una línea con la decisión y otra con la razón. D01 a D32 responden, en orden, a las 32 entradas de la lista `decisiones_delegadas_al_k0` de la idea; D33 en adelante las abrió el diseño.

**D01. Lenguaje y compilación.**
Decisión: C11 compilado con GCC y GNU Make para el solucionador; Python 3 solo con biblioteca estándar para el banco, el comprobador y los generadores.
Razón: C es lo que compila la infraestructura de la competencia sin dependencias, GCC 16.2.1 y Make 4.4.1 están en la máquina, y Python estándar evita instalar paquetes (no hay pip).

**D02. Arquitectura del solucionador.**
Decisión: la de la sección 3.1 y 3.2 (arena de cláusulas, dos vigilados con bloqueador, binarias implícitas, trail con cola).
Razón: es la organización con la que los solucionadores CDCL modernos sostienen la propagación, que domina el tiempo, y cabe en un solo binario sin dependencias.

**D03. Heurísticas.**
Decisión: las de la sección 3.3 (EVSIDS, guardado de fase y fase objetivo, modos enfocado y estable, reinicios por LBD y Luby, tres niveles de aprendidas).
Razón: son técnicas publicadas y probadas en solucionadores ganadores, cada una certificable con DRAT sin pasos especiales.

**D04. Preprocesamiento e inprocesamiento.**
Decisión: subsunción, autosubsunción y BVE al inicio; simplificación de nivel 0, vivificación de aprendidas y rephasing durante la búsqueda; cada paso se certifica como en la sección 3.4.
Razón: BVE y subsunción son las simplificaciones con más efecto en instancias industriales y sus pasos son RUP o borrados, válidos en DRAT; lo que no se pueda certificar no entra.

**D05. Formato de prueba.**
Decisión: DRAT binario por omisión y texto opcional; conversión a LRAT solo con `drat-trim -L` para cake_lpr.
Razón: DRAT se emite sin rastrear antecedentes, el binario ocupa unas 3 veces menos disco y la conversión a LRAT es la cadena que documenta el propio verificador cake_lpr de la competencia.

**D06. Verificador principal y el de la inscripción.**
Decisión: drat-trim es el verificador principal de todas las UNSAT; en la inscripción se elige cake_lpr con la cadena `drat-trim -L` + `cake_lpr`.
Razón: drat-trim verifica DRAT directamente; la página de 2026 no nombra drat-trim como verificador de la competencia y sí documenta la cadena con cake_lpr, que además está verificado formalmente.

**D07. Comprobador de modelos.**
Decisión: propio, `tools/modelcheck.py`, en otro lenguaje y sin código común con el solucionador.
Razón: `drat-trim -S` no comprueba modelos (es un modo de chequeo de pruebas); un programa aparte en Python no puede heredar un error del lector en C.

**D08. Versiones de las referencias.**
Decisión: Kissat 4.0.4, CaDiCaL 3.1.0, MiniSat 2.2 (`niklasso/minisat` master) y Glucose 4.2.1 secuencial, con los commits y sha256 de `vault/RESEARCH.md` §3; no se añaden participantes de 2026.
Razón: son las últimas versiones publicadas de cada una y compilan aquí; los participantes de 2026 no están entre las referencias que pide la idea y alargarían la medición.

**D09. Subconjunto del Main.**
Decisión: Main 2025, filtro de 64 MiB sin comprimir y resultado conocido, 30 sat y 30 unsat por orden de hash GBD (anexo A).
Razón: 2025 es la edición más reciente con resultados estables en GBD (2026 tiene `minisat1m` vacío); 64 MiB deja la lectura muy por debajo de 4 GiB y conserva 276 de 343 candidatas; ordenar por hash es una muestra que no elige familias.

**D10. Límites de tiempo, verificación y memoria.**
Decisión: los de la sección 5.4 (Main 600 s y 3000 s; 4 GiB por corrida).
Razón: 5 solucionadores × 60 instancias × 600 s caben en una noche larga con 3 corridas simultáneas, la verificación tiene 5 veces el tiempo del solucionador como en la competencia (que usó 9 veces), y 3 × 4 GiB deja 2 GiB al sistema.

**D11. Corridas simultáneas y ruido.**
Decisión: 3 corridas simultáneas, orden fijo intercalado por instancia, condiciones registradas en `conditions.json`; el informe declara que se midió con turbo y gobernador del sistema.
Razón: 3 corridas en 6 núcleos físicos dejan un núcleo libre por corrida para el sistema y la memoria; intercalar por instancia reparte el ruido igual entre solucionadores.

**D12. Bloqueo de red.**
Decisión: `unshare --user --map-current-user --net` alrededor de toda la medición.
Razón: se comprobó que funciona sin sudo en esta máquina y deja solo `lo`.

**D13. Generador del diferencial.**
Decisión: generador propio del anexo D; 1000 instancias 3-SAT con n en {50, 100, 150, 200} (n = 50 + 50·((s − 1) mod 4)) y semilla s = 1..1000, razón 4.26.
Razón: un generador con su PRNG definido aquí produce los mismos archivos en cualquier versión de Python; la razón 4.26 da mezcla de SAT y UNSAT, y estos tamaños los resuelven Kissat y CaDiCaL en fracciones de segundo.

**D14. Instancias inéditas.**
Decisión: 20 instancias 3-SAT aleatorias de 340 variables del generador del anexo D, semillas del anexo E, elegidas porque MiniSat tardó más de 60 s en cada una.
Razón: el generador propio garantiza que no están en GBD; n = 340 es el tamaño medido en el que MiniSat pasa de un minuto y que un CDCL decente resuelve en menos de una hora.

**D15. Política de disco para pruebas.**
Decisión: la de la sección 5.5 (binario, borrar tras verificar, tope de 40 GiB por prueba, no arrancar con menos de 50 GiB libres).
Razón: hay 218 GiB libres y una prueba difícil ocupa decenas de GB; con 3 corridas simultáneas el tope mantiene el peor caso por debajo del disco libre.

**D16. Gobernador y turbo.**
Decisión: no se fijan; solo se registran.
Razón: fijarlos requiere sudo, que pide contraseña; registrar es mecánico y suficiente para una conclusión "comparable" en la misma máquina.

**D17. Licencia.**
Decisión: MIT (SPDX `MIT`).
Razón: permite uso en investigación como exige la competencia y es la licencia de las cuatro referencias.

**D18. Orden de fases.**
Decisión: K1 solucionador certificado con todo SATLIB, diferencial y referencias; K2 rendimiento, medición del Main e instancias inéditas; K3 publicación del informe y paquete de inscripción.
Razón: la corrección certificada se cierra antes de medir rendimiento, y los resultados solo se pueden publicar después de que el lanzador ejecute la medición al cerrar K2.

**D19. Umbrales numéricos sin respaldo en la investigación.**
Decisión: los fijados en este contrato: límites de 5.4, 2 GiB reservados al sistema, filtro de 64 MiB, 60 instancias, 3 corridas, 40 GiB y 50 GiB de disco, constantes de 3.3 y 3.4, 1000 instancias del diferencial.
Razón: cada uno sale de una medición hecha aquí o de una cuenta de capacidad escrita junto a su decisión; ninguno se mueve para que un criterio pase.

**D20. Calendario e instrucciones de 2027.**
Decisión: el paquete se prepara contra las reglas de 2026; César revisa la convocatoria de 2027 cuando se publique.
Razón: el calendario de 2027 no está publicado y la edición de 2026 abrió su web el 30 de enero.

**D21. Requisito de edad.**
Decisión: el proyecto no supone ninguno; César pregunta a los organizadores al inscribirse.
Razón: las reglas de 2026 no publican requisito de edad y solo los organizadores pueden responder.

**D22. Afiliación.**
Decisión: `Independent researcher, Guadalajara, Mexico`.
Razón: la descripción pide la afiliación actual y César no tiene institución; declararlo así es exacto.

**D23. Correo de inscripción e infraestructura HoreKa.**
Decisión: `registration_email` y `contact_email` quedan como campos obligatorios vacíos en `competition/submission.json`; el paquete no depende de scripts de HoreKa.
Razón: la dirección no aparece en las reglas leídas y el correo de contacto es un dato de César.

**D24. Verificadores aceptados en la próxima edición.**
Decisión: no depender de que drat-trim solo sea aceptado; la inscripción nombra cake_lpr (cadena DRAT → `drat-trim -L` → cake_lpr), y C11 lo comprueba sobre uuf50-218.
Razón: la página de 2026 nombra DPR, GRAT y VeriPB y enlaza el documento de cake_lpr; esa cadena acepta DRAT.

**D25. Ganador del Main 2026 y requisito de la sub-pista IA.**
Decisión: no se cita ningún ganador de 2026; se usa solo la redacción oficial de la sub-pista (mismas reglas, premio aparte).
Razón: el ganador no cambia ninguna decisión del proyecto y la exigencia de superar al mejor no-IA solo aparece en una fuente secundaria.

**D26. Licencia de las instancias.**
Decisión: no se redistribuyen instancias de SATLIB ni de la competencia; se descargan por URL y se fijan por hash. Solo se versionan las 20 instancias generadas por el proyecto, bajo la licencia MIT del repositorio.
Razón: ninguna de las dos fuentes declara licencia.

**D27. Tamaño descomprimido y memoria pico del Main.**
Decisión: el tamaño se toma de `bytes` en `base.db` (filtro de D09); la memoria pico se mide en cada corrida y se publica (C23).
Razón: `base.db` da el tamaño sin descargar; la memoria solo se conoce midiendo.

**D28. Disco libre.**
Decisión: 218 GiB libres medidos el 2026-12-06; el banco vuelve a medir antes de cada corrida (D15).
Razón: el disco cambia entre hoy y la medición.

**D29. Disponibilidad en Arch y compilación de MiniSat y Glucose.**
Decisión: todo se compila desde los tarballs fijados, sin pacman ni AUR; MiniSat con `make r MINISAT_REL="-O3 -D NDEBUG -fpermissive" MINISAT_LDFLAGS="-Wall -lz"` y Glucose con `make r` en `simp/`.
Razón: así se compilaron aquí con GCC 16.2.1; los objetivos estáticos fallan por falta de zlib estática.

**D30. Licencia de cake_lpr.**
Decisión: BSD-3-Clause; se descarga y compila en `work/`, no se redistribuye.
Razón: es el texto de su `LICENSE`.

**D31. Tiempos y RAM de verificación.**
Decisión: se miden por corrida (`verify_wall_s`, `verify_maxrss_kib`) con los límites de 5.4.
Razón: no hay mediciones publicadas aplicables a 14 GiB.

**D32. Pasos que requieren sudo.**
Decisión: ninguno; el aislamiento usa espacios de nombres sin privilegios, los límites usan `setrlimit` y el gobernador solo se lee.
Razón: comprobado en la máquina; `sudo` no está disponible sin contraseña.

**D33. Huecos sobre fuentes de la investigación no usadas.**
Decisión: Splr, IsaSAT, CryptoMiniSat y los participantes de 2026 no entran en la medición ni en el diseño.
Razón: son antecedentes, no referencias pedidas, y no cambian ninguna decisión.

**D34. Interfaz y códigos de salida.**
Decisión: la de la sección 2 (10/20/0, prueba como segundo argumento posicional).
Razón: son las convenciones de las competencias anteriores y del lanzador de referencia; la competencia de 2026 no fija códigos.

**D35. Archivos DIMACS defectuosos de SATLIB.**
Decisión: semántica por tokens de 2.1; `dubois100.cnf` se espera SAT (su texto, leído como DIMACS, es satisfacible) y los `pret*.cnf` UNSAT (su línea `0` final es una cláusula vacía).
Razón: el certificado se comprueba contra el archivo tal como está; la página de SATLIB describe la fórmula que se quiso escribir, no la que contiene el archivo (anexo C).

**D36. Estado publicado del conjunto DIMACS.**
Decisión: el anexo C fija el estado esperado de cada archivo: por la regla de cada familia en SATLIB y, donde la página se contradice (JNH, SSA, PRET), por el acuerdo de Kissat y CaDiCaL fijados.
Razón: un criterio mecánico necesita un estado por archivo y la fuente publicada es incompleta.

**D37. Quién ejecuta la medición larga.**
Decisión: la ejecuta el lanzador al correr los checkers de K1 y K2 (que invocan los subcomandos del banco); los mini sprints solo escriben código. Los resultados se publican en K3 a partir de `work/runs/main/`.
Razón: el método prohíbe verificar y esperar dentro de los mini sprints, y la medición tarda horas.

**D38. Descripción para la competencia.**
Decisión: PDF en inglés generado por un escritor de PDF propio (sección 5.10).
Razón: la máquina no tiene LaTeX, typst ni pandoc, y la competencia publica descripciones en inglés.

**D39. Remoto.**
Decisión: el repositorio no tiene remoto al cerrar K0; los prompts piden push y C27 lo exige al cerrar K3.
Razón: crear el repositorio público es una acción de César sobre su cuenta de GitHub.

**D40. Terminador `%` de SATLIB.**
Decisión: el banco corta los archivos de uf20 a uuf250 antes de la primera línea que empieza con `%`; certero, el comprobador y los verificadores leen solo DIMACS estándar.
Razón: con la línea `%` y el `0` siguiente, CaDiCaL y Kissat rechazan el archivo y drat-trim da `s NOT VERIFIED` (verificado); el `0` suelto sería además una cláusula vacía.

## Anexo A. Subconjunto del Main 2025 (60 instancias)

Hash GBD, resultado en `meta.db`, familia y tamaño sin comprimir en bytes (`base.db`).

```
0205e2dffaef93a90c239df31755f2e1  unsat  belpyramid-puzzle                        23953887
03e852aa864cfe6eb49c264b462b8157  unsat  multiplier-verification                  5727046
04f43bb4a4f2c193a18e7195a4fd8e41  unsat  risc-instruction-removal-golcrest        29474746
062f58e44eb73f9274b57af5092cad90  unsat  rooks                                    10111340
07cea7a64248a60d509368d09d3057c2  unsat  hardware-model-checking                  38952324
081f111af59344b61346367a930e24f6  sat    scheduling                               12922
0876c518e5653369e20fb1ee0bb8db40  sat    crafted-cec                              1384538
09cd83e233380d0ba1fc56cee88367b1  unsat  belpyramid-puzzle                        790336
0a4880c0e882e6a4a31943522573c394  unsat  belpyramid-puzzle                        17137512
0aa22564d00e9716519918d84b25c4a7  unsat  sudoku                                   45771655
0ae917c2e0c1d39cbe411c29b2f5ff08  sat    discrete-logarithm                       2640597
0c9bcbc815cf0f109b7aeef3fbffc42d  sat    minimal-disagreement-parity              162062
0ccb0f855352783a972be45188bf3164  unsat  set-covering                             385155
0e1d562093d5f4fc9013cf4a14a03f70  sat    scheduling                               806641
0e36fa2e12f32cde67937803299fb57b  unsat  hardware-model-checking                  34691131
0f269188707a1b2f309dd1c70bfe22b0  unsat  belpyramid-puzzle                        23150476
115fa7f61704bc12b2373aa471bc434f  sat    circuit-multiplier                       697736
1576e239e1c17939f24688a12fb10fae  sat    hardware-model-checking                  16388935
16564a6acba6b9fc887c447d4e507767  sat    argumentation                            587694
16c999d046885c8e51f196e60c34d966  unsat  planning                                 4669883
16ff47a05b769ed6a04c7175cfc6da55  unsat  circuit-equivalence-checking             261851
1890f49a43a94b97828528b68c32b78e  unsat  fpga-routing                             11832
1a92907cdec0528583a8f49a818b406d  unsat  algorithm-equivalence-checking           178110
1a936d41e3439d602c3ddcf96458a38c  unsat  p-center                                 386663
1b3c7ac17705be94daaddb5f5ae4816b  unsat  rooks                                    13675002
1b9f94befb5bc867c0e882f49973f793  sat    belpyramid-puzzle                        14756924
1c30806c5aa9cd54bf823c20fa078243  unsat  oddball-weighing                         14195074
1d18837c0ced5c18a3a4693993e61728  sat    school-timetabling                       13457663
1d90be3e37a42432d281cf6c1b8eae4b  unsat  miter                                    248357
1e0d58c7e52319b3b17e343ec7ca6de5  unsat  quasigroup-completion                    362880
21b173943af57eefaac5e88bfa2662ad  unsat  planning                                 349770
2241a1fb5bdbac0c1a3c1980ed8b332d  sat    argumentation                            18328155
22c8d6aa86d51e15ef5ab37479eda22b  unsat  ordering-principle-xor                   15666100
22df1827e3253fc824cc7ce806d75e0a  sat    hamiltonian                              55707
24075575c3dbd9e9eae948dd2241b029  unsat  diagnosis                                18951258
2412325e3c099453b99c87864477363c  unsat  p-center                                 156331
24bde22f729a988fb2394b644cb60d39  sat    school-timetabling                       19192333
25390e9d1fa1926485db7eb2d5a20ea8  sat    scheduling                               14076695
27570c6780aaade3dc771c6a12534fb8  sat    independent-set-reconfiguration          13567380
27cb3a6ca772613c5998d7f78a55ba45  unsat  belpyramid-puzzle                        17143494
28eeb2beac7005a9afa98e4d3aaca621  unsat  equivalence-checking                     31120216
2925ee90763e08b2f7e79c7c713c86b9  sat    at-least-two-sol                         56068555
292bedf65cee7cc38fe8b2725eb50868  unsat  coloring-clique                          226914
296fd43ed40e242875984420f29be73f  unsat  oddball-weighing                         11967444
29b573e0f7b922c4bd0a675db005265f  unsat  belpyramid-puzzle                        8401144
2bdfcf23ac1829912a408402a540972a  unsat  independent-set                          6924224
2d0c041c0fe72dc32527bfbf34f63e61  sat    hgen                                     16317
2de9b79919882078aea76f297fc923e5  sat    unknown-cases                            514203
334aa882de28856fc8c75885285d2a3c  sat    hamiltonian-cycle                        5723299
35b9091b90bd28a492c9556d6fc4348d  sat    belpyramid-puzzle                        19034630
362d153b4162127bc42796180110f483  sat    multiplier-circuits                      406767
36ba44cf208034e2c8e84a1971b9bfd4  sat    generic-csp                              207851
3bfa92996634d2ddc6c0568bba9a0f99  sat    unknown-cases                            67288
3cda1cbfbcabfc71ece7961d4d6ad1bb  sat    mechanical-master-key                    704073
416e33a8463911546e4cd87d282a7e1e  sat    unknown-cases                            67410
43fbacb24ea30054dece1de179c4ca7e  sat    argumentation                            587694
465795fa2641c616ce76de8501672a19  sat    waerden                                  1204547
474e9594ec7885cb1bebf66073eb2de2  sat    fixed-shape-random                       156742
4ba2c1aa580b6497df6baf5e7e2c87be  sat    at-least-two-sol                         3353387
4c037368864330bff3940837ac28ac14  sat    mechanical-master-key                    617954
```

## Anexo B. Tarballs de SATLIB

Base `https://www.cs.ubc.ca/~hoos/SATLIB/Benchmarks/SAT/`. sha256 del 2026-12-06.

```
7e4e0076fdd840ed7bcc80c475509ed7726608b010cd3f181d503fe337473c85  Benchmarks/SAT/DIMACS/AIM/aim.tar.gz
8a100ce6753ec4da9068f3915e63b7b95719c468c46cd78b0c9140d7acda5b4d  Benchmarks/SAT/DIMACS/BF/bf.tar.gz
c0ffe431d4b3fc69226f5f5e0444068d5619642f18f8e4f8c8023c24c9ef263c  Benchmarks/SAT/DIMACS/DUBOIS/dubois.tar.gz
df5f669ba803dd8dcb638ccc5772546bb9f40c34cc0e963d9b16b03c1f7dabe4  Benchmarks/SAT/DIMACS/LRAN/f.tar.gz
8202cf0bc0d264e5adefef2754ddffdb0ee2530beb74c21c1c815aabfd10cf9e  Benchmarks/SAT/DIMACS/GCP/gcp-large.tar.gz
bc025d53024d946c0265afa6906d6b4b30145f1f449ea1d0b12597c0e8d75ac9  Benchmarks/SAT/DIMACS/HANOI/hanoi.tar.gz
862f8d1b23e062161f7cc630b4c835f0c851c19b97ef6563674c0cae2bb32f52  Benchmarks/SAT/DIMACS/II/inductive-inference.tar.gz
f2c41a8f11b017649de32ac7ffa377be8e5cc18d1c8601147ece713a9446d3cc  Benchmarks/SAT/DIMACS/JNH/jnh.tar.gz
d18ef13699ec3aafe0e70861fc1b9316205a6264c818cf2f69ebf3478534ba4f  Benchmarks/SAT/DIMACS/PARITY/parity.tar.gz
092c4682d1a9d25451e8661af0afa3635943173b07164db495f4f0e11e806ee0  Benchmarks/SAT/DIMACS/PHOLE/pigeon-hole.tar.gz
22719743d775f844c73d51b5255c6945ac77c86b6e9205aa718d714ce0006ef2  Benchmarks/SAT/DIMACS/PRET/pret.tar.gz
cea3458ff3dcdd757a7997c72da0ab97852cd94aa9fd2ca133262932a68b9b5f  Benchmarks/SAT/DIMACS/SSA/ssa.tar.gz
7f691acb8c45790ef8178dd01bb362cf50da608d478be9965599131f0a763e59  Benchmarks/SAT/RND3SAT/uf100-430.tar.gz
be2835295e8500bb28f0314eba70bd0deaff1250b187260f7b6d0772bdf111a5  Benchmarks/SAT/RND3SAT/uf20-91.tar.gz
ebe9b90d674bfd4d3cc76ed048f144e2728b1758cb8aac157c7ce38bb1d1931d  Benchmarks/SAT/RND3SAT/uf250-1065.tar.gz
a40862e52dfdce78620b037254579a02dbda8182d2879433658a4c15cb00327c  Benchmarks/SAT/RND3SAT/uf50-218.tar.gz
736c6f94fecae346a00501b197c482e146b1c6ab05fb6d2e4666e520b8e8508a  Benchmarks/SAT/RND3SAT/uuf100-430.tar.gz
1b6d59619e3c805947c5602703ff3190dfbfeff55d6cb62187838668b0fd4126  Benchmarks/SAT/RND3SAT/uuf250-1065.tar.gz
24cc9f492673e0f975fecc56b3a4d8ac21c385cc46205d83b7491a787f43e13d  Benchmarks/SAT/RND3SAT/uuf50-218.tar.gz
```

## Anexo C. Estado esperado del conjunto DIMACS (240 archivos)

Reglas por familia (de SATLIB): `aim-*-yes1-*` sat, `aim-*-no-*` unsat; `bf*` unsat; `dubois*` unsat salvo `dubois100.cnf` (D35); `f*` (LRAN) sat; `g*` (GCP) sat; `hanoi*` sat; `ii*` sat; `par*` sat; `hole*` unsat; `pret*` unsat. JNH y SSA por la lista de abajo, que es el acuerdo de Kissat 4.0.4 (con `--relaxed`) y CaDiCaL 3.1.0 con 60 s cada uno (16 JNH sat, como dice SATLIB; 4 SSA sat y 4 unsat). Ambos respondieron lo mismo en 218 archivos; en 10 respondió solo uno (CaDiCaL rechaza por formato los ocho `pret*` y `dubois100.cnf`, Kissat no terminó `g125.18`) y en 12 ninguno (`g125.17`, `g250.29` y los diez `par32*`), donde vale la regla de familia. Ninguna respuesta contradijo una regla de familia. La familia es el nombre del tarball sin `.tar.gz`. Tabla completa (`familia/archivo estado`):

```
aim/aim-100-1_6-no-1.cnf unsat
aim/aim-100-1_6-no-2.cnf unsat
aim/aim-100-1_6-no-3.cnf unsat
aim/aim-100-1_6-no-4.cnf unsat
aim/aim-100-1_6-yes1-1.cnf sat
aim/aim-100-1_6-yes1-2.cnf sat
aim/aim-100-1_6-yes1-3.cnf sat
aim/aim-100-1_6-yes1-4.cnf sat
aim/aim-100-2_0-no-1.cnf unsat
aim/aim-100-2_0-no-2.cnf unsat
aim/aim-100-2_0-no-3.cnf unsat
aim/aim-100-2_0-no-4.cnf unsat
aim/aim-100-2_0-yes1-1.cnf sat
aim/aim-100-2_0-yes1-2.cnf sat
aim/aim-100-2_0-yes1-3.cnf sat
aim/aim-100-2_0-yes1-4.cnf sat
aim/aim-100-3_4-yes1-1.cnf sat
aim/aim-100-3_4-yes1-2.cnf sat
aim/aim-100-3_4-yes1-3.cnf sat
aim/aim-100-3_4-yes1-4.cnf sat
aim/aim-100-6_0-yes1-1.cnf sat
aim/aim-100-6_0-yes1-2.cnf sat
aim/aim-100-6_0-yes1-3.cnf sat
aim/aim-100-6_0-yes1-4.cnf sat
aim/aim-200-1_6-no-1.cnf unsat
aim/aim-200-1_6-no-2.cnf unsat
aim/aim-200-1_6-no-3.cnf unsat
aim/aim-200-1_6-no-4.cnf unsat
aim/aim-200-1_6-yes1-1.cnf sat
aim/aim-200-1_6-yes1-2.cnf sat
aim/aim-200-1_6-yes1-3.cnf sat
aim/aim-200-1_6-yes1-4.cnf sat
aim/aim-200-2_0-no-1.cnf unsat
aim/aim-200-2_0-no-2.cnf unsat
aim/aim-200-2_0-no-3.cnf unsat
aim/aim-200-2_0-no-4.cnf unsat
aim/aim-200-2_0-yes1-1.cnf sat
aim/aim-200-2_0-yes1-2.cnf sat
aim/aim-200-2_0-yes1-3.cnf sat
aim/aim-200-2_0-yes1-4.cnf sat
aim/aim-200-3_4-yes1-1.cnf sat
aim/aim-200-3_4-yes1-2.cnf sat
aim/aim-200-3_4-yes1-3.cnf sat
aim/aim-200-3_4-yes1-4.cnf sat
aim/aim-200-6_0-yes1-1.cnf sat
aim/aim-200-6_0-yes1-2.cnf sat
aim/aim-200-6_0-yes1-3.cnf sat
aim/aim-200-6_0-yes1-4.cnf sat
aim/aim-50-1_6-no-1.cnf unsat
aim/aim-50-1_6-no-2.cnf unsat
aim/aim-50-1_6-no-3.cnf unsat
aim/aim-50-1_6-no-4.cnf unsat
aim/aim-50-1_6-yes1-1.cnf sat
aim/aim-50-1_6-yes1-2.cnf sat
aim/aim-50-1_6-yes1-3.cnf sat
aim/aim-50-1_6-yes1-4.cnf sat
aim/aim-50-2_0-no-1.cnf unsat
aim/aim-50-2_0-no-2.cnf unsat
aim/aim-50-2_0-no-3.cnf unsat
aim/aim-50-2_0-no-4.cnf unsat
aim/aim-50-2_0-yes1-1.cnf sat
aim/aim-50-2_0-yes1-2.cnf sat
aim/aim-50-2_0-yes1-3.cnf sat
aim/aim-50-2_0-yes1-4.cnf sat
aim/aim-50-3_4-yes1-1.cnf sat
aim/aim-50-3_4-yes1-2.cnf sat
aim/aim-50-3_4-yes1-3.cnf sat
aim/aim-50-3_4-yes1-4.cnf sat
aim/aim-50-6_0-yes1-1.cnf sat
aim/aim-50-6_0-yes1-2.cnf sat
aim/aim-50-6_0-yes1-3.cnf sat
aim/aim-50-6_0-yes1-4.cnf sat
bf/bf0432-007.cnf unsat
bf/bf1355-075.cnf unsat
bf/bf1355-638.cnf unsat
bf/bf2670-001.cnf unsat
dubois/dubois100.cnf sat
dubois/dubois20.cnf unsat
dubois/dubois21.cnf unsat
dubois/dubois22.cnf unsat
dubois/dubois23.cnf unsat
dubois/dubois24.cnf unsat
dubois/dubois25.cnf unsat
dubois/dubois26.cnf unsat
dubois/dubois27.cnf unsat
dubois/dubois28.cnf unsat
dubois/dubois29.cnf unsat
dubois/dubois30.cnf unsat
dubois/dubois50.cnf unsat
f/f1000.cnf sat
f/f2000.cnf sat
f/f600.cnf sat
gcp-large/g125.17.cnf sat
gcp-large/g125.18.cnf sat
gcp-large/g250.15.cnf sat
gcp-large/g250.29.cnf sat
hanoi/hanoi4.cnf sat
hanoi/hanoi5.cnf sat
inductive-inference/ii16a1.cnf sat
inductive-inference/ii16a2.cnf sat
inductive-inference/ii16b1.cnf sat
inductive-inference/ii16b2.cnf sat
inductive-inference/ii16c1.cnf sat
inductive-inference/ii16c2.cnf sat
inductive-inference/ii16d1.cnf sat
inductive-inference/ii16d2.cnf sat
inductive-inference/ii16e1.cnf sat
inductive-inference/ii16e2.cnf sat
inductive-inference/ii32a1.cnf sat
inductive-inference/ii32b1.cnf sat
inductive-inference/ii32b2.cnf sat
inductive-inference/ii32b3.cnf sat
inductive-inference/ii32b4.cnf sat
inductive-inference/ii32c1.cnf sat
inductive-inference/ii32c2.cnf sat
inductive-inference/ii32c3.cnf sat
inductive-inference/ii32c4.cnf sat
inductive-inference/ii32d1.cnf sat
inductive-inference/ii32d2.cnf sat
inductive-inference/ii32d3.cnf sat
inductive-inference/ii32e1.cnf sat
inductive-inference/ii32e2.cnf sat
inductive-inference/ii32e3.cnf sat
inductive-inference/ii32e4.cnf sat
inductive-inference/ii32e5.cnf sat
inductive-inference/ii8a1.cnf sat
inductive-inference/ii8a2.cnf sat
inductive-inference/ii8a3.cnf sat
inductive-inference/ii8a4.cnf sat
inductive-inference/ii8b1.cnf sat
inductive-inference/ii8b2.cnf sat
inductive-inference/ii8b3.cnf sat
inductive-inference/ii8b4.cnf sat
inductive-inference/ii8c1.cnf sat
inductive-inference/ii8c2.cnf sat
inductive-inference/ii8d1.cnf sat
inductive-inference/ii8d2.cnf sat
inductive-inference/ii8e1.cnf sat
inductive-inference/ii8e2.cnf sat
jnh/jnh1.cnf sat
jnh/jnh10.cnf unsat
jnh/jnh11.cnf unsat
jnh/jnh12.cnf sat
jnh/jnh13.cnf unsat
jnh/jnh14.cnf unsat
jnh/jnh15.cnf unsat
jnh/jnh16.cnf unsat
jnh/jnh17.cnf sat
jnh/jnh18.cnf unsat
jnh/jnh19.cnf unsat
jnh/jnh2.cnf unsat
jnh/jnh20.cnf unsat
jnh/jnh201.cnf sat
jnh/jnh202.cnf unsat
jnh/jnh203.cnf unsat
jnh/jnh204.cnf sat
jnh/jnh205.cnf sat
jnh/jnh206.cnf unsat
jnh/jnh207.cnf sat
jnh/jnh208.cnf unsat
jnh/jnh209.cnf sat
jnh/jnh210.cnf sat
jnh/jnh211.cnf unsat
jnh/jnh212.cnf sat
jnh/jnh213.cnf sat
jnh/jnh214.cnf unsat
jnh/jnh215.cnf unsat
jnh/jnh216.cnf unsat
jnh/jnh217.cnf sat
jnh/jnh218.cnf sat
jnh/jnh219.cnf unsat
jnh/jnh220.cnf sat
jnh/jnh3.cnf unsat
jnh/jnh301.cnf sat
jnh/jnh302.cnf unsat
jnh/jnh303.cnf unsat
jnh/jnh304.cnf unsat
jnh/jnh305.cnf unsat
jnh/jnh306.cnf unsat
jnh/jnh307.cnf unsat
jnh/jnh308.cnf unsat
jnh/jnh309.cnf unsat
jnh/jnh310.cnf unsat
jnh/jnh4.cnf unsat
jnh/jnh5.cnf unsat
jnh/jnh6.cnf unsat
jnh/jnh7.cnf sat
jnh/jnh8.cnf unsat
jnh/jnh9.cnf unsat
parity/par16-1-c.cnf sat
parity/par16-1.cnf sat
parity/par16-2-c.cnf sat
parity/par16-2.cnf sat
parity/par16-3-c.cnf sat
parity/par16-3.cnf sat
parity/par16-4-c.cnf sat
parity/par16-4.cnf sat
parity/par16-5-c.cnf sat
parity/par16-5.cnf sat
parity/par32-1-c.cnf sat
parity/par32-1.cnf sat
parity/par32-2-c.cnf sat
parity/par32-2.cnf sat
parity/par32-3-c.cnf sat
parity/par32-3.cnf sat
parity/par32-4-c.cnf sat
parity/par32-4.cnf sat
parity/par32-5-c.cnf sat
parity/par32-5.cnf sat
parity/par8-1-c.cnf sat
parity/par8-1.cnf sat
parity/par8-2-c.cnf sat
parity/par8-2.cnf sat
parity/par8-3-c.cnf sat
parity/par8-3.cnf sat
parity/par8-4-c.cnf sat
parity/par8-4.cnf sat
parity/par8-5-c.cnf sat
parity/par8-5.cnf sat
pigeon-hole/hole10.cnf unsat
pigeon-hole/hole6.cnf unsat
pigeon-hole/hole7.cnf unsat
pigeon-hole/hole8.cnf unsat
pigeon-hole/hole9.cnf unsat
pret/pret150_25.cnf unsat
pret/pret150_40.cnf unsat
pret/pret150_60.cnf unsat
pret/pret150_75.cnf unsat
pret/pret60_25.cnf unsat
pret/pret60_40.cnf unsat
pret/pret60_60.cnf unsat
pret/pret60_75.cnf unsat
ssa/ssa0432-003.cnf unsat
ssa/ssa2670-130.cnf unsat
ssa/ssa2670-141.cnf unsat
ssa/ssa6288-047.cnf unsat
ssa/ssa7552-038.cnf sat
ssa/ssa7552-158.cnf sat
ssa/ssa7552-159.cnf sat
ssa/ssa7552-160.cnf sat
```

## Anexo D. Generador de CNF aleatorias (`tools/randcnf.py`)

```
entrada: n (variables), k (literales por cláusula), s (semilla, entero ≥ 0)
m = (426·n + 50) div 100                       # razón 4.26 redondeada
estado = s mod 2^64
siguiente():                                    # splitmix64
    estado = (estado + 0x9E3779B97F4A7C15) mod 2^64
    z = estado
    z = ((z xor (z >> 30)) · 0xBF58476D1CE4E5B9) mod 2^64
    z = ((z xor (z >> 27)) · 0x94D049BB133111EB) mod 2^64
    devolver z xor (z >> 31)
por cada una de las m cláusulas:
    vars = []
    mientras len(vars) < k: v = 1 + siguiente() mod n; si v no está en vars, añadir v
    literal de cada v en orden: −v si (siguiente() and 1) = 1, si no v
archivo: "p cnf n m\n" y una línea por cláusula: literales separados por un espacio, luego " 0\n"
```

Nombre de archivo: `r<n>-<s>.cnf`. Ejemplo de control: `r340-1.cnf` empieza con `p cnf 340 1448`, `-266 -120 171 0`, `26 -194 241 0`.

## Anexo E. Instancias inéditas

`competition/benchmarks/r340-<s>.cnf`, n = 340, k = 3. Regla de selección: las 20 primeras semillas (de 1 en adelante) en las que MiniSat 2.2 fijado tardó más de 60 s; se midieron las semillas 1 a 35 con 3 MiniSat simultáneos y hasta dos procesos más en la máquina. Ninguno de los 20 hashes está en `meta.db` (sha256 de RESEARCH §2, 2026-12-06). Semilla, hash GBD, respuesta y tiempo de reloj de MiniSat:

```
 1  1c7cb9d5a47ec17241fa2694dcf85309  unsat  218.9 s
 2  86b766295d39fae4c7cfb96b92c8e758  unsat  231.2 s
 3  44e2a580eee16c1b35e91768883f41f2  unsat  99.5 s
 6  1c77dbdcca574125fc408c5e6d46631e  sat    101.0 s
 7  05c4198b2ab62182ad034965a07bb39f  unsat  299.2 s
 8  81b84bd0204aec8b7e6abfe588b171cc  unsat  118.3 s
10  e5f7fe487f122927d12f7b39593841fb  unsat  357.5 s
12  390b1a3fa2693b772648baaad2263149  unsat  108.0 s
14  9d921fba7b9fa7f8eae1f92be32b207c  unsat  194.0 s
15  74312364f8f21559c90f4644f1baab1f  sat    206.4 s
16  9100cb7f1a06d81b40f61b405891e997  sat    227.2 s
17  fea665c81981023f5d6a52b523bca2ff  unsat  138.5 s
20  0a6973ecea2f96ddc0b660e49cb39b75  sat    168.1 s
21  8413d25ced4ccd4d7308902e95371e61  unsat  209.9 s
22  d4aa5a88d40ae8aa185db34f5ee56c06  sat    280.4 s
23  d1a49bd1953f63e511bda3b9e299080b  unsat  106.4 s
27  0ed0f95f0f65c8bb1ee48cd61ab47d61  sat    364.2 s
28  35c7625c602fd52b11909a5dd2189acd  unsat  276.8 s
32  f607848ce9bc9edcba92384e4f9683ab  unsat  237.7 s
35  e67f84025a1c59db322b6730d663f20b  unsat  237.1 s
```
