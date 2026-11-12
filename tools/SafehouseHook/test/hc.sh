#!/bin/bash
# hc.sh "cmd1" "cmd2" ... : send commands to the hook, print the new log lines
L=/x/projects/TriadWars/beta/safehouse_hook.log; C=/x/projects/TriadWars/beta/safehouse_cmd.txt
before=$(wc -c < $L)
printf '%s\n' "$@" > $C
for i in $(seq 1 50); do [ -f $C ] || break; sleep 0.2; done
sleep ${HC_WAIT:-1}
tail -c +$((before+1)) $L
