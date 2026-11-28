<#
 demo_finale.ps1 - Menu de demonstration finale
 AI Smart Airport - Gestion intelligente des correspondances (Systemes Temps Reel)

 Utilisation (PowerShell, dans le dossier projet_final) :
     powershell -ExecutionPolicy Bypass -File .\demo_finale.ps1
     powershell -ExecutionPolicy Bypass -File .\demo_finale.ps1 -Option 1     (lance directement l'option 1)

 Le programme A (vols) tourne dans CETTE fenetre ; les noeuds C (ordonnanceur),
 B (IA) et D (passagers) s'ouvrent dans 3 fenetres separees (affichent leur
 ETAT FINAL a la fin du test).
#>
param(
    [int]$Option = 0
)

$Root = $PSScriptRoot
if (-not $Root) { $Root = Split-Path -Parent $MyInvocation.MyCommand.Path }
$Sys   = Join-Path $Root "system"
$Sched = Join-Path $Root "sched"
$Ai    = Join-Path $Root "ai"
$script:Fenetres = @()

# ------------------------------------------------------------------ outils
function Trouver-Modele {
    foreach ($d in @($Sys, $Ai)) {
        $c = Join-Path $d "modele_correspondance.joblib"
        if (Test-Path $c) { return $c }
    }
    return $null
}

function Arreter-Noeuds {
    foreach ($n in @("node_a_vols", "node_c_sched", "node_d_passagers")) {
        Get-Process -Name $n -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    }
    $pys = @()
    try { $pys = Get-CimInstance Win32_Process -Filter "Name like 'python%'" -ErrorAction SilentlyContinue } catch { $pys = @() }
    foreach ($p in $pys) {
        if ($p.CommandLine -like "*node_b_ia.py*") { Stop-Process -Id $p.ProcessId -Force -ErrorAction SilentlyContinue }
    }
    foreach ($w in $script:Fenetres) {
        if ($w -and -not $w.HasExited) { Stop-Process -Id $w.Id -Force -ErrorAction SilentlyContinue }
    }
    $script:Fenetres = @()
}

function Ouvrir-Fenetre($titre, $commande, $couleur) {
    $texte = '$Host.UI.RawUI.WindowTitle = ' + "'" + $titre + "'" + '; $Host.UI.RawUI.BackgroundColor = ' + "'" + $couleur + "'" + '; Clear-Host; ' + $commande
    $p = Start-Process -FilePath "powershell.exe" -WorkingDirectory $Sys -PassThru `
         -ArgumentList @("-NoExit", "-NoProfile", "-Command", $texte)
    $script:Fenetres += $p
}

function Demarrer-Noeuds($politique) {
    $modele = Trouver-Modele
    if (-not $modele) {
        Write-Host "ERREUR : modele_correspondance.joblib introuvable (le copier dans system\)." -ForegroundColor Red
        return $false
    }
    foreach ($n in @("node_a_vols", "node_c_sched", "node_d_passagers")) {
        if (-not (Test-Path (Join-Path $Sys ($n + ".exe")))) {
            Write-Host ("ERREUR : " + $n + ".exe introuvable. Dans MSYS2 UCRT64 : bash build_all.sh") -ForegroundColor Red
            return $false
        }
    }
    Arreter-Noeuds
    Write-Host ""
    Write-Host ("Demarrage des noeuds (politique de l'ordonnanceur : " + $politique + ") ...") -ForegroundColor Cyan
    Ouvrir-Fenetre "C - Ordonnanceur (hub)" (".\node_c_sched.exe " + $politique) "DarkBlue"
    Ouvrir-Fenetre "B - IA (modele joblib)" ("python node_b_ia.py --modele '" + $modele + "'") "DarkMagenta"
    Ouvrir-Fenetre "D - Passagers (bus)" ".\node_d_passagers.exe" "DarkGreen"
    Write-Host "Attente du chargement du modele IA (3 s) ..."
    Start-Sleep -Seconds 3
    return $true
}

function Lancer-A($arguments) {
    Push-Location $Sys
    try { & ".\node_a_vols.exe" $arguments } finally { Pop-Location }
}

function Lire-Entier($question, $defaut) {
    $r = Read-Host ($question + " [" + $defaut + "]")
    if ([string]::IsNullOrWhiteSpace($r)) { return $defaut }
    $n = 0
    if ([int]::TryParse($r.Trim(), [ref]$n) -and $n -gt 0) { return $n }
    Write-Host ("Valeur invalide, utilisation de " + $defaut) -ForegroundColor Yellow
    return $defaut
}

function Pause-Menu {
    Write-Host ""
    Read-Host "Appuyez sur Entree pour revenir au menu" | Out-Null
}

function Titre($texte) {
    Write-Host ""
    Write-Host ("=" * 70) -ForegroundColor Cyan
    Write-Host $texte -ForegroundColor Cyan
    Write-Host ("=" * 70) -ForegroundColor Cyan
}

function Lancer-Exe($dossier, $nom) {
    $p = Join-Path $dossier ($nom + ".exe")
    if (-not (Test-Path $p)) {
        Write-Host ("ERREUR : " + $nom + ".exe introuvable. Dans MSYS2 UCRT64 : bash build_all.sh") -ForegroundColor Red
        return
    }
    Push-Location $dossier
    try { & $p } finally { Pop-Location }
}

# ------------------------------------------------------------------ options
function Option-Professeur {
    Titre "DEMO COMPLETE - le professeur declenche les evenements"
    Write-Host "TU701 : le professeur choisit le retard et la longueur de la file de securite."
    Write-Host "La porte G12 devient indisponible (10h06). L'IA estime le risque (10h08)."
    $retard = Lire-Entier "Retard de TU701 en minutes" 25
    $file   = Lire-Entier "File de securite (personnes)" 150
    if (Demarrer-Noeuds "ia") { Lancer-A @("scenario", "$retard", "$file") }
    Write-Host ""
    Write-Host "Les fenetres C, B et D affichent leur ETAT FINAL (0 incoherence attendue)." -ForegroundColor Green
}

function Option-Tout {
    Titre "DEMO 'tout' : scenario TU701 + charge normale + surcharge + tableau comparatif"
    if (Demarrer-Noeuds "ia") { Lancer-A @("tout") }
}

function Option-Surcharge {
    Titre "SURCHARGE : rafale de vols (modifier N pour doubler les evenements)"
    $n = Lire-Entier "Nombre de vols en rafale (150 puis 300 pour doubler)" 150
    if (Demarrer-Noeuds "ia") { Lancer-A @("surcharge", "$n") }
}

function Option-Politiques {
    Titre "COMPARAISON DES POLITIQUES : ia / edf / fifo (surcharge, 150 vols)"
    $recap = @()
    foreach ($pol in @("ia", "edf", "fifo")) {
        if (-not (Demarrer-Noeuds $pol)) { return }
        Write-Host ("--- Politique " + $pol + " ---") -ForegroundColor Yellow
        Lancer-A @("surcharge", "150") | Tee-Object -Variable capture | Out-Host
        $recap += ""
        $recap += ("POLITIQUE " + $pol)
        $recap += ($capture | Select-String -Pattern "URGENT moy|Echeances URGENT|Echeances WARNING|Debit" | ForEach-Object { $_.Line })
        Start-Sleep -Seconds 2
    }
    Titre "RECAPITULATIF"
    $recap | ForEach-Object { Write-Host $_ }
}

function Option-Ordonnancement {
    Titre "ORDONNANCEMENT RM / DM / EDF (Milestone 5)"
    Lancer-Exe $Sched "m5_sched"
    Write-Host ""
    Write-Host "--- Augmentation de la charge (balayage) ---" -ForegroundColor Yellow
    Push-Location $Sched
    try { & python m5_sweep.py } finally { Pop-Location }
}

function Option-Synchro {
    Titre "SYNCHRONISATION (Milestone 4) : sans / avec semaphore, bus"
    Write-Host "--- SANS synchronisation (conflit attendu) ---" -ForegroundColor Yellow
    Lancer-Exe $Sched "m4_sans_sync"
    Write-Host ""
    Write-Host "--- AVEC semaphore + mutex (0 conflit) ---" -ForegroundColor Yellow
    Lancer-Exe $Sched "m4_avec_sync"
    Write-Host ""
    Write-Host "--- Semaphore compteur : bus de transfert ---" -ForegroundColor Yellow
    Lancer-Exe $Sched "m4_bus_sem"
}

function Option-M6 {
    Titre "ORDONNANCEMENT INTELLIGENT (Milestone 6) : priorite fixe contre priorite IA"
    Lancer-Exe $Sched "m6_ai_sched"
}

function Option-Modele {
    Titre "MODELE IA : verification, risques et temps d'inference"
    $modele = Trouver-Modele
    if (-not $modele) { Write-Host "Modele introuvable." -ForegroundColor Red; return }
    Copy-Item $modele (Join-Path $Ai "modele_correspondance.joblib") -ErrorAction SilentlyContinue
    Push-Location $Ai
    try {
        & python verif_modele.py
        Write-Host ""
        & python predict.py
    } finally { Pop-Location }
}

function Option-Bench {
    Titre "CAMPAGNE DE MESURES AUTOMATIQUE (bench.py)"
    $r = Read-Host "Version rapide (environ 1,5 min) ou complete (environ 4 min) ? [R/c]"
    Push-Location $Root
    try {
        if ($r -eq "c" -or $r -eq "C") { & python bench.py } else { & python bench.py --quick }
    } finally { Pop-Location }
}

function Option-Verif {
    & (Join-Path $Root "setup_check.ps1")
}

# ------------------------------------------------------------------ menu
function Afficher-Menu {
    Clear-Host
    Write-Host ""
    Write-Host "  AI SMART AIRPORT - DEMONSTRATION FINALE (Systemes Temps Reel)" -ForegroundColor Cyan
    Write-Host "  ----------------------------------------------------------------"
    Write-Host "   1  DEMO COMPLETE : le professeur declenche retard / file (scenario)"
    Write-Host "   2  Demo 'tout' : scenario + normal + surcharge + tableau comparatif"
    Write-Host "   3  Surcharge seule (choisir N : 150, puis 300 pour doubler)"
    Write-Host "   4  Comparaison des politiques ia / edf / fifo (surcharge 150)"
    Write-Host "   5  Ordonnancement RM / DM / EDF + balayage de charge (M5)"
    Write-Host "   6  Synchronisation : sans / avec semaphore, bus (M4)"
    Write-Host "   7  Ordonnancement intelligent : priorite fixe vs IA (M6)"
    Write-Host "   8  Modele IA : verification et temps d'inference (M2)"
    Write-Host "   9  Campagne de mesures automatique (bench.py)"
    Write-Host "  10  Verifier l'environnement (setup_check)"
    Write-Host "   0  Quitter (arrete aussi les noeuds)"
    Write-Host ""
}

function Executer($choix) {
    switch ($choix) {
        1  { Option-Professeur }
        2  { Option-Tout }
        3  { Option-Surcharge }
        4  { Option-Politiques }
        5  { Option-Ordonnancement }
        6  { Option-Synchro }
        7  { Option-M6 }
        8  { Option-Modele }
        9  { Option-Bench }
        10 { Option-Verif }
        default { Write-Host "Choix inconnu." -ForegroundColor Yellow }
    }
}

if ($Option -gt 0) {
    Executer $Option
    exit 0
}

while ($true) {
    Afficher-Menu
    $c = Read-Host "Votre choix"
    if ($c -eq "0") { break }
    $n = 0
    if ([int]::TryParse($c, [ref]$n)) { Executer $n; Pause-Menu }
}
Arreter-Noeuds
Write-Host "Au revoir."
