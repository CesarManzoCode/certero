# Informe de la medición del Main 2025

Generado por `python3 -m bench report` desde `results/main2025.csv` y `results/conditions.json`; no se edita a mano.

## Conclusión

La conclusión permitida, declarada antes de medir, es **comparable**: certero y las referencias responden la misma pregunta con garantías distintas. certero escribe una prueba DRAT en cada corrida y su respuesta solo cuenta si queda certificada; MiniSat, Glucose, CaDiCaL y Kissat no generan prueba. La diferencia de tiempo es el costo de certificar, nunca un "más rápido" ni un "más lento". Solo se concluye sobre instancias resueltas y PAR-2, en esta máquina, este subconjunto de 60 instancias y estos límites. Los límites de la comparación están en [`LIMITATIONS.md`](../LIMITATIONS.md).

## Resultados por solucionador

Resuelta: para certero, SAT con modelo aceptado o UNSAT con prueba verificada; para las referencias, SAT con modelo aceptado o UNSAT, sin contradecir el resultado de GBD. Siempre sin señal, sin corte por el límite y en 600 s o menos. `sat` y `unsat` cuentan las resueltas por respuesta; `par2` suma el tiempo de reloj de cada instancia resuelta y 1200 s por cada instancia no resuelta, sobre las 60 del subconjunto.

| solver | sat | unsat | solved | par2 |
| --- | --- | --- | --- | --- |
| certero | 13 | 14 | 27 | 43003.3 |
| minisat | 11 | 9 | 20 | 50121.4 |
| glucose | 11 | 17 | 28 | 42012.5 |
| cadical | 10 | 23 | 33 | 36004.6 |
| kissat | 18 | 25 | 43 | 27580.0 |

Respuestas SAT o UNSAT que la tabla no cuenta:

| solver | SAT con modelo rechazado | UNSAT sin verificar | respuesta contraria a GBD | fuera de los límites |
| --- | --- | --- | --- | --- |
| certero | 0 | 0 | 0 | 0 |
| minisat | 0 | 0 | 0 | 0 |
| glucose | 0 | 0 | 0 | 0 |
| cadical | 8 | 0 | 0 | 0 |
| kissat | 0 | 0 | 0 | 0 |

## Condiciones de medición

Se midió con el turbo y el gobernador de CPU del sistema, sin fijarlos; sus valores registrados están abajo.

- Procesador (`cpu_model`): `AMD Ryzen 5 5600G with Radeon Graphics`
- Kernel (`kernel`): `7.3.7-arch1-1`
- Gobernador de CPU (`governor`): `powersave`
- Turbo (`boost`): `1`
- Compilador (`compiler`): `gcc (GCC) 16.2.1 20260810`
- Interfaces de red durante la medición (`network_interfaces`): `lo`
- Aislamiento (`isolation`): `unshare --user --map-current-user --net`
- Límite de memoria por proceso (bytes) (`memory_limit_bytes`): `4294967296`
- Límite del solucionador (s) (`time_limit_s`): `600`
- Límite de verificación (s) (`verify_limit_s`): `3000`
- Corridas simultáneas (`parallel_runs`): `3`
- Inicio (`started`): `2026-12-09T04:34:25Z`
- Fin (`finished`): `2026-12-09T21:14:55Z`

Binarios medidos (sha256 de la columna `solver_sha256`):

- certero: `158c88666be3955d14084d7ee44191776052b6f3675964d7750caa5ebf3d8db3`
- minisat: `e8886a00470b1e17f90dd99cd99252db6dca34f42bb6cfb30c696029185b025a`
- glucose: `1d4370a45f00505326237b06325c5be1ddb008367488709af9667bd2b2a8b43a`
- cadical: `c448458d372500ab4870d892174dd0f247505c8cb5718bfc15bb3c0ba45579ec`
- kissat: `af53b3818faf90358806179e282eb0f69f28804dd37cdb09cb1ed9bb99ae4465`

## Por instancia

Cada celda de solucionador da la respuesta y el tiempo de reloj en segundos; "(no cuenta)" marca una respuesta SAT o UNSAT no resuelta según la definición de arriba. Para certero: tamaño de la prueba en bytes, tiempo de verificación en segundos y pico de memoria de la verificación en KiB.

| instance | GBD | certero | prueba (bytes) | verificación (s) | verificación (KiB) | minisat | glucose | cadical | kissat |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 0205e2dffaef93a90c239df31755f2e1.cnf | unsat | UNKNOWN 600.349 | 2909027053 | — | — | UNKNOWN 600.018 | NONE 600.011 | UNSAT 31.268 | UNSAT 90.161 |
| 03e852aa864cfe6eb49c264b462b8157.cnf | unsat | UNSAT 0.222 | 293891 | 0.314 | 75828 | UNSAT 0.366 | UNSAT 0.361 | UNSAT 0.194 | UNSAT 8.920 |
| 04f43bb4a4f2c193a18e7195a4fd8e41.cnf | unsat | UNKNOWN 601.845 | 1641136075 | — | — | UNKNOWN 600.033 | UNSAT 507.550 | UNSAT 361.074 | UNSAT 233.068 |
| 062f58e44eb73f9274b57af5092cad90.cnf | unsat | UNKNOWN 600.086 | 763001638 | — | — | UNKNOWN 600.024 | UNSAT 563.382 | NONE 600.013 | NONE 600.008 |
| 07cea7a64248a60d509368d09d3057c2.cnf | unsat | UNKNOWN 601.983 | 167345167 | — | — | UNKNOWN 600.030 | NONE 600.023 | UNSAT 513.836 | UNSAT 27.487 |
| 081f111af59344b61346367a930e24f6.cnf | sat | SAT 0.005 | 3476 | — | — | SAT 0.005 | SAT 0.005 | SAT 0.005 | SAT 0.014 |
| 0876c518e5653369e20fb1ee0bb8db40.cnf | sat | SAT 2.361 | 4139567 | — | — | SAT 102.661 | SAT 58.610 | SAT 121.704 (no cuenta) | SAT 11.886 |
| 09cd83e233380d0ba1fc56cee88367b1.cnf | unsat | UNSAT 1.529 | 4460930 | 0.317 | 73988 | UNSAT 0.674 | UNSAT 0.566 | UNSAT 0.586 | UNSAT 1.062 |
| 0a4880c0e882e6a4a31943522573c394.cnf | unsat | UNKNOWN 600.904 | 221664661 | — | — | UNKNOWN 600.019 | NONE 600.016 | NONE 600.018 | UNSAT 472.453 |
| 0aa22564d00e9716519918d84b25c4a7.cnf | unsat | UNSAT 197.877 | 651350662 | 18.301 | 787208 | UNSAT 255.007 | UNSAT 131.375 | UNSAT 228.051 | UNSAT 411.159 |
| 0ae917c2e0c1d39cbe411c29b2f5ff08.cnf | sat | UNKNOWN 600.173 | 570256374 | — | — | UNKNOWN 600.006 | NONE 600.006 | NONE 600.008 | SAT 338.697 |
| 0c9bcbc815cf0f109b7aeef3fbffc42d.cnf | sat | UNKNOWN 600.061 | 1070602342 | — | — | UNKNOWN 600.005 | NONE 600.004 | NONE 600.007 | NONE 600.005 |
| 0ccb0f855352783a972be45188bf3164.cnf | unsat | UNSAT 70.482 | 94773544 | 49.165 | 183120 | UNSAT 138.043 | UNSAT 61.086 | UNSAT 32.703 | UNSAT 30.394 |
| 0e1d562093d5f4fc9013cf4a14a03f70.cnf | sat | SAT 6.818 | 77577517 | — | — | SAT 5.041 | SAT 6.035 | SAT 3.934 (no cuenta) | SAT 1.613 |
| 0e36fa2e12f32cde67937803299fb57b.cnf | unsat | UNSAT 104.447 | 68246069 | 2.989 | 253852 | UNSAT 4.150 | UNSAT 9.344 | UNSAT 107.486 | UNSAT 50.948 |
| 0f269188707a1b2f309dd1c70bfe22b0.cnf | unsat | UNKNOWN 600.069 | 3303671408 | — | — | UNKNOWN 600.025 | NONE 600.009 | UNSAT 60.690 | UNSAT 353.325 |
| 115fa7f61704bc12b2373aa471bc434f.cnf | sat | SAT 383.122 | 298648654 | — | — | UNKNOWN 600.006 | NONE 600.006 | NONE 600.006 | SAT 128.754 |
| 1576e239e1c17939f24688a12fb10fae.cnf | sat | SAT 1.412 | 9785091 | — | — | SAT 1.763 | SAT 1.954 | SAT 2.201 | SAT 1.442 |
| 16564a6acba6b9fc887c447d4e507767.cnf | sat | UNKNOWN 600.043 | 1089719364 | — | — | UNKNOWN 600.007 | NONE 600.005 | SAT 4.787 | SAT 292.325 |
| 16c999d046885c8e51f196e60c34d966.cnf | unsat | UNSAT 144.674 | 796541952 | 306.678 | 655048 | UNSAT 314.543 | UNSAT 72.737 | UNSAT 83.613 | UNSAT 68.023 |
| 16ff47a05b769ed6a04c7175cfc6da55.cnf | unsat | UNSAT 201.255 | 288202269 | 633.829 | 462588 | UNKNOWN 600.005 | UNSAT 189.650 | UNSAT 248.902 | UNSAT 143.307 |
| 1890f49a43a94b97828528b68c32b78e.cnf | unsat | UNSAT 51.203 | 117037936 | 78.124 | 216440 | UNSAT 54.035 | UNSAT 119.176 | UNSAT 113.924 | UNSAT 38.493 |
| 1a92907cdec0528583a8f49a818b406d.cnf | unsat | UNKNOWN 600.036 | 1023192969 | — | — | UNKNOWN 600.005 | NONE 600.005 | UNSAT 567.759 | UNSAT 386.318 |
| 1a936d41e3439d602c3ddcf96458a38c.cnf | unsat | UNSAT 0.014 | 251883 | 0.058 | 65276 | UNSAT 0.007 | UNSAT 0.007 | UNSAT 0.009 | UNSAT 0.005 |
| 1b3c7ac17705be94daaddb5f5ae4816b.cnf | unsat | UNKNOWN 604.553 | 924828692 | — | — | UNKNOWN 600.023 | NONE 600.010 | NONE 600.018 | NONE 600.007 |
| 1b9f94befb5bc867c0e882f49973f793.cnf | sat | UNKNOWN 600.573 | 1518701961 | — | — | UNKNOWN 600.016 | NONE 600.008 | NONE 600.033 | NONE 600.006 |
| 1c30806c5aa9cd54bf823c20fa078243.cnf | unsat | UNKNOWN 600.138 | 1251890560 | — | — | UNKNOWN 600.014 | NONE 600.008 | UNSAT 18.894 | UNSAT 459.934 |
| 1d18837c0ced5c18a3a4693993e61728.cnf | sat | SAT 3.988 | 15431178 | — | — | SAT 20.894 | SAT 79.317 | SAT 11.763 (no cuenta) | SAT 11.039 |
| 1d90be3e37a42432d281cf6c1b8eae4b.cnf | unsat | UNKNOWN 600.105 | 486400824 | — | — | UNKNOWN 600.005 | NONE 600.006 | NONE 600.006 | NONE 600.004 |
| 1e0d58c7e52319b3b17e343ec7ca6de5.cnf | unsat | UNSAT 213.113 | 204098752 | 394.060 | 322776 | UNKNOWN 600.009 | UNSAT 211.479 | UNSAT 339.704 | UNSAT 150.023 |
| 21b173943af57eefaac5e88bfa2662ad.cnf | unsat | UNSAT 165.004 | 319505205 | 192.541 | 450752 | UNKNOWN 600.006 | UNSAT 139.582 | UNSAT 23.488 | UNSAT 71.161 |
| 2241a1fb5bdbac0c1a3c1980ed8b332d.cnf | sat | SAT 4.680 | 11491436 | — | — | SAT 377.839 | SAT 40.910 | SAT 9.184 | SAT 30.872 |
| 22c8d6aa86d51e15ef5ab37479eda22b.cnf | unsat | UNKNOWN 600.057 | 2477397871 | — | — | UNKNOWN 600.019 | NONE 600.007 | NONE 600.013 | NONE 600.006 |
| 22df1827e3253fc824cc7ce806d75e0a.cnf | sat | SAT 8.627 | 17275028 | — | — | SAT 105.934 | SAT 291.628 | SAT 52.909 | SAT 19.878 |
| 24075575c3dbd9e9eae948dd2241b029.cnf | unsat | UNSAT 428.517 | 2617040716 | 362.324 | 1892000 | UNKNOWN 600.016 | UNSAT 184.470 | UNSAT 109.248 | UNSAT 153.037 |
| 2412325e3c099453b99c87864477363c.cnf | unsat | UNSAT 0.009 | 85429 | 0.088 | 64764 | UNSAT 0.006 | UNSAT 0.006 | UNSAT 0.006 | UNSAT 0.004 |
| 24bde22f729a988fb2394b644cb60d39.cnf | sat | SAT 46.997 | 369020210 | — | — | UNKNOWN 600.039 | SAT 211.753 | SAT 576.605 (no cuenta) | SAT 171.582 |
| 25390e9d1fa1926485db7eb2d5a20ea8.cnf | sat | UNKNOWN 600.260 | 1636229461 | — | — | UNKNOWN 600.021 | NONE 600.011 | NONE 600.006 | NONE 600.005 |
| 27570c6780aaade3dc771c6a12534fb8.cnf | sat | UNKNOWN 600.764 | 2369825701 | — | — | UNKNOWN 600.043 | NONE 600.009 | NONE 600.012 | SAT 550.498 |
| 27cb3a6ca772613c5998d7f78a55ba45.cnf | unsat | UNKNOWN 600.312 | 3530025277 | — | — | UNKNOWN 600.034 | NONE 600.010 | UNSAT 62.942 | UNSAT 434.409 |
| 28eeb2beac7005a9afa98e4d3aaca621.cnf | unsat | UNKNOWN 603.787 | 41921177 | — | — | UNKNOWN 600.020 | NONE 600.017 | NONE 600.019 | UNSAT 373.317 |
| 2925ee90763e08b2f7e79c7c713c86b9.cnf | sat | SAT 556.513 | 683982943 | — | — | UNKNOWN 600.027 | SAT 171.745 | SAT 221.461 (no cuenta) | SAT 113.428 |
| 292bedf65cee7cc38fe8b2725eb50868.cnf | unsat | UNKNOWN 600.022 | 3116872519 | — | — | UNKNOWN 600.009 | NONE 600.008 | NONE 600.010 | NONE 600.006 |
| 296fd43ed40e242875984420f29be73f.cnf | unsat | UNKNOWN 600.260 | 899043121 | — | — | UNKNOWN 600.014 | NONE 600.008 | UNSAT 40.333 | UNSAT 241.030 |
| 29b573e0f7b922c4bd0a675db005265f.cnf | unsat | UNKNOWN 600.152 | 1270325109 | — | — | UNKNOWN 600.013 | UNSAT 448.168 | UNSAT 277.062 | UNSAT 228.009 |
| 2bdfcf23ac1829912a408402a540972a.cnf | unsat | UNSAT 196.489 | 306598125 | 178.094 | 460280 | UNKNOWN 600.014 | UNSAT 37.444 | UNSAT 106.069 | UNSAT 132.000 |
| 2d0c041c0fe72dc32527bfbf34f63e61.cnf | sat | UNKNOWN 600.095 | 445579423 | — | — | SAT 351.547 | NONE 600.005 | SAT 0.342 | SAT 1.286 |
| 2de9b79919882078aea76f297fc923e5.cnf | sat | UNKNOWN 600.265 | 1095382097 | — | — | UNKNOWN 600.005 | NONE 600.005 | SAT 72.899 | NONE 600.004 |
| 334aa882de28856fc8c75885285d2a3c.cnf | sat | UNKNOWN 600.023 | 1625741515 | — | — | UNKNOWN 600.013 | NONE 600.007 | NONE 600.010 | NONE 600.004 |
| 35b9091b90bd28a492c9556d6fc4348d.cnf | sat | UNKNOWN 600.088 | 2684098162 | — | — | UNKNOWN 600.009 | NONE 600.005 | NONE 600.005 | NONE 600.004 |
| 362d153b4162127bc42796180110f483.cnf | sat | SAT 2.347 | 10421505 | — | — | SAT 1.991 | SAT 35.811 | SAT 0.522 | SAT 1.527 |
| 36ba44cf208034e2c8e84a1971b9bfd4.cnf | sat | UNKNOWN 600.104 | 1121866487 | — | — | UNKNOWN 600.006 | NONE 600.006 | NONE 600.006 | NONE 600.004 |
| 3bfa92996634d2ddc6c0568bba9a0f99.cnf | sat | UNKNOWN 600.335 | 515935839 | — | — | SAT 57.801 | NONE 600.006 | SAT 128.588 | NONE 600.005 |
| 3cda1cbfbcabfc71ece7961d4d6ad1bb.cnf | sat | UNKNOWN 600.300 | 4524019538 | — | — | UNKNOWN 600.009 | NONE 600.007 | SAT 570.546 (no cuenta) | NONE 600.006 |
| 416e33a8463911546e4cd87d282a7e1e.cnf | sat | UNKNOWN 600.018 | 494362686 | — | — | UNKNOWN 600.005 | NONE 600.005 | NONE 600.006 | SAT 546.484 |
| 43fbacb24ea30054dece1de179c4ca7e.cnf | sat | UNKNOWN 600.366 | 1228413693 | — | — | UNKNOWN 600.006 | NONE 600.005 | SAT 5.306 | SAT 375.086 |
| 465795fa2641c616ce76de8501672a19.cnf | sat | UNKNOWN 600.043 | 1898701625 | — | — | UNKNOWN 600.005 | NONE 600.006 | NONE 600.016 | NONE 600.006 |
| 474e9594ec7885cb1bebf66073eb2de2.cnf | sat | UNKNOWN 600.027 | 1285580445 | — | — | UNKNOWN 600.007 | NONE 600.005 | SAT 2.497 (no cuenta) | SAT 25.515 |
| 4ba2c1aa580b6497df6baf5e7e2c87be.cnf | sat | SAT 69.571 | 221102226 | — | — | SAT 329.071 | SAT 38.304 | NONE 600.018 | NONE 600.006 |
| 4c037368864330bff3940837ac28ac14.cnf | sat | SAT 542.024 | 5379427800 | — | — | UNKNOWN 600.040 | NONE 600.029 | SAT 20.987 (no cuenta) | NONE 600.008 |
