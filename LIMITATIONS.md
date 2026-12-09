# Límites de certero

Fuente única de lo que el proyecto no demuestra. Ningún otro archivo los repite.

## Medición

- La comparación con MiniSat, Glucose, CaDiCaL y Kissat es **comparable**, no equivalente: certero escribe una prueba DRAT en cada corrida y las referencias no. La diferencia de tiempo es un costo de certificar, nunca una afirmación de "más rápido" o "más lento" en igualdad de condiciones.
- Se mide en una sola máquina (AMD Ryzen 5 5600G, 14 GiB) con 600 s y 4 GiB por corrida y 3 corridas simultáneas; la SAT Competition usa 5000 s, 32 GB y otro hardware. Los números no predicen un puesto en la competencia.
- El subconjunto del Main 2025 son 60 instancias de 64 MiB o menos sin comprimir y con resultado conocido en GBD; las instancias más grandes y las de resultado desconocido quedan fuera.
- El gobernador de CPU y el turbo no se fijan (requieren sudo); solo se registran. La medición publicada en `results/` corrió con gobernador `powersave` y turbo activo (`boost` = 1); la frecuencia pudo variar entre corridas y entre solucionadores. Tampoco se vacían cachés entre corridas.
- Las referencias se compilan desde fuentes fijadas con el GCC de la máquina; MiniSat necesita `-fpermissive` y enlace dinámico de zlib con GCC 16. No son los binarios de la competencia.
- En la medición publicada del Main, certero 1.0.0 resolvió 27 de las 60 instancias (13 SAT, 14 UNSAT): más que MiniSat (20) y menos que Glucose (28), CaDiCaL (33) y Kissat (43). Solo certero resolvió una instancia (`4c037368864330bff3940837ac28ac14.cnf`, SAT a los 542.024 s, cerca del límite). Las 33 restantes terminaron en `UNKNOWN` por el límite de 600 s.
- Instancias no resueltas en la medición publicada (`results/REPORT.md`): certero 33, MiniSat 40, Glucose 32, CaDiCaL 27 y Kissat 17 de 60. Ningún solucionador resolvió 12 de las 60 (8 SAT y 4 UNSAT según GBD); en esas 12 la medición no distingue a ningún solucionador.
- Ninguna verificación del Main se agotó: las 14 UNSAT de certero quedaron `VERIFIED` con a lo sumo 633.829 s de los 3000 s. Las 33 no resueltas de certero son `UNKNOWN` por el límite de 600 s, no por la verificación; con pruebas parciales de hasta 4 524 019 538 bytes en esas corridas, no está medido si su verificación cabría en 3000 s de haber terminado la búsqueda.
- Las filas publicadas no salen de una sola medición intercalada. certero 1.0.0 (sha256 `158c88666be3955d14084d7ee44191776052b6f3675964d7750caa5ebf3d8db3`) corrió solo, con 3 corridas simultáneas de certero, del 2026-12-09T04:34:25Z al 2026-12-09T21:14:55Z (las marcas de `results/conditions.json`); las filas de MiniSat, Glucose, CaDiCaL y Kissat son de la medición de K2 del 2026-12-07, que el banco reutilizó porque sus binarios no cambiaron. El orden intercalado por instancia de la sección 5.4 del contrato no se cumplió entre certero y las referencias, y la carga simultánea de la máquina fue distinta en cada caso; `started` y `finished` no cubren las corridas de las referencias.
- certero 0.2.0, con el mismo solucionador salvo el número de versión, resolvió 26 en K2 (filas en el historial de git, `results/main2025.csv` del commit `adb5dbb`); la diferencia es `4c037368864330bff3940837ac28ac14.cnf`, `UNKNOWN` a los 600.457 s con 0.2.0 y SAT a los 542.024 s con 1.0.0. No se comprobó si la diferencia viene de la carga de la máquina o de otra causa.
- En 8 de sus 18 respuestas SAT del Main, CaDiCaL 3.1.0 (`cadical -q`) imprimió líneas `v` sin todas las variables de la cabecera; el comprobador de modelos las rechaza (una variable sin valor no satisface nada) y cuentan como no resueltas. El conteo y el PAR-2 de CaDiCaL quedan por debajo de lo que resolvió; no se comprobó por qué imprime un modelo parcial.
- `work/runs/main/conditions.json` guarda en `started` y `finished` la hora de la última invocación de `measure`. Si una medición completa se vuelve a invocar y reutiliza las filas, ambas marcas pasan a ser las de esa invocación y no las de la medición (pasó en K2: `2026-12-09T03:45:40Z` en las dos, aunque las corridas son del 2026-12-07 y 2026-12-08). La medición publicada lleva las marcas de la invocación que corrió certero 1.0.0.
- Cada solucionador corrió una sola vez por instancia del Main en la medición publicada; las referencias no tienen ninguna repetición. La única comparación entre dos mediciones es la de certero 0.2.0 (K2) y 1.0.0 (K3), que hacen la misma búsqueda: las 14 pruebas UNSAT tienen el mismo sha256 en las dos. Aun así, el tiempo de reloj cambió: en 20 de las 26 instancias resueltas por ambas, 1.0.0 tardó más (mediana 1.18 veces el tiempo de 0.2.0 en las 22 de más de 1 s; extremos 0.88 y 1.50), y drat-trim tardó entre 0.97 y 1.46 veces lo de K2 en verificar las mismas pruebas (la más lenta pasó de 508.265 s a 633.829 s). En sentido contrario, en `4c037368864330bff3940837ac28ac14.cnf` 1.0.0 llegó más lejos en menos tiempo (prueba de 5 379 427 800 bytes a los 542.024 s, frente a 4 469 299 163 bytes a los 600.457 s con 0.2.0). Diferencias de este tamaño cambian la cuenta de resueltas cerca del límite de 600 s; los conteos y el PAR-2 publicados no tienen margen de error medido.
- El criterio de las instancias inéditas da a MiniSat 60 s y a certero 3600 s: que una instancia sea "interesante" no significa que certero la resuelva antes que MiniSat. Las 20 son 3-SAT aleatorias de 340 variables de un solo generador; no representan instancias industriales.

## Solucionador

- certero acepta a lo sumo 2^29 − 1 variables; una cabecera con más es error de lectura.
- Las cláusulas largas viven en una arena de a lo sumo 2^31 − 1 palabras de 32 bits (8 GiB); una fórmula o un conjunto de aprendidas que no quepa ahí se trata como falta de memoria y responde `s UNKNOWN`.
- El preprocesamiento tiene un presupuesto fijo de 3·10^8 pasos (visitas a literales y apariciones); en fórmulas grandes puede terminar antes de agotar la subsunción y la eliminación de variables, y la búsqueda sigue con lo simplificado hasta ese punto.
- Además del presupuesto global, cada fase de cada ronda del preprocesamiento tiene un tope de 10 pasos por literal vivo más uno por variable (al menos 10^6). Si la subsunción lo agota, las cláusulas que quedaban en su cola no se revisan; si lo agota la eliminación, la ronda termina antes de probar todas las variables candidatas.
- La vivificación prueba cada aprendida de nivel núcleo o nivel 2 una sola vez y, con su presupuesto del 10 % de las propagaciones de la búsqueda, puede no llegar a todas. Fortalece solo con los literales en el orden en que están guardados en la cláusula; otro orden podría quitar más literales. Para vivificar retrocede al nivel 0, así que cada ronda equivale a un reinicio no contado como tal.
- La lectura reserva por adelantado espacio para a lo sumo 2^24 cláusulas y tres literales por cláusula, según la cabecera; más allá de eso las estructuras crecen duplicándose. La simplificación de nivel 0 recorre toda la arena cada vez que aparecen unidades nuevas en nivel 0; en fórmulas de millones de cláusulas con muchas unidades sueltas ese costo puede pesar. Ninguno de estos costos está medido todavía en el Main 2025.
- La subsunción es solo hacia atrás: cada cláusula nueva o fortalecida busca las que subsume, pero una cláusula ya procesada no vuelve a buscarse si otra se acorta después; puede quedar alguna cláusula subsumida.
- `--time-limit` se comprueba cada 1024 conflictos, así que certero puede responder después del límite: en la medición publicada del Main respondió `UNKNOWN` hasta 4.553 s después de los 600 s.

## Certificados

- Una UNSAT cuya verificación no termina dentro de su límite cuenta como no resuelta.
- drat-trim y cake_lpr se usan como cajas negras en las revisiones fijadas; la garantía formal es la de cake_lpr, y solo se aplica en el conjunto uuf50-218.
- El comprobador de modelos es propio del proyecto, aunque está escrito en otro lenguaje y no comparte código con el solucionador.
- drat-trim lee de la CNF solo tantas cláusulas como declara la cabecera; certero lee el archivo completo (sección 2.1). Si un archivo trae más cláusulas que las declaradas, la prueba puede usar alguna que drat-trim no ve y ser rechazada. certero solo lo evita para la cláusula vacía (los `pret*.cnf`): no la usa en la búsqueda y refuta el resto; si el resto fuera satisfacible, la prueba termina con esa cláusula vacía y drat-trim la rechazaría.

## Alcance de la verificación de K1

- La corrección certificada de K1 se comprobó solo en SATLIB (3-SAT aleatorio de 20 a 250 variables y los 240 archivos DIMACS) y en las 1000 fórmulas 3-SAT aleatorias del diferencial (50 a 200 variables). No dice nada de instancias industriales ni de su rendimiento.
- `PASA dimacs incorrectas=0` admite respuestas `UNKNOWN`: garantiza que ninguna respuesta del conjunto DIMACS contradice el anexo C y que todas están certificadas, no que certero resuelva los 240 archivos en 300 s.
- El determinismo (mismas respuestas y mismo sha256 de la prueba) solo se comprobó en uuf50-218.
- El diferencial compara con Kissat y CaDiCaL, no con una verdad independiente; lo que respalda cada respuesta de certero es su certificado.

## Instancias de SATLIB

- Los archivos aleatorios de SATLIB terminan con una línea `%`; el banco los corta antes de esa línea.
- `dubois100.cnf` está mal formado (202 líneas sin el `0` final): leído como DIMACS es satisfacible, aunque SATLIB lo publica como insatisfacible. Se espera SAT.
- Donde las páginas de SATLIB se contradicen (JNH, SSA, PRET), el estado esperado sale del acuerdo entre Kissat y CaDiCaL fijados.

## Competencia

- El paquete de inscripción sigue las reglas de 2026; las de 2027 no están publicadas.
- La aceptación de la inscripción depende de los organizadores; las reglas publicadas no dicen si hay requisito de edad.
- La descripción se genera con un escritor de PDF propio, a dos columnas en Times; no usa la plantilla oficial IEEEtran. Las fuentes Times-Roman y Times-Bold no van incrustadas: el aspecto depende del visor que las sustituya.
- Las líneas `Lines changed: 3241` y `Lines generated by AI: 3241` de la descripción cuentan solo `src/*.c` y `src/*.h` (el solucionador); no cuentan el banco, los tests, las herramientas ni el generador del PDF, que también generó IA.
- `submission.json` tiene vacíos `contact_email` y `registration_email`: el paquete no está listo para enviarse hasta que César los llene.
- `PASA push` (C27) compara la rama actual con la referencia local `origin/<rama>`, sin consultar el remoto: no comprueba que GitHub tenga esos commits en ese momento, que el repositorio sea público ni que el trabajo esté en `main`.
