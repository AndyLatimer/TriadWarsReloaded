# Scripts de prueba del hook

Para Git Bash, con el juego en `X:\projects\TriadWars\beta`. Ver `docs/PROJECT_CONTINUITY.md` §5.

* `hc.sh "cmd" ...` escribe comandos en `beta\safehouse_cmd.txt` y muestra las líneas nuevas del log (`HC_WAIT=s` para esperar más).
* `game.ps1 -Keys 0x12 -Shot nombre` pone el juego en primer plano, pulsa teclas (códigos de escaneo; `0x12` = E) y guarda una captura junto al script.
* `boot.sh` espera a que aparezca el jugador y cierra RANK UP, tienda y menú con el mando virtual (requiere `betasafehouse_virtualpad` antes de arrancar); reintenta "Return to world" si el POV sigue congelado.
* Para mover al jugador usar `hc.sh "stick 0 1 3000"` (stick izquierdo del mando virtual): las teclas que envía `game.ps1` no mueven al personaje.
* `minidump.py` lee un `.dmp` de `beta\crash_reports` sin símbolos. El informe `[crash]` del log suele bastar.
