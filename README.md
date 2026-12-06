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

## Documentos

- [`vault/CONTRACT.md`](vault/CONTRACT.md): qué hace el sistema y todas las decisiones de diseño.
- [`vault/RESEARCH.md`](vault/RESEARCH.md): fuentes primarias con su revisión fijada.
- [`LIMITATIONS.md`](LIMITATIONS.md): lo que el proyecto no demuestra.
- [`CHANGELOG.md`](CHANGELOG.md): historial de cambios.

## Resultados

Todavía no hay resultados: la medición se ejecuta al cerrar K2 y se publica en K3.
