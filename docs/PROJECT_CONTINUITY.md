# Guía de Continuidad Técnica del Proyecto (Triad Wars Offline Revival)

Este documento detalla el estado exacto del proyecto, las estructuras de memoria del motor nativo descubiertas mediante ingeniería inversa, los sistemas restaurados, los problemas pendientes identificados y las instrucciones para retomar el desarrollo.

---

## 1. Disposición del Workspace
* **`x:\projects\TriadWars\`**: Raíz del proyecto.
  - `beta/`: Instalación operativa de Triad Wars Beta 1.6.0.0 (Changelist 541920, x64, TheoryEngine).
    - `dinput8.dll`: Proxy hook compilado para la integración de pisos francos e interacciones.
    - `XINPUT9_1_0.dll`: Wrapper nativo para mandos DualSense PS5.
    - `safehouse_hook.log`: Registro en tiempo real de posición del jugador, eventos de teletransporte y estados del hook.
  - `sleeping-dogs/`: Referencia de sólo lectura de Sleeping Dogs: Definitive Edition.
  - `server/`: Código fuente del servidor local emulado (`LocalServer/LocalServer/`).
    - `handlers.py`: Controladores de red para comercio, misiones, tiendas, vehículos y estado de juego.
    - `state.json`: Base de datos de estado del jugador (inventario, bolsas, favores, estado del mundo).
    - `tools/safehouse_manager.py`: Gestor de puntos de spawn y desbloqueo de pisos francos.
  - `tools/`:
    - `SafehouseHook/`: Código fuente C++ del proxy `dinput8.cpp` y archivo de definición `dinput8.def`.
    - `xinput_dualsense/`: Código fuente del wrapper XInput para mando PS5.
    - `TheoryEngine/`: Reconstrucción de símbolos del motor de UFG.
    - `BigFileSystem/`, `FileRedirector/`, `PermToFBX/`, `SD-UltimateTexTool/`.
  - `launcher/`: Lanzador gráfico de Windows (`TriadWarsLauncher.exe`).
  - `docs/`: Informes técnicos y guías de arquitectura.

---

## 2. Puntos Clave de Ejecución
1. **Servidor Local:** Escucha en `127.0.0.1:443` (HTTPS).
   ```powershell
   cd x:\projects\TriadWars\server\LocalServer\LocalServer
   python server.py --host 127.0.0.1 --port 443
   ```
2. **Configuración del Cliente:** `beta/UserOptions.dat` debe tener `<Param key="Environment">localhost</Param>`.
   ```powershell
   python server/LocalServer/LocalServer/useroptions.py set Environment localhost
   ```
3. **Parche de Estabilidad del Motor (Spot-Shadow Pass):**
   Corrige la condición de carrera en el pase de sombras cuando los LODs no han cargado (`TriadWars.exe+0x548a`):
   ```powershell
   python server/LocalServer/LocalServer/tools/patch_exe.py apply
   ```
4. **Idioma en Español:**
   ```powershell
   python server/LocalServer/LocalServer/useroptions.py set Language Spanish
   ```
5. **Compilación de `dinput8.dll`:** (el juego debe estar cerrado: la DLL queda bloqueada mientras corre)
   ```cmd
   X:\projects\TriadWars\tools\SafehouseHook\build.bat
   ```

---

## 3. Avances Realizados en Esta Sesión

### 3.1. Corrección del Concesionario de Vehículos (Tienda de Coches)
* **Problema:** En el concesionario de coches de mundo abierto, al intentar adquirir vehículos aparecía el error: *"An unexpected error occurred"*.
* **Causa:** En `handlers.py`, el endpoint `@route("game", "purchase")` validaba si el `store_uid` y el `item_uid` figuraban en el catálogo estático `store_items.json`. Si el vehículo no estaba catalogado allí, devolvía `_ok_bags()` sin la propiedad `data.CortexUID`, provocando el fallo del cliente.
* **Solución aplicada:** Se modificó `handlers.py` (líneas 1373-1405) para incorporar un fallback que acepte compras de vehículos dinámicos, descuente el precio (o auto-recargue saldo en modo offline), asigne el vehículo a la bolsa `InventoryBag` del jugador y retorne el objeto estructurado con `data.CortexUID` y `data.mDataBags`.

### 3.2. Descubrimientos de Ingeniería Inversa en `TriadWars.exe` (Changelist 541920)
Mediante desensamblado directo del ejecutable x64, se han localizado las estructuras y funciones exactas del motor de UFG:
1. **Puntero del Jugador Local (`GetLocalPlayer`):**
   - RVA: `0x3978A0`.
   - Código: `mov rax, [rip + 0x205AD51]; ret` -> Lee `*(void**)(g_base + 0x23F25F8)`.
2. **Nodo de Transformación Gráfica:**
   - Offset en `SimObject`: `+0x58` (`TransformNodeComponent*`).
   - Matriz de mundo 4x4: `+0x80`.
   - Matriz local 4x4: `+0xC0`.
   - Bandera de actualización `mChanged`: `+0x70`.
   - Función de actualización: `UpdateWorldTransform` en RVA `0x1CA120`.
3. **Tabla Global del Actor Manager (Game Action System):**
   - Contador de actores activos: `*(uint32_t*)(g_base + 0x25E09B8)`.
   - Puntero al array de actores: `*(uint8_t**)(g_base + 0x25E09C0)`.
   - Tamaño de entrada (stride): `0xA8` bytes.
   - Offset `+0x00`: Puntero al objeto nativo `TSActor*`.
   - Offset `+0x08`: `uint32_t UID` del `SimObject` asociado.
   - Referencia inversa: `*(void**)((uintptr_t)TSActor + 0xD0) == pSimObj`.
4. **Funciones Nativas de Teletransporte del Motor:**
   - **`TSActor::TeleportToTransform(TSActor* actor, const float* matrix)` en RVA `0x5958B0`:**
     - Ejecuta `PlaceOnGround` (`0x3B3390`) sobre las coordenadas `(x, y, z)`.
     - Reserva memoria para el evento: `Malloc(0x90, "TeleportPosition", 0)` (`0x1BF580`).
     - Lee el canal del evento en `g_base + 0x229F128`.
     - Construye `TeleportPositionEvent` en RVA `0x445290`.
     - Encola el evento en el despachador oficial en `g_base + 0x23F5870` vía `QueueEvent` (`0x1F0260`).
     - Invoca `TSActor::OnTeleport` en `vtable[0x14]` / `+0xA0`.
   - **`TSActor::TeleportToTransformRaw` en RVA `0x595C70`:** Versión que omite `PlaceOnGround` y despacha el evento directo.
5. **Desprotección Crítica de Memoria:**
   - En RVA `0x185B000`, la página `.rdata` contiene los contadores de referencia que `QueueEvent` incrementa. Debe desprotegerse con `VirtualProtect(g_base + 0x185B000, 0x4000, PAGE_EXECUTE_READWRITE)` para evitar excepciones `0xC0000005`.

---

## 4. Piso Franco de North Point: datos verificados (12/11/2026)

Todo lo de esta sección sale de los datos del juego (`Game.big`, `GameHD10.big`) o de mediciones en partida con el hook v4.1.

### 4.1. Secciones del mundo
* El `SectionLayout` del mundo (`Game.big`, chunk `0x3E50F7D5`) tiene 262 secciones: 245 celdas exteriores y 17 interiores (flags `0x0006`), **todos de North Point**:
  `NP_SafeHouseHall` (#247), `NP_SafeHouse` (#254), `NP_Dojo` (#257), `NP_BamBamClub` (#260), `NP_Restaurant` (#255), `NP_SweatShop` (#249), `NP_Warehouse01` (#261), `NP_ChopShop` (#258), `NP_PendrewHQ_01` (#250), `NP_SmugglersDen01` (#256), `HK_SmugglersDen02` (#246), `NP_NightMarket_01..04`, `NP_FreeRun_02`, `NP_RoofTopChase_01`.
* **No existen** secciones para los pisos francos de Central, Aberdeen ni Kennedy Town: esos interiores no están en esta build.
* Los ficheros de cada sección están en `Data\World\Game\Section\<HD|SD>\<nombre>\<nombre>{STD,LOD,XXX}.perm.bin`. `NP_SafeHouse` está completo: modelos, texturas, colisión (`NP_SafeHouse_MergeMopp`), navmesh y 15 capas de objetos (`NPSH_Item*`, `NPSH_Bags2`...).
* `NP_SafeHouseHall` y `NP_SafeHouse` se declaran visibles la una desde la otra, y el BSP sitúa el rellano en la primera y el piso en la segunda. Al pisar cualquiera de las dos, el motor carga ambas en ~0,4 s sin forzar nada.

### 4.2. Coordenadas
* **Puerta:** plano en $X = 880.1$, $Y = -101.90$, $Z = 26.27$.
* **Rellano (fuera):** $X = 881.30$, $Y = -101.90$, suelo en $Z = 26.30$.
* **Dentro, junto a la puerta:** $X = 878.90$, $Y = -101.90$, suelo en $Z = 26.32$.
* **Extensión del piso:** $X$ 870..880, $Y$ -103..-86, $Z = 26.3$.
* Las coordenadas de muebles que figuraban aquí (nevera, inodoro, lavabo, cama, armario) eran estimaciones sin verificar y varias caían fuera del piso ($Y < -103$); se han retirado.

### 4.3. Direcciones de streaming en `TriadWars.exe`
* `UFG::SectionLayout*`: `g_base + 0x24A41A8` (nº de secciones en `+0x58`; entradas de `0x30` bytes: flags `+4`, índice vis `+6`, nombre `+0x10`).
* Tabla de estado por sección: `*(g_base + 0x24A4138)`, `0xB8` bytes por sección; byte `+0` = estado LOD, `+1` = estado STD (0 descargada, 1 cargando, 2 cargada).
* Punto de vista del streamer: `*(g_base + 0x24A4178)`, posición en `+0x0C`.
* `QueueSectionLoad(u32 seccion, int lod)`: RVA `0x2415C0` (lod 1 = LOD, 2 = STD).
* `GetFilenameForSectionIndex`: RVA `0x23F370`. BSP del mundo: `*(g_base + 0x24A4140)`.
* Función por fotograma del hilo de simulación (donde se engancha el hook): RVA `0x7A0570`.

---

## 5. Estado del hook (`SafehouseHook` v4.1)

**La puerta de North Point funciona.** Probado en juego libre: en el rellano, `E` (o `Y`/Triángulo) teletransporta dentro; junto a la puerta por dentro, saca al rellano. El piso tiene geometría y colisión y se puede recorrer.

Por qué fallaban las versiones anteriores:
1. v1-v3 corrían en un hilo de Windows y escribían la matriz de transformación; la física devolvía al personaje a su sitio. La v4 se ejecuta en el hilo de simulación y envía el mismo `TeleportEvent` que usa el motor.
2. Las pruebas del 11/11 que daban "interior sin cargar" se hicieron con el diálogo **RANK UP STATUS** abierto (aparece justo al cargar la partida). Con un diálogo a pantalla completa el streamer se queda con una cámara fija a $Z = 330$ y no sigue al jugador: el teletransporte se aplica, pero la sección destino no se carga. No es un fallo del hook.

Herramientas de depuración (ver cabecera de `dinput8.cpp`): teclas `F7`/`F8`/`F9` y el fichero `beta\safehouse_cmd.txt` con los comandos `tp`, `tpraw`, `probe`, `pos`, `secs`, `qload` y `pad`. `pad A` permite cerrar por script los diálogos que solo aceptan mando (ni teclado ni ratón sirven en el RANK UP).

Receta de prueba automática: arrancar servidor y juego, esperar ~45 s, escribir `pad A 200` en `safehouse_cmd.txt`, luego `tp 881.30 -101.90 26.27` y `secs`.

---

## 6. Pendiente

1. **Aviso en pantalla** en la puerta ("Pulsa E"). Ahora solo hay un pitido y una línea en el log.
2. **Interacciones dentro del piso** (cama, armario, nevera...). En la v3 eran casi todas marcadores que solo escribían en el log; no hay nada funcional. Punto de partida: las 15 capas de objetos de `NP_SafeHouseXXX.perm.bin` (chunk `0xE7F23AEE`), que traen los objetos originales de Sleeping Dogs con sus posiciones reales.
3. **Otros interiores de North Point** (Dojo, Bam Bam, restaurante...): existen como secciones; falta localizar sus puertas y comprobar si alguna sección exterior los declara visibles (para el piso franco ninguna celda exterior lo hace: por eso hace falta el teletransporte).
4. **Punto de reaparición.** El cliente ignora `PlayerCheckpointLocation*` de `gameplaystate`: con `840.50, -320.20, 5.30` guardado en `state.json`, el jugador aparece en `(740.70, -577.66, 12.80)`. Además `840.5, -320.2` no es la puerta real. La "Opción A" (spawn directo en el interior vía `state.json`) queda descartada mientras no se encuentre qué decide el spawn.
5. **Endpoints de Sleeping Dogs en `handlers.py`** (`game/dojo`, `game/fightclubs`, `game/karaoke`, `game/races`, `game/safehouses`): no están en la lista de endpoints del cliente ni aparecen en los logs del servidor; el juego no los llama.

---

## 7. Resto de distritos (Central, Aberdeen, Kennedy Town): estudio de viabilidad (12/11/2026)

Comparación del mundo de Triad Wars (`beta/`) con el de Sleeping Dogs DE (`sleeping-dogs/`), hecha con `tools/WorldTools/world.py <carpeta del juego>`:

| | Triad Wars 1.6.0.0 | Sleeping Dogs DE |
| :--- | :--- | :--- |
| Secciones del mundo | 262 (244 celdas + 17 interiores + `HK`) | 710 (587 celdas + interiores + capas alternativas) |
| Extensión del BSP (X) | -184 .. 2418 | -2030 .. 2418 |
| Capas del `SectionLayout` | `Base` | `Base`, `Night`, `Festival`, `NewYear`, `Ghost`... |

* **Triad Wars solo trae North Point.** Sus 262 secciones son un subconjunto exacto de las de Sleeping Dogs (mismos nombres); faltan 448: todos los exteriores e interiores de Central, Aberdeen y Kennedy Town. No es que estén desactivados: los ficheros no están en los `.big`.
* **Los formatos coinciden a nivel de contenedor.** Misma ruta (`Data\World\Game\Section\<HD|SD>\<nombre>\<nombre>{STD,LOD,XXX}.perm.bin`), mismos tipos de chunk en las secciones comunes y en las que solo tiene Sleeping Dogs (`CT_SafeHouse_01`, `AB_SafeHouse_02`, `KT_SafeHouse_01`...), mismo `Region.perm.bin` (`Data\World\Game\Region.perm.bin`: BSP + `SectionLayout` + `RoadNetwork`). La red de carreteras de Triad Wars ya cubre toda la isla (2,67 MB frente a 2,70 MB).
* **Sin comprobar:** compatibilidad binaria de cada tipo de chunk (39 clases cambiaron entre ambos motores, ver `COMPATIBILITY_SLEEPING_DOGS.md`), recursos compartidos de los que dependen esas secciones (zonas, props, texturas globales), y cómo descubre el motor los `.big` numerados.

Plan por hitos, cada uno decide si se sigue:
1. **Carga de ficheros sueltos.** Añadir al hook una redirección de ficheros (equivalente a `tools/FileRedirector`, que es para Sleeping Dogs) o generar `.big`/`.bix` nuevos. El `.bix` es una lista de entradas de 24 bytes ordenada por hash de ruta; nº de entradas en `+0x70`.
2. **Prueba de concepto:** sustituir `Region.perm.bin` por el de Sleeping Dogs y cargar una sola sección nueva (p. ej. `CT_SafeHouse_01`, centro `(242, 904, 20)`) teletransportándose a ella. Si el motor la carga y se puede pisar, el resto es volumen.
3. **Volcado masivo** de las 448 secciones (HD y SD) y de sus dependencias desde `sleeping-dogs/*.big`.
4. **Jugabilidad:** minimapa, tráfico y peatones, y los sistemas de territorio de Triad Wars fuera de North Point.

Centros de los pisos francos en Sleeping Dogs: `CT_SafeHouse_01` `(242, 904, 20)`, `AB_SafeHouse_02` `(-261, -768, 0)`, `KT_SafeHouse_01` `(-718, 781, 42)`.
