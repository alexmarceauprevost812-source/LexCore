#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS - le terminal du cote Wine (lexos-terminal) : xterm en noir, avec le shell en
# couleurs de LexOS (lexterm). Son nom finit en .exe : lexos-fenetres le range du cote Wine.
# Usage : lexos-terminal [nom de la fenetre]
export COLORTERM=truecolor
[ -d "${HOME:-/}" ] && cd "${HOME:-/}" 2> /dev/null
exec /usr/bin/xterm -name "${1:-terminal.exe}" -title "Terminal LexCore" -geometry 96x24 -bg '#0c0c0c' -fg '#e8e8ea' -cr '#ff6a00' \
    +lc -u8 -b 6 -sl 5000 -xrm '*VT100.scrollBar: false' -xrm '*VT100.directColor: true' -xrm '*VT100.allowTitleOps: true' -e /bin/lexterm
