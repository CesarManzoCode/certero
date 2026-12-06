# Investigación: fuentes primarias con revisión fijada

Fecha de verificación: 2026-12-06, en la máquina de César (Ryzen 5 5600G, 14 GiB, Arch Linux, kernel 7.3.4-arch1-2, GCC 16.2.1, GNU Make 4.4.1, Python 3.14.10).

Convención: **[verificado]** se ejecutó o se leyó en la fuente primaria en esa fecha; **[investigación]** viene de los archivos de investigación adjuntos y no se volvió a comprobar; **[hipótesis]** no está comprobado.

## 1. Reglas de la SAT Competition 2026

| Hecho | Fuente |
| --- | --- |
| Salida: comentarios `c `, exactamente una línea `s ` (`SATISFIABLE`, `UNSATISFIABLE`, `UNKNOWN`), líneas `v ` de hasta 4096 caracteres, la última terminada en `0`; se admiten asignaciones parciales. No se mencionan códigos de salida. [verificado] | https://satcompetition.github.io/2026/output.html |
| La prueba UNSAT del Main se escribe en un archivo llamado `proof.out`. Según el verificador elegido (DPR, GRAT o VeriPB) se pasa a dpr-trim, gratgen o veripb. Una prueba rechazada o un modelo incorrecto descalifican. [verificado] | https://satcompetition.github.io/2026/output.html |
| Documento del verificador cake_lpr: la cadena de extremo a extremo es `drat-trim input.cnf input.drat -L input.lrat` seguido de `cake_lpr input.cnf input.lrat`; el éxito es la línea `s VERIFIED UNSAT` en la salida estándar; todo error va a la salida de error. [verificado] | https://satcompetition.github.io/2026/downloads/checkers/cakelpr.pdf |
| Main: 5000 s y 32 GB por corrida, 300 a 600 instancias, HoreKa Blue con 7 corridas por nodo de 76 núcleos; PAR-2 = "the sum of the runtime plus twice the timeout for unsolved instances". [verificado] | https://satcompetition.github.io/2026/tracks.html |
| Sub-pistas de solucionadores generados o ajustados por IA dentro de Main, Experimental, Parallel y Cloud: mismas reglas que su pista, sin premios regulares, premio aparte al mejor de cada pista. [verificado] | https://satcompetition.github.io/2026/tracks.html |
| La descripción declara código base y versión, cuántos cambios (líneas o fracción), cuántos se deben a IA (aunque sean cero) y qué heurísticas ajustó la IA (aunque ninguna). [verificado] | https://satcompetition.github.io/2026/rules.html |
| Descripción de 1 a 2 páginas, estilo IEEE Proceedings, en PDF, con autores y "present institutional affiliations". [verificado] | https://satcompetition.github.io/2026/rules.html |
| 20 instancias inéditas por equipo del Main, al menos 10 "interesting": "not too easy (solvable by MiniSat in a minute) or too hard (unsolvable by the participants own solver within one hour)". [verificado] | https://satcompetition.github.io/2026/rules.html |
| El código fuente debe estar disponible "licensed for research purposes". [verificado] | https://satcompetition.github.io/2026/rules.html |
| El correo de inscripción debe llevar nombre del solucionador, autores, pistas, benchmarks y, si aplica, el verificador elegido. La dirección no aparece. No hay requisito de edad publicado. [verificado] | https://satcompetition.github.io/2026/rules.html |
| Lista de instancias del Main 2026: `track_main_2026.uri`, descarga con `wget --content-disposition -i`. Fuentes de 13 solucionadores del Main 2026 publicadas. [verificado] | https://satcompetition.github.io/2026/downloads.html |
| Calendario de 2026 y antecedentes de resultados (2025, 2022). [investigación] | Archivos 00 y 01 de la investigación |

## 2. Instancias

| Hecho | Fuente |
| --- | --- |
| GBD: lista de URLs por consulta con `https://benchmark-database.de/getinstances?query=track%3Dmain_2025&context=cnf` (399 URLs de la forma `http://benchmark-database.de/file/<hash>`). [verificado] | https://benchmark-database.de/ |
| `meta.db` (`https://benchmark-database.de/getdatabase/meta.db`, 30 396 416 bytes, sha256 `5b8bbc767bc5300cca6a12717fb2d7c8d52ccee24aced4447d71846352744ff3` el 2026-12-06): tabla `features` con columnas `hash, local, filename, isohash, family, author, track, result, proceedings, minisat1m, isohash2`; tabla `track (hash, value)`. Main 2025: 400 instancias, 172 sat, 171 unsat, 57 unknown. [verificado] | https://benchmark-database.de/getdatabase/meta.db |
| `base.db` (`https://benchmark-database.de/getdatabase/base`, sha256 `15a3d19fd23ba72dd7c77b1b86113873f160760fa1c9710e9e5ed6a23ba29d84` el 2026-12-06): columnas `bytes`, `clauses`, `variables` y 57 más. De las 343 del Main 2025 con resultado conocido, 276 miden 64 MiB o menos sin comprimir. [verificado] | https://benchmark-database.de/getdatabase/base |
| Hash GBD = MD5 del flujo normalizado: por cada cláusula sus literales seguidos de un espacio y `0`, cláusulas separadas por un espacio, sin cabecera ni comentarios (`GBDHash.h`). Comprobado con la instancia `b628043a07c5576dd6cd21c9d73a69e0` del Main 2025. [verificado] | https://github.com/Udopia/gbdc, commit `374b852fa09beacc1a14e840297010306ae92246`, `src/identify/GBDHash.h` |
| SATLIB: tarballs en `https://www.cs.ubc.ca/~hoos/SATLIB/Benchmarks/SAT/...`; uf20-91 (1000), uf/uuf50-218 (1000 + 1000), uf/uuf100-430 (1000 + 1000), uf/uuf250-1065 (100 + 100); conjunto DIMACS de 12 familias, 240 archivos. Los sha256 están en el anexo B del contrato. [verificado] | https://www.cs.ubc.ca/~hoos/SATLIB/benchm.html |
| Defectos de archivo en SATLIB: `dubois100.cnf` tiene 202 líneas sin el `0` final (598 cláusulas por la semántica DIMACS frente a 800 en la cabecera; Kissat sin `--relaxed` lo rechaza y con `--relaxed` responde SAT); los ocho `pret*.cnf` terminan con una línea `0` suelta (una cláusula vacía más de lo que dice la cabecera). [verificado] | archivos de `dubois.tar.gz` y `pret.tar.gz` |
| Los 5200 archivos de uf20-91 a uuf250-1065 terminan con una línea `%` y otra `0`. CaDiCaL y Kissat los rechazan (`parse error: expected digit or '-'`) y drat-trim da `s NOT VERIFIED` con una prueba válida; cortados antes del `%`, CaDiCaL responde y drat-trim verifica. Dentro de los tarballs los archivos están en subdirectorios (p. ej. `UUF50.218.1000/uuf50-01.cnf`). [verificado] | tarballs del anexo B |
| Las páginas de SATLIB se contradicen: JNH dice 16 satisfacibles y lista 13 nombres (uno repetido); PRET dice "forced to be unsatisfiable" y su tabla marca "yes". [verificado] | descr.html de JNH y PRET |
| Licencia de las instancias de SATLIB y de la competencia: no declarada en las páginas leídas. [investigación] | Archivo 01 |

## 3. Solucionadores de referencia (fuentes fijadas)

Tarballs de `https://codeload.github.com/<repo>/tar.gz/<commit>`; el sha256 se recalculó dos veces con el mismo resultado.

| Herramienta | Revisión | sha256 del tarball | Licencia | Compilación verificada aquí |
| --- | --- | --- | --- | --- |
| Kissat 4.0.4 (`arminbiere/kissat`, tag `rel-4.0.4`) | `8af8e56f174b778aef3aa45af9f739b2a5f492c2` | `9268b6daaf76ea34ea9da503338beddc5539eb783d1a83a37a7af2a028f3b236` | MIT | `./configure && make` → `build/kissat` [verificado] |
| CaDiCaL 3.1.0 (`arminbiere/cadical`, tag `rel-3.1.0`) | `6b3d70b9ce00ecbce3f829bab76d185f0e92618c` | `b531bb4fef82f7fd6c8741491d06e2ab085b2c725f38dee84b492632a617cc47` | MIT | `./configure && make` → `build/cadical` [verificado] |
| MiniSat 2.2 (`niklasso/minisat`, master) | `37dc6c67e2af26379d88ce349eb9c4c6160e8543` | `3db05b02f91c4b097b7962e523225aa5e6fa9a6c0d42704a170b01b069cdfcfe` | MIT | Con GCC 16 `make r` falla (declaración `friend` con argumento por omisión; enlace estático de zlib). Funciona `make r MINISAT_REL="-O3 -D NDEBUG -fpermissive" MINISAT_LDFLAGS="-Wall -lz"` → `build/release/bin/minisat` [verificado] |
| Glucose 4.2.1 (`audemard/glucose`, tag `4.2.1`) | `084d7375975408a06a1397cc4bc645a73b97fa65` | `254e3a5b48504062d933d7377b8c047df784ee7ea4bd529e3fb80427c5456307` | MIT (secuencial) | En `simp/`: `make rs` falla (no hay zlib estática); `make r` → `simp/glucose_release` [verificado] |

MiniSat 2.2 en 3-SAT aleatorio con razón 4.26 (generador del anexo D): n = 250, 1 a 3 s; n = 300, de 1 a 40 s; n = 340 semilla 1 (UNSAT), 219 s; n = 350 semilla 1, más de 120 s. [verificado]

## 4. Verificadores

| Herramienta | Revisión | sha256 del tarball | Hechos verificados aquí |
| --- | --- | --- | --- |
| drat-trim (`marijnheule/drat-trim`) | `2e3b2dc0ecf938addbd779d42877b6ed69d9a985` | `a75e5a2072fa5a5493ee8504067661c6b452d45a32f889ac5b2c9470c227b58c` | Licencia MIT. `gcc -O2 -o drat-trim drat-trim.c`. Uso `drat-trim INPUT PROOF [opciones]`; `-t <lim>` límite en s (por omisión 40000), `-L FILE` escribe LRAT, `-l FILE` lemas del núcleo en DRAT, `-i` fuerza binario, `-I` fuerza ASCII, `-w` sin avisos. Acepta DRAT binario (`a`/`d`, literales en codificación variable de 2·v+signo, terminados en byte 0). Imprime `s VERIFIED` (sale 0) o `s NOT VERIFIED` (sale 1); en tiempo agotado imprime `s TIMEOUT` y sale 0; sin memoria imprime `c MEMOUT...` y sale 0. Las líneas de salida empiezan con `\r`. `-S` es modo de chequeo SAT de pruebas (hacia adelante), no un comprobador de modelos. |
| cake_lpr (`tanyongkiam/cake_lpr`, tag `cake_lpr/v1.0.0`, "Final release" del 2026-11-01) | `033aad53d1733bd4b8ca41cf6f1b5fb5d84f8de2` | `cde6b4359c57648bf92be86bbbd89891bff0e145eefbffb7140f9e4d4d094391` | Licencia BSD-3-Clause (texto de CakeML reproducido en `LICENSE`). `make` compila `basis_ffi.c` + `cake_lpr.S` con `cc -O2`. Uso `cake_lpr <cnf> <lrat>`; acepta LRAT/LPR en texto o binario. Éxito: `s VERIFIED UNSAT` en stdout. **Sale con 0 también cuando rechaza** (p. ej. `c empty clause not derived at end of proof` en stderr). Heap y pila por omisión 4096 MiB cada uno; con `ulimit -v 4194304` falla al arrancar (sale 3) salvo que se pase `--CML_HEAP_SIZE=2048 --CML_STACK_SIZE=512`. |
| Cadena DRAT binario → `drat-trim -L` → `cake_lpr` | — | — | Comprobada con los ejemplos de drat-trim (`example-Schur`, `example-4-vars`, `example-5-vars`): las tres dan `s VERIFIED UNSAT`. Con las 20 primeras de uuf50-218 y pruebas de CaDiCaL 3.1.0: las 20 LRAT originales dan `s VERIFIED UNSAT`; quitando la línea del lema de mayor ID citado por el paso de la cláusula vacía, cake_lpr rechaza las 20 (`c Checking failed at line: … Reason: clause index unavailable`). En cambio, quitando del DRAT la última adición antes de la cláusula vacía, drat-trim acepta las 20. |
| dpr-trim (`marijnheule/dpr-trim`) | `2dff40530dbc6ac78e52bfe917f872cb16780418` | — | Se compila el binario `dpr-trim` (el objetivo `decompress` de su Makefile falla). No se usa. |

## 5. Máquina y sistema

| Hecho | Cómo |
| --- | --- |
| AMD Ryzen 5 5600G, 6 núcleos y 12 hilos; 14 GiB de RAM total, 3 GiB de swap. [verificado] | `lscpu`, `free -g` |
| 218 GiB libres en `/home`. [verificado] | `df -h` |
| Gobernador `powersave`, boost activado (`/sys/devices/system/cpu/cpufreq/boost` = 1). `sudo` pide contraseña. [verificado] | sysfs, `sudo -n true` |
| `unshare --user --map-current-user --net` funciona sin privilegios: dentro solo existe `lo` y `curl` falla al resolver nombres. [verificado] | util-linux 2.42.4 |
| Disponibles: gcc, clang, make, python3, git, gh, xz, curl, wget, pdfinfo, pdftotext, prlimit, `/usr/bin/time`, bubblewrap, systemd-run. No disponibles: cmake, pdflatex, typst, pandoc, pip, perf, cpupower. [verificado] | `command -v` |
| GitHub Actions: `actions/checkout` v7.0.1 (2026-07-20); `ubuntu-latest` = Ubuntu 26.04. [verificado] | `gh api repos/actions/checkout/releases/latest`; README de `actions/runner-images` |
