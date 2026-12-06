# Changelog

Historial de cambios y decisiones de certero, en términos del producto. Formato basado en Keep a Changelog; versiones según SemVer.

## [Unreleased]

### Añadido

- Primer solucionador CDCL (`build/certero`, versión 0.1.0): lectura DIMACS por tokens, prueba DRAT binaria o en texto, aprendizaje 1-UIP con minimización recursiva, EVSIDS, guardado de fase y reinicios de Luby. Opciones `--proof-format`, `--proof-max-bytes`, `--time-limit` y `--no-preprocess` (aceptada; el preprocesamiento llega después). `make check` compila y corre los tests en C.

- Fundación del proyecto: contrato con las decisiones de diseño cerradas (solucionador CDCL en C11, pruebas DRAT binarias verificadas con drat-trim y con cake_lpr, comprobador de modelos independiente en Python), investigación con fuentes fijadas por commit y sha256, licencia MIT y CI que corre `make check`.
