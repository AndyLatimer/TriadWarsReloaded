# Plan: terminar el mapa y portar las actividades de Sleeping Dogs

Estado a 16/11/2026 y pasos siguientes. Criterio del proyecto: **las actividades se portan tal como están en Sleeping Dogs** (sus capas del mundo, sus definiciones de misión y sus scripts), no se sustituyen por scripts propios que las imiten. Solo se escribe lógica nueva donde Triad Wars eliminó el original del ejecutable, y se dice expresamente.

**Prioridad 1: terminar el mapa.** Hoy, desde el turf del jugador se ve el mapa vacío. Las actividades dependen de las mismas capas del mundo, así que van después.

Detalle técnico de todo lo citado: [PROJECT_CONTINUITY.md](PROJECT_CONTINUITY.md) §7 (distritos) y §8 (actividades y SkookumScript).

---

## 1. Qué está hecho

| Hito | Estado | Dónde |
| :--- | :--- | :--- |
| Central, Kennedy Town y Aberdeen portados (448 secciones, 15 zonas) | Funciona: se recorren a pie, sin cierres | `tools/WorldTools/build_districts.py all`, §7.2 |
| Puertas de los pisos francos (North Point, Central, Kennedy Town) y de 3 interiores de North Point | Funciona | hook v4.5, §5 |
| Inventario de actividades: qué queda de cada una en Triad Wars | Hecho | §8.1 y §8.2 |
| **Consola SkookumScript** (`sk`, `skfile`): ejecutar código del juego en partida | Funciona (probado en dos partidas) | hook v4.6, §8.3 |
| **Lector de scripts compilados** (nombres, firmas, miembros de clase) | Funciona | `tools/SkookumTools/skookum.py`, §8.4 |
| **Convertidor de SceneLayer** (esquema de Sleeping Dogs → Triad Wars) | Implementado; paquete completo actual con 6.302 entradas verificadas; falta probar en partida | `tools/WorldTools/sdconvert.py`, `scenelayer.py`, §7.1 |
| **Capas locales de North Point que faltaban** | Fusión implementada, regenerada e instalada: 423 capas distintas añadidas, 62 excluidas por tocar un turf; falta probar en partida | `tools/WorldTools/build_districts.py`, `scenelayer.py` |
| **Sección global `HK`, recursos y texturas** | Fusión implementada e instalada: 556 capas, 690 recursos gráficos y 442 texturas distintas restauradas; falta probar en partida | `tools/WorldTools/build_districts.py`, `scenelayer.py` |

---

## 2. El vacío del turf: lo que se sabe

Observado el 13/11 desde el turf del jugador (`Turf00004`, unos `767..868, -695..-590`; el jugador aparece en `(740.7, -577.7)`): desde dentro del recinto, hacia el este y el sur, se ve una explanada plana de tierra que llega hasta el horizonte, con edificios sueltos. Falta confirmar con el usuario cuál es exactamente "el vacío" (posición y dirección en la que se ve), porque hay tres causas posibles y cada una se arregla de una forma:

1. **Triad Wars recortó sus propias secciones de North Point.** 123 de sus 262 secciones tienen menos capas de escena que en Sleeping Dogs: 2.094 frente a 2.512. Faltan, entre otras: cajas fuertes (`NP_Lockboxes`), santuarios (`NP_HealthShrines`), carreras (`R_*`, `Temp_Race*`), marcadores de matones, peatones y puntos de interés (`NP_Comm_Ped_*_HG`, `NP_*_POI_*`), efectos ambientales (`FX_Ambient`, `FX_NM_Ambient`) y la iluminación ambiental de los otros distritos (`AB_SkyIrrad`, `CT_SkyIrrad`, `NP_FW_SkyIrrad`). Triad Wars añadió las suyas (`F2P_*`, `Turf*`, `NP_Comm_Ped_SDTW_Hole_*`...). Las capas de peatones `..._SDTW_Hole_*` sugieren que Triad Wars cambió el terreno en algunos puntos.
2. **Triad Wars vació la sección global `HK`**: 263 capas frente a 667, y 11 modelos frente a 69. Añade muros de límite (`CU_BOUNDARYWALLTEST_01..003`, capa `TW_NorthPointBoundary` en `1549..1894, -168..298`). Con los distritos portados, esos muros pueden cortar el paso o dejar a la vista zonas que Triad Wars nunca mostraba.
3. **Las parcelas del turf están vacías por diseño.** En Triad Wars los edificios del turf se construyen por bloques (`UFG::TurfTemplate.mTurfBlocks`, desbloqueos por nivel). Si el servidor no manda los bloques construidos, las parcelas salen como explanadas. Esto sería un problema del servidor, no del mapa.

**Primer paso:** reproducir el vacío con su posición exacta (`pos` en el log del hook), anotar qué secciones están cargadas en ese momento (`secs all`) y comparar con la misma vista en Sleeping Dogs.

---

## 3. Pasos para terminar el mapa (en orden)

### 3.1. Diagnosticar el vacío (ver §2)
Resultado esperado: saber si es geometría que falta (causa 1 o 2) o turf sin construir (causa 3).

### 3.2. Convertidor de capas de escena (SceneLayer, chunk `0xE7F23AEE`) de Sleeping Dogs a Triad Wars
**Implementado el 15/11/2026.** Los objetos de la capa tienen el mismo formato; los 48-56 bytes extra proceden de la lista `Flow` del `default-schema-scenelayer` de Sleeping Dogs. Triad Wars eliminó esa lista y añadió cinco campos online/turf. `sdconvert.scene_layer` traduce los 25 campos comunes por uid, remapea la máscara de valores por defecto, crea los campos nuevos y desplaza intacta la cola de objetos. `scenelayer.py` permite comparar esquemas y volcar nombre, arquetipo, propiedades y posición.

Validación realizada:
* Las capas comunes de `Cell_302`, `NP_SafeHouse` y `NP_BamBamClub` reproducen exactamente el bloque de esquema de Triad Wars cuando sus valores conceptuales coinciden; todos sus objetos conservan nombre y posición.
* `build_districts.py poc --dry-run`: 1.264 SceneLayers y 72 colisiones.
* `build_districts.py all --dry-run`: 7.108 SceneLayers y 646 colisiones en las 448 secciones, sin errores (6.074 entradas, 7.085 MB planificados).

La primera regeneración del 16/11/2026 produjo 6.074 entradas y pasó la relectura completa con `0 bad`; se conserva en `build/districts-pre-scenelayer-20261116/`. Después fue sustituida por las fusiones local y global de 3.3/3.4, también verificadas. Siguiente comprobación: repetir el recorrido en partida; no lanzar la prueba automática mientras se esté usando el ordenador porque pone el juego en primer plano.

### 3.3. Devolver a North Point las capas que Triad Wars quitó
**Implementado e instalado el 16/11/2026.** `build_districts.merged_tw_sections` genera para cada sección local un `.perm.bin` con las capas de Triad Wars más las de Sleeping Dogs que falten (ya convertidas por `sdconvert.scene_layer`) y conserva la renumeración de `SceneryGroup`.

La exclusión no depende de nombres aproximados: lee de la `HK` de Triad Wars las cajas de los siete `Turf00001..07_PoliceRaid` y sus siete variantes laterales. No añade ninguna capa de Sleeping Dogs cuya caja XY las toque. Ensayo `poc --dry-run` (la fusión de secciones propias es la misma en `poc` y `all`): 423 capas distintas añadibles / 846 recursos HD+SD, 62 capas distintas excluidas / 124 recursos. En `Turf00004` quedaron fuera las capas de carreras y peatones de `Cell_302`, `Cell_306` y `Cell_307`. La sección global `HK` no se mezcla aquí.

Esta fase generó un archivo de 6.296 entradas y 7.456.104.448 bytes, conservado en `build/districts-pre-hk-merge-20261116/`. El paquete activo lo sustituye con la fusión global descrita en 3.4. Siguiente paso: probar North Point en partida y revisar el inventario con `scenelayer.py missing|find|list` si aparece algún conflicto.

### 3.4. Fusionar la sección global `HK`
**Implementado e instalado el 16/11/2026.** `build_districts.merged_hk_section` conserva todo el `HK` de Triad Wars (`Turf*`, `F2P_*`, `ChooseTurf`, muros de límite...) y añade el inventario ausente de Sleeping Dogs:

* 556 `SceneLayer` distintas / 1.112 HD+SD: actividades, `SkyIrrad`, vendedores, tiendas, aparcamientos, `Locations`, `InteriorTriggers`, misiones, etc.
* 690 recursos gráficos distintos / 1.380 HD+SD: modelos, buffers, materiales, reflexión, rig, paleta, película y el bloque permanente `TextureData`.
* 442 `iTexture` distintas / 884 HD+SD. Se concatena el `HKSTD.temp.bin` completo de Sleeping Dogs al de Triad Wars y cada descriptor copiado desplaza `mImageDataPosition` por el tamaño exacto del prefijo.

La fusión valida que el inventario resultante sea la unión exacta y que cada textura apunte dentro del temp donante. No aplica el filtro de turfs a `HK`: las cajas globales de `Locations`, misiones o `SkyIrrad` son deliberadamente amplias y producirían falsos positivos. El paquete final tiene 6.302 entradas, ocupa 7.555.489.792 bytes, pasó la relectura completa con `0 bad` y está enlazado en `beta/`. El paquete anterior está en `build/districts-pre-hk-merge-20261116/`.

### 3.5. Lo que ya estaba pendiente en los distritos (§7.3)
* `Cell_449` se queda en LOD `1/5`. Sus archivos del paquete son byte por byte los mismos que los archivos huérfanos y ya compatibles de Triad Wars, sus índices `49/42` son correctos y sus zonas `CT`/`CT_SH` están presentes. Falta probar junto al centro `(-376.6, 1574.2, 45)` y ejecutar `qload 49 1`; no hay indicios de datos ausentes o corruptos.
* Minimapa, tráfico, peatones, tiendas y territorios fuera de North Point.

---

## 4. Actividades (después del mapa)

| Actividad | Cómo se porta | Depende de |
| :--- | :--- | :--- |
| **Club de lucha** (`F_FC1`, North Point, zona `867..934, -498..-447`) | Capas `F_FC1`, `F_FC1_Ambience`, `F_FC1_TEXT` de la `HK` de Sleeping Dogs + definición del favor (`GameSlice` `F_FC1`, sus recompensas `default-rewards-progression-F_FC1*` y su disparador de progresión) + el script `FightClub`, que **Triad Wars aún tiene**. Se lanza con `start_gameslice` (expuesto a script) o desde su disparador. | 3.2 y 3.4; localizar dónde se definen los `GameSlice` (base de property sets `0x5B7FEF03` de `Global.big`) |
| **Carreras callejeras de North Point** | Capas `R_NP_01..10` (Triad Wars conserva `R_NP_02..05`) + clase `StreetRace` (está en Triad Wars) + sus `GameSlice` | Igual que el club |
| **Masajes, vendedores, cajas fuertes, santuarios** | Capas de Sleeping Dogs (§3.3 y §3.4); los scripts de masaje y vendedores siguen en Triad Wars | 3.2 |
| **Karaoke (Club Bam Bam), peleas de gallos, mahjong** | Triad Wars eliminó del ejecutable sus pantallas (`KaraokeMinigame_REMOVED`, `CockFight_REMOVED`, `PokerDiceMinigame_REMOVED`) y sus scripts. Las capas (`KaraokeBBC`, `CockfightingNP`, `PokerDice1/2`) y la interfaz (`karaokeminigame_texturepack` en `UI.big`) siguen en Sleeping Dogs, pero habría que reconstruir la pantalla C++ y el script del minijuego. **Es lo único que no se puede portar tal cual**; se deja para el final. | Todo lo anterior |

Herramientas ya disponibles para esta fase: la consola `sk` para probar en partida y `skookum.py` para leer los scripts originales (`skookum.py near FightClub`, `skookum.py sig start_gameslice`...).

---

## 5. Cómo probar sin molestar

Las pruebas automáticas (`tools/SafehouseHook/test/`) ponen la ventana del juego en primer plano y pulsan botones del mando virtual. No lanzarlas mientras alguien usa el ordenador. Necesitan el servidor local en `127.0.0.1:443`: sin él, el juego se cierra al arrancar sin dejar `[crash]` en el log.
