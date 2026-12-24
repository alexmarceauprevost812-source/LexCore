# SPDX-License-Identifier: GPL-3.0-or-later
# LexOS dans VirtualBox, en une commande : cree la machine "LexOS" si elle manque, met l'ISO, demarre.
# Ne touche a aucune autre machine, et n'efface rien. LexOS tourne en memoire : aucun disque.
param([string]$Iso = "$PSScriptRoot\..\build\lexos-cle.iso", [string]$Nom = "LexOS", [string]$Mode = "gui")
$V = "$env:ProgramFiles\Oracle\VirtualBox\VBoxManage.exe"
function Stop-Essai($texte) { Write-Host "ARRET : $texte" -ForegroundColor Red; exit 1 }
function Invoke-Vm { & $V @args; if ($LASTEXITCODE -ne 0) { Stop-Essai "VirtualBox a refuse : $($args -join ' ')" } }

if (-not (Test-Path $V)) { Stop-Essai "VirtualBox n'est pas installe." }
if (-not (Test-Path $Iso)) { Stop-Essai "l'ISO est introuvable : $Iso" }
$Iso = (Resolve-Path $Iso).Path

if ((& $V list runningvms) -match "^`"$([regex]::Escape($Nom))`" ") { Stop-Essai "$Nom tourne deja. Ferme sa fenetre d'abord." }
if (-not ((& $V list vms) -match "^`"$([regex]::Escape($Nom))`" ")) {
    Write-Host "Je cree la machine $Nom..."
    Invoke-Vm createvm --name $Nom --ostype Other --register | Out-Null
    Invoke-Vm storagectl $Nom --name IDE --add ide
}
Invoke-Vm modifyvm $Nom --memory 1024 --vram 32 --graphicscontroller vboxvga --mouse ps2 --keyboard ps2 --boot1 dvd --rtc-use-utc on --audio-enabled off --nic1 none
Invoke-Vm storageattach $Nom --storagectl IDE --port 1 --device 0 --type dvddrive --medium $Iso
Invoke-Vm startvm $Nom --type $Mode | Out-Null
Write-Host "LexOS demarre. Clique dans la fenetre pour donner la souris a LexOS ; la touche Ctrl de DROITE la rend a Windows." -ForegroundColor Green
