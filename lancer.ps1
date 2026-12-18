# SPDX-License-Identifier: GPL-3.0-or-later
# LexCore - construire et lancer depuis Windows (via WSL Debian)
param([switch]$Test)
$cible = if ($Test) { 'test' } else { 'run' }
wsl -d Debian -- bash -c "cd '/mnt/c/Users/$env:USERNAME/LexCore' && make $cible"
