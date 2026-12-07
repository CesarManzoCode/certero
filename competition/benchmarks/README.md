# Instancias inéditas de certero

Estas 20 fórmulas son las instancias nuevas que certero aporta al inscribirse en el Main de la SAT Competition. Son fórmulas 3-SAT aleatorias de 340 variables y 1448 cláusulas (razón 4.26), en formato DIMACS CNF, con nombre `r340-<semilla>.cnf`.

## Cómo se generan

Las produce el generador propio del proyecto, `tools/randcnf.py`, que implementa el algoritmo del anexo D del contrato (`vault/CONTRACT.md`): un flujo splitmix64 definido en el propio anexo, así que el archivo queda fijado byte a byte por la semilla y no depende de la versión de Python. Cada archivo se regenera con:

```
python3 tools/randcnf.py 340 3 <semilla> competition/benchmarks/r340-<semilla>.cnf
```

Semillas: 1, 2, 3, 6, 7, 8, 10, 12, 14, 15, 16, 17, 20, 21, 22, 23, 27, 28, 32 y 35. La regla de selección, el hash GBD de cada archivo, su respuesta y el tiempo medido de MiniSat están en el anexo E del contrato y, como datos del banco, en `NEW_INSTANCES` de `bench/pins.py`.

## Comprobación

`python3 -m bench newbench` comprueba que los 20 archivos existen con el hash GBD fijado, que ninguno aparece en `meta.db` de GBD, corre MiniSat (60 s) y certero (3600 s, con verificación de la prueba) y cuenta las instancias interesantes: aquellas en las que MiniSat no termina en 60 s y certero da una respuesta certificada.

## Origen y licencia

- Son inéditas: las generó este proyecto y sus hashes GBD no figuran en la base de datos de GBD (`meta.db`, tabla `features`), lo que `newbench` vuelve a comprobar en cada corrida.
- Se distribuyen bajo la licencia MIT del repositorio (archivo `LICENSE`). Son las únicas instancias versionadas: las de SATLIB y las de la competencia no se redistribuyen.
