# CrazyHead para Melodee (MPC Sample) · hoja de proyecto

Instrumento CLAP (aarch64) con pantalla propia (`melodee_screen.h`, MIT). Mismo motor que el VST: `../vst/Source/core`
(CrazyGen.h + CrazyEngine.h, sin copiar). **El código vive aquí** (antes estaba solo en el entorno de otra conversación y se perdió).

## Estructura
- `src/plugin.cpp`: CLAP (parámetros, salida estéreo, notas CLAP+MIDI, estado de texto `CHM1`, pantalla), hilo de trabajo (carga y troceo), navegador.
- `src/wav.h` lector WAV propio · `src/canvas.h` dibujo · `src/fonts.h` (Inter, OFL; `tools/gen_font.py`) · `src/cardpaths.h` busca la tarjeta.
- `vendor/`: cabeceras CLAP (MIT) y `melodee_screen.h` (MIT).
- `build.sh`: zig (`pip install ziglang`) → `build/x86_64` y `build/aarch64` (glibc ≤ 2.35, libc++ estática) y `build/CrazyHead-<v>-melodee.zip`.
- `tests/run.sh`: tarjeta y copia a stage simuladas (enlace `Datos/`), host de prueba x86 (`tests/host.cpp`): sonido, golpes fijos, MUTE/ERASE,
  tono a 90 y 180 BPM, troceo, estado, CPU y capturas de pantalla (.ppm).

## Reglas
- **Tono original por defecto**: «Seguir tempo» apagado. El tempo de Melodee solo mueve el patrón.
- No tocar el swing por ahora (petición del usuario, 01-12-2026): queda como en el motor.
- **La salida se limpia antes de `engine.process`** (el motor suma). Los anfitriones no tienen por qué darla a cero.
- Los loops viejos se liberan en el hilo de trabajo (`keepAlive`), nunca en el de audio.
- Al publicar: copiar el zip a `SH-apps/melodee/`, cambiar `file`/`v`/`size` en `app.js` y `melodee/plugins.json`,
  `python3 scripts/build_standalone.py`, subir `C` en `sw.js`.
- En cada actualización, mirar si hay novedades en keremimo/melodee-sample (SDK de pantalla, notas, transporte).

## Controles (1.1.0, como la 0.2.0)
- PULSAR = navegador (rueda elige, pulsar abre, − sube, + cierra) · RUEDA = troceado (Auto/4/8/12/16) · − / + = 20 páginas · K1–K3.
- Página 1 GOLPES FIJOS: rueda = paso (17.º = «todos»), pulsar = fijar/soltar, K1 = trozo del paso (girarlo lo fija), K2 = prob. fijos.
- MUTE = patrón nuevo (los fijos se quedan) · ERASE = dado · Pads A01–A16 = trozos.
- Nada de SHIFT: Melodee no siempre lo pasa al plugin.

## Historial
- **1.1.0** (01-12-2026): el usuario probó la 1.0.1 en la MPC: Azar FX no hacía nada, los efectos iban a todo el loop, SHIFT+rueda
  no respondía y los mandos iban mal. Pidió volver a la 0.2.0 con los cambios. Como el código de la 0.2.0 se perdió, se rehízo con su
  manejo: los 54 mandos del VST (mismos nombres y valores) en 20 páginas, PULSAR = navegador, RUEDA = troceado, MUTE/ERASE.
  Cambios que se quedan: tono original, golpes fijos (página 1: rueda paso, pulsar fijar, K1 trozo, «todos» al final de la fila),
  salida limpia. Causas: (1) parámetros 0..100 marcados «por pasos» → Melodee los movía de uno en uno; ahora solo son «por pasos»
  los de ≤ 25 valores; (2) Azar FX solo tocaba el filtro; ahora también delay, reverb y paneo por defecto (como se puede en el VST);
  (3) Melodee no pasa SHIFT+rueda: nada de SHIFT. Estado por nombre de parámetro (`p.dens=…`).
- **1.0.1** (01-12-2026): aviso del usuario con vídeo: al tocar un pad empezaba un ruido que crecía sin parar hasta quitar el plugin.
  Causa: el motor SUMA en la salida (en el VST JUCE la limpia antes) y Melodee no limpia el búfer entre bloques. Ahora se limpia en
  cada bloque. La prueba usa búferes sin limpiar, como Melodee (sin el arreglo da pico 9,1 tres segundos después del pad).
- **1.0.0** (01-12-2026): rehecho desde cero y simplificado (de 22 páginas a 5 + ARCHIVO). Tono original, golpes fijos,
  compases del loop estimados al cargar (1/2/4/8 con un tempo entre 70 y 160 cerca del de Melodee). Pruebas en x86 correctas;
  CPU x86 < 1 %; dibujo 0,3 ms. **No probado en la MPC** (ni en aarch64: no hay qemu aquí; compila y enlaza GLIBC ≤ 2.35).
- 0.1.0–0.2.0 (27/28-11-2026): primera versión (código perdido).

## Límites
- Solo WAV (PCM 8/16/24/32 o float), máx. 60 s.
- Sin transporte en marcha no suena el patrón (los pads sí).
