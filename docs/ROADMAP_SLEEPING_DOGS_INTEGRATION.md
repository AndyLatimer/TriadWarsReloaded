# ROADMAP DE INTEGRACIÓN: SLEEPING DOGS EN TRIAD WARS OFFLINE REVIVAL

> [!NOTE]
> Este documento establece el plan director, la especificación técnica y la arquitectura de ingeniería inversa para recuperar, adaptar e implementar progresivamente los sistemas, contenidos y actividades del modo historia de **Sleeping Dogs: Definitive Edition** dentro de **Triad Wars (v1.6.0.0, Changelist 541920, x64)**.

---

## 1. Justificación Técnica y Viabilidad

Ambos juegos fueron desarrollados por **United Front Games (UFG)** utilizando el mismo motor propietario: **TheoryEngine (x64)**.
Nuestras investigaciones en el ejecutable original [`TriadWars.exe`](file:///x:/projects/TriadWars/beta/TriadWars.exe) revelan que:
1. **Los interiores 3D originales siguen presentes** en los archivos de mapa (`GameHD.big`) y registrados en la tabla interna de streaming en `0x182DEF8`:
   - `Interior_SafehouseNP` (North Point Apartment)
   - `Interior_SafehouseCT` (Central Apartment)
   - `Interior_SafehouseAB` (Aberdeen Houseboat)
   - `Interior_SafehouseKT` (Kennedy Town Luxury Penthouse)
   - `Interior_DojoNP` (Master Sifu Martial Arts Dojo)
   - `Interior_Karaoke` (K-Bar Karaoke Club)
   - `Interior_BamBam` (Club Bam Bam)
   - `Interior_GDenCT` / `Interior_GDenNP` (Gambling Dens)
   - `Interior_ChuRest` (Golden Koi Restaurant)
   - `Interior_Hospital` (Central General Hospital)
2. **Las estructuras de datos de persistencia son idénticas**:
   - El archivo de guardado (`gamestate`) utiliza el formato binario `TC01` (versión 38, subversión 7 en Triad Wars vs versión 1, subversión 6 en Sleeping Dogs).
   - Las banderas de colección como `Collectible_Safehouse`, `Collectible_HealthShrine*`, `Collectible_LockBox*`, `DoorStateLocked` y `UndercoverSafehouse` existen de forma nativa en la tabla de tipos `MapBoolStat` del motor.
3. **El catálogo de modelos, física y animaciones es compatible**:
   - Esqueletos de personajes (`TSActor`), árboles de acción (`ActionTree`), físicas de vehículos y efectos visuales son directamente intercambiables.

---

## 2. Los Sistemas a Implementar (Catálogo Completo)

```mermaid
flowchart TD
    subgraph Casas["1. Pisos Francos (Safehouses)"]
        NP["North Point (Piso Inicial)"]
        CT["Central (Piso Moderno)"]
        AB["Aberdeen (Casa Flotante)"]
        KT["Kennedy Town (Ático VIP)"]
    end

    subgraph Combate["2. Combate y Artes Marciales"]
        DOJO["Dojo de North Point (Maestro Sifu)"]
        STATUES["11 Estatuas de Jade (Combos Kung Fu)"]
        FC["4 Clubes de Pelea Clandestinos"]
    end

    subgraph Minijuegos["3. Ocio y Minijuegos"]
        KARAOKE["Karaoke (K-Bar / Club Bam Bam)"]
        RACES["Carreras Ilegales de Coches/Motos"]
        COCKFIGHT["Peleas de Gallos (Apuestas)"]
        GAMBLING["Antros de Mahjong y Póker"]
    end

    subgraph Mundo["4. Coleccionables y Exploración"]
        SHRINES["50 Santuarios de Salud (+HP Máxima)"]
        BOXES["100 Cajas Fuertes Azules (Dinero + Ropa)"]
        CAMS["Cámaras de Infiltración Policial"]
    end

    subgraph Servicios["5. Servicios y Tiendas Urbanas"]
        FOOD["Vendedores Callejeros (Pork Buns / Buffs)"]
        MASSAGE["Salones de Masaje (Face Bonus)"]
        WARDROBE["Tiendas de Ropa de Diseñador"]
        GARAGE["Garajes y Servicio de Aparcacoches"]
    end

    Casas --> Combate --> Minijuegos --> Mundo --> Servicios
```

---

## 3. Desglose Detallado por Sistema

### 3.1. Los Pisos Francos (Safehouses)
En Sleeping Dogs, las casas son el refugio y centro de operaciones del jugador en los 4 distritos principales de Hong Kong.

| Piso Franco | Distrito | Características Únicas | Interior Engine | Coordenadas Puerta Ext. |
| :--- | :--- | :--- | :--- | :--- |
| **North Point** | North Point | Callejón junto al Night Market, estilo humilde | secciones `NP_SafeHouseHall` + `NP_SafeHouse` | `X: 880.1, Y: -101.9, Z: 26.27` (verificada) |
| **Central** | Central | Apartamento moderno de lujo, vistas a rascacielos | `CT_SafeHouse_01`, portada desde Sleeping Dogs (carga y se pisa) | centro `(242, 904, 20)`; puerta sin medir |
| **Aberdeen** | Aberdeen | Casa barco flotante tradicional con muelle | `AB_SafeHouse_02`, portada desde Sleeping Dogs (carga y se pisa) | centro `(-261, -768, 0)` |
| **Kennedy Town** | Kennedy Town | Ático ultralujoso con terraza y jacuzzi | `KT_SafeHouse_01`, portada desde Sleeping Dogs (carga y se pisa) | centro `(-718, 781, 42)` |

> [!WARNING]
> Comprobado el 12/11/2026 en el `SectionLayout` del mundo (`Game.big`): Triad Wars solo trae interiores de North Point. Los pisos de Central, Aberdeen y Kennedy Town no tienen sección ni ficheros; los nombres `Interior_Safehouse*` del ejecutable son otra tabla (28 entradas `Interior_*` en la función `0x1400D1EA0`), no secciones de streaming. Las coordenadas que figuraban para ellos eran estimaciones. Sí están en los datos de Sleeping Dogs y se pueden portar: ver `PROJECT_CONTINUITY.md` §7.

#### Funcionalidades previstas en cada piso (objetivo, no implementadas):
1. **Cama:** Permite dormir, adelantar el ciclo de día/noche y restablecer la salud al 100%.
2. **Armario (*Wardrobe*):** Acceso inmediato a todas las prendas, trajes de negocios, ropa de calle y atuendos con perks comprados o desbloqueados.
3. **Frigorífico:** Bebida energética *Dragon Kick* que aumenta el daño de los golpes cuerpo a cuerpo en un 50% de forma temporal.
4. **Baño / Ducha:** Bonificación pasiva de regeneración de salud fuera de combate.
5. **Garaje / Valet Exterior:** Punto de recogida exterior donde solicitar cualquiera de los **247 vehículos** desbloqueados en el inventario.
6. **Mobiliario Coleccionable:** Decoraciones desbloqueables en tiendas de muebles (aire acondicionado, estatua de dragón, pósteres, televisor moderno, saco de boxeo).

---

### 3.2. Dojos de Artes Marciales y Clubes de Pelea
El combate cuerpo a cuerpo es el pilar central del universo de Sleeping Dogs.

1. **Dojo de North Point (El Maestro Sifu):**
   - **Localización:** Templo de artes marciales en North Point (`Interior_DojoNP`).
   - **Mecánica:** Al devolver las **11 Estatuas de Jade** repartidas por Hong Kong, el Maestro entrena al personaje desbloqueando nuevos combos letales de Kung Fu:
     - *Leg Sweep* (Barrido de piernas para derribar grupos).
     - *Arm Break* (Rotura de brazo para desarmar atacantes).
     - *Dim Mak / Stun Strike* (Golpe aturdidor para neutralizar matones grandes).
     - *Climbing Attack* (Ataque con impulso sobre paredes).
2. **Los 4 Clubes de Pelea Clandestinos (*Fight Clubs*):**
   - **Arenas:**
     - North Point (Ring callejero en un solar baldío).
     - Central (Aparcamiento subterráneo bajo vigilancia).
     - Aberdeen (Almacén del muelle de carga).
     - Kennedy Town (Club privado exclusivo).
   - **Mecánica:** 6 rondas consecutivas de enemigos de dificultad creciente (brawlers, grapplers, matones con cuchillos) con recompensas masivas de dinero sucio y reputación Triad Face.

---

### 3.3. Minijuegos y Actividades de Ocio

1. **Karaoke (K-Bar y Club Bam Bam):**
   - **Engine:** `Interior_Karaoke`, `Interior_BamBam`, banderas `EnableKaraoke` y pistas en `English(US).pck`.
   - **Mecánica:** Minijuego de afinación y ritmo con canciones clásicas de los 80 (como *Girls Just Want to Have Fun*, *I Ran*, *All Out of Love*).
2. **Carreras Callejeras Ilegales (*Street Racing*):**
   - **Circuitos:** 18 carreras divididas en clases (Clase C, B, A, Superdeportivos y Motocicletas).
   - **Integración:** Utiliza el catálogo de 247 vehículos desbloqueados en el servidor local.
3. **Peleas de Gallos (*Cockfighting*):**
   - **Arenas:** Ring de apuestas en Aberdeen y Kennedy Town.
   - **Mecánica:** Apuestas de alta volatilidad con dinero del jugador.
4. **Antros de Juego Clandestinos (*Gambling Dens*):**
   - **Localizaciones:** `Interior_GDenCT` y `Interior_GDenNP`.
   - **Mecánica:** Partidas de Póker Mahjong contra IA con apuestas de dinero sucio.

---

### 3.4. Coleccionables del Mundo Abierto

1. **50 Santuarios de Salud (*Health Shrines*):**
   - Mapeados en la geometría original (`Collectible_HealthShrineNP`, `CN`, `AB`, `KT`).
   - Por cada 5 santuarios visitados con rezo de incienso, la salud máxima del jugador aumenta permanentemente en un **+10%** (hasta un total de +100% de HP).
2. **100 Cajas Fuertes Azules (*Lockboxes*):**
   - Repartidas por tejados, callejones y alcantarillas.
   - Contienen dinero en efectivo y piezas exclusivas de vestuario.
3. **Cámaras de Seguridad (*SpyCams*):**
   - Dispositivos de vigilancia que el jugador puede hackear resolviendo un minijuego numérico.
   - Una vez hackeadas, se pueden visualizar desde el televisor del apartamento para arrestar a distribuidores de droga mediante llamadas a la policía.

---

### 3.5. Servicios Urbanos y Buffs de Combate

1. **Puestos de Comida Callejera (*Food Vendors*):**
   - Venta de *Pork Buns*, bollos al vapor, dim sum y fideos que otorgan regeneración continua de vida.
   - Puestos de té de hierbas que aumentan la resistencia física contra golpes.
2. **Salones de Masaje (*Massage Parlours*):**
   - Activan el buff `MassageParlourBuff_FaceEarned_Multiplier1`, haciendo que la barra de Face se llene el doble de rápido durante el combate.
3. **Tiendas de Ropa de Diseñador:**
   - 15 tiendas repartidas por los 4 distritos con ropa de distintas marcas (Hang Seng, J. J贴, aspiracionales y alta costura).

---

## 4. Fases de Ejecución

```mermaid
flowchart LR
    Fase1["Fase 1 (ACTUAL):\nPiso Franco de North Point\n(Desbloqueo, garaje, interior)"]
    Fase2["Fase 2:\nOtros interiores de North Point\n(Dojo, Bam Bam, restaurante)"]
    Fase3["Fase 3:\nDojo y Clubes de Pelea\n(Sifu, Jade Statues, Combos)"]
    Fase4["Fase 4:\nAltares y Cajas Fuertes\n(50 Shrines, 100 Lockboxes)"]
    Fase5["Fase 5:\nMinijuegos y Actividades\n(Karaoke, Carreras, Gallos)"]

    Fase1 --> Fase2 --> Fase3 --> Fase4 --> Fase5
```

---

## 5. Fase 1: Implementación del Piso Franco de North Point

### Especificaciones de North Point (verificadas en partida):
- **Secciones del mundo:** `NP_SafeHouseHall` (#247, rellano) y `NP_SafeHouse` (#254, piso). El motor carga ambas al pisar cualquiera de las dos.
- **Puerta:** plano en `X: 880.1`, `Y: -101.90`, `Z: 26.27`.
- **Rellano (fuera):** `X: 881.30`, `Y: -101.90`, `Z: 26.30`.
- **Interior junto a la puerta:** `X: 878.90`, `Y: -101.90`, `Z: 26.32`.
- **Extensión del piso:** `X` 870..880, `Y` -103..-86.
- **Entrada/salida:** teletransporte nativo desde `dinput8.dll` (`tools/SafehouseHook`), tecla `E` o botón `Y`/Triángulo. Ninguna celda exterior declara visible el piso, así que no se puede entrar andando sin el hook.
- **Banderas de `gameplaystate`** (`SafehouseUnlocked`, `Door_SafehouseNP`, `PlayerCheckpointLocation*`...): el servidor las envía, pero no hay evidencia de que el cliente las use; en concreto ignora el punto de reaparición.

Detalle técnico y pendientes en [PROJECT_CONTINUITY.md](PROJECT_CONTINUITY.md), secciones 4 a 6.

---

## 7. Estado real (revisado el 12/11/2026)

Criterio: **FUNCIONA** = comprobado dentro del juego. **SIN VERIFICAR** = solo existen banderas en `gameplaystate` y/o endpoints en `handlers.py` que el cliente no llama (no figuran en su lista de endpoints ni en los logs del servidor); nadie ha comprobado efecto alguno en partida.

| Componente | Estado | Qué hay realmente |
| :--- | :---: | :--- |
| **Piso franco de North Point** | **FUNCIONA (entrada/salida)** | Puerta con `E` / `Y` vía `dinput8.dll` v4.3, interior con geometría y colisión. Sin aviso en pantalla y sin interacciones de muebles. |
| **Pisos de Central, Aberdeen y Kennedy Town** | **EN CURSO** | No vienen en la build 1.6.0.0; se portan desde Sleeping Dogs con `tools/WorldTools/build_districts.py` (archivo extra que monta el hook). Con el archivo completo cargan los tres pisos y los exteriores de Central se recorren a pie; solo se llega por teletransporte (faltan las puertas). Ver `PROJECT_CONTINUITY.md` §7. |
| **Dojo, Bam Bam y cocina del Golden Koi** | **FUNCIONA (entrada/salida)** | Puertas con `E` / `Y` en los dos sentidos (hook v4.2+). Los demás interiores de North Point (`NP_SweatShop`, `NP_Warehouse01`, `NP_ChopShop`...) siguen sin puerta. |
| **Dojo (Sifu), clubes de pelea, karaoke, carreras, apuestas** | **SIN VERIFICAR** | Endpoints `game/dojo`, `game/fightclubs`, `game/karaoke`, `game/races` que el cliente no llama. |
| **Coleccionables, minimapa, buffs, árboles de habilidades, trajes DLC** | **SIN VERIFICAR** | Banderas en `gameplaystate` (`Enable*Indicators`, `*Stage=5`, `*Buff_Activated`...). |
| **Redadas, encuentros callejeros, escenas del crimen** | **Parcial** | Lo propio de Triad Wars (`worldencounter/list`, `openworldcrimescene`, `operation/list`, `errands`) sí lo pide el cliente; el contenido de Sleeping Dogs añadido encima está sin verificar. |
| **Vehículo de garaje (Valet) y selector de spawn del Launcher** | **SIN VERIFICAR** | El cliente ignora `PlayerCheckpointLocation*`: aparece siempre en `(740.70, -577.66, 12.80)`. |
