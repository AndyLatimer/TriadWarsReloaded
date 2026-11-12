#!/bin/bash
# boot.sh : wait until the game has spawned the player, then close RANK UP / store / hub with the virtual pad
S="$(dirname "$0")"; L=/x/projects/TriadWars/beta/safehouse_hook.log
sleep 5; b=$(grep -n "] loaded" $L | tail -1 | cut -d: -f1)
for i in $(seq 1 90); do tail -n +$b $L | grep -q "\[pos\]" && break; tasklist | grep -qi triadwars || { echo "GAME EXITED"; exit 1; }; sleep 2; done
sleep 22; powershell -File $S/game.ps1 -Wait 200 >/dev/null
for c in "pad A 200" "pad B 200" "pad DOWN 150" "pad A 150"; do $S/hc.sh "$c" >/dev/null; sleep 2.5; done; sleep 2
tail -n +$b $L | grep -E "\[big\]|watching" | cut -c1-140
HC_WAIT=1 $S/hc.sh "secs" | head -1 | cut -c1-140
