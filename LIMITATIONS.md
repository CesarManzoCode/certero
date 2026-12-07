# Límites de certero

Fuente única de lo que el proyecto no demuestra. Ningún otro archivo los repite.

## Medición

- La comparación con MiniSat, Glucose, CaDiCaL y Kissat es **comparable**, no equivalente: certero escribe una prueba DRAT en cada corrida y las referencias no. La diferencia de tiempo es un costo de certificar, nunca una afirmación de "más rápido" o "más lento" en igualdad de condiciones.
- Se mide en una sola máquina (AMD Ryzen 5 5600G, 14 GiB) con 600 s y 4 GiB por corrida y 3 corridas simultáneas; la SAT Competition usa 5000 s, 32 GB y otro hardware. Los números no predicen un puesto en la competencia.
- El subconjunto del Main 2025 son 60 instancias de 64 MiB o menos sin comprimir y con resultado conocido en GBD; las instancias más grandes y las de resultado desconocido quedan fuera.
- El gobernador de CPU y el turbo no se fijan (requieren sudo); solo se registran. Tampoco se vacían cachés entre corridas.
- Las referencias se compilan desde fuentes fijadas con el GCC de la máquina; MiniSat necesita `-fpermissive` y enlace dinámico de zlib con GCC 16. No son los binarios de la competencia.

## Solucionador

- certero acepta a lo sumo 2^29 − 1 variables; una cabecera con más es error de lectura.
- Las cláusulas largas viven en una arena de a lo sumo 2^31 − 1 palabras de 32 bits (8 GiB); una fórmula o un conjunto de aprendidas que no quepa ahí se trata como falta de memoria y responde `s UNKNOWN`.
- El preprocesamiento tiene un presupuesto fijo de 3·10^8 pasos (visitas a literales y apariciones); en fórmulas grandes puede terminar antes de agotar la subsunción y la eliminación de variables, y la búsqueda sigue con lo simplificado hasta ese punto.
- La subsunción es solo hacia atrás: cada cláusula nueva o fortalecida busca las que subsume, pero una cláusula ya procesada no vuelve a buscarse si otra se acorta después; puede quedar alguna cláusula subsumida.

## Certificados

- Una UNSAT cuya verificación no termina dentro de su límite cuenta como no resuelta.
- drat-trim y cake_lpr se usan como cajas negras en las revisiones fijadas; la garantía formal es la de cake_lpr, y solo se aplica en el conjunto uuf50-218.
- El comprobador de modelos es propio del proyecto, aunque está escrito en otro lenguaje y no comparte código con el solucionador.

## Instancias de SATLIB

- Los archivos aleatorios de SATLIB terminan con una línea `%`; el banco los corta antes de esa línea.
- `dubois100.cnf` está mal formado (202 líneas sin el `0` final): leído como DIMACS es satisfacible, aunque SATLIB lo publica como insatisfacible. Se espera SAT.
- Donde las páginas de SATLIB se contradicen (JNH, SSA, PRET), el estado esperado sale del acuerdo entre Kissat y CaDiCaL fijados.

## Competencia

- El paquete de inscripción sigue las reglas de 2026; las de 2027 no están publicadas.
- La aceptación de la inscripción depende de los organizadores; las reglas publicadas no dicen si hay requisito de edad.
- La descripción se genera con un escritor de PDF propio, a dos columnas en Times; no usa la plantilla oficial IEEEtran.
