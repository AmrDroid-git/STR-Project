<#
 setup_check.ps1 - Verification de l'environnement avant la demonstration
 AI Smart Airport (Systemes Temps Reel)

 Utilisation (PowerShell, dans le dossier projet_final) :
     powershell -ExecutionPolicy Bypass -File .\setup_check.ps1
#>
$Root = $PSScriptRoot
if (-not $Root) { $Root = Split-Path -Parent $MyInvocation.MyCommand.Path }
$Sys   = Join-Path $Root "system"
$Sched = Join-Path $Root "sched"
$Ai    = Join-Path $Root "ai"

$script:Problemes = 0
$script:Alertes = 0

function Ok($msg)    { Write-Host ("  [ OK ] " + $msg) -ForegroundColor Green }
function Ko($msg, $conseil) {
    Write-Host ("  [ KO ] " + $msg) -ForegroundColor Red
    if ($conseil) { Write-Host ("         -> " + $conseil) -ForegroundColor Yellow }
    $script:Problemes++
}
function Warn($msg, $conseil) {
    Write-Host ("  [ !! ] " + $msg) -ForegroundColor Yellow
    if ($conseil) { Write-Host ("         -> " + $conseil) -ForegroundColor Yellow }
    $script:Alertes++
}

Write-Host ""
Write-Host "=== VERIFICATION DE L'ENVIRONNEMENT ===" -ForegroundColor Cyan
Write-Host ""

# 1. PowerShell
Write-Host "1. PowerShell et machine"
$v = $PSVersionTable.PSVersion
if ($v.Major -ge 5) { Ok ("PowerShell " + $v.ToString()) } else { Ko ("PowerShell trop ancien : " + $v.ToString()) "Utiliser Windows PowerShell 5.1 ou plus" }
$coeurs = [int]$env:NUMBER_OF_PROCESSORS
if ($coeurs -ge 4) { Ok ("$coeurs coeurs logiques") }
else { Warn "$coeurs coeurs logiques seulement" "Les durees simulees occupent le processeur : les mesures de surcharge seront plus lentes. Fermer les autres programmes." }

# 2. Programmes C du systeme
Write-Host ""
Write-Host "2. Programmes du systeme (dossier system\)"
foreach ($n in @("node_a_vols", "node_c_sched", "node_d_passagers")) {
    $p = Join-Path $Sys ($n + ".exe")
    if (Test-Path $p) { Ok ($n + ".exe") } else { Ko ($n + ".exe introuvable") "Dans le terminal MSYS2 UCRT64 : bash build_all.sh" }
}
if (Test-Path (Join-Path $Sys "node_b_ia.py")) { Ok "node_b_ia.py" } else { Ko "node_b_ia.py introuvable" "Verifier la copie du dossier system\" }

# 3. Programmes d'etude
Write-Host ""
Write-Host "3. Programmes des milestones 4 a 6 (dossier sched\)"
foreach ($n in @("m4_sans_sync", "m4_avec_sync", "m4_bus_sem", "m5_sched", "m6_ai_sched")) {
    $p = Join-Path $Sched ($n + ".exe")
    if (Test-Path $p) { Ok ($n + ".exe") } else { Warn ($n + ".exe introuvable") "bash build_all.sh (necessaire seulement pour les options 5 a 7 du menu)" }
}

# 4. Python
Write-Host ""
Write-Host "4. Python et modele IA"
$pyOk = $false
try {
    $pv = & python --version 2>&1
    if ($LASTEXITCODE -eq 0 -and "$pv" -match "Python 3") { Ok ("" + $pv); $pyOk = $true }
    else { Ko "python introuvable ou incorrect ($pv)" "Installer Python 3 et cocher 'Add to PATH' (ou desactiver l'alias du Microsoft Store)" }
} catch { Ko "python introuvable" "Installer Python 3 et cocher 'Add to PATH'" }

if ($pyOk) {
    $res = & python -c "import numpy, joblib, sklearn; print(sklearn.__version__)" 2>&1
    if ($LASTEXITCODE -eq 0) { Ok ("numpy, joblib, scikit-learn " + ("" + $res).Trim()) }
    else { Ko "modules Python manquants (numpy / joblib / scikit-learn)" "pip install numpy joblib scikit-learn" }
}

$model = $null
foreach ($d in @($Sys, $Ai)) {
    $c = Join-Path $d "modele_correspondance.joblib"
    if (Test-Path $c) { $model = $c; break }
}
if ($model) {
    Ok ("modele : " + $model)
    if ($pyOk) {
        $tmp = Join-Path $env:TEMP "chk_modele_stro.py"
        $lignes = @(
            "import sys, warnings",
            "warnings.filterwarnings('ignore')",
            "import joblib, numpy as np",
            "m = joblib.load(sys.argv[1])",
            "print(round(float(m.predict_proba(np.array([[20, 35, 39, 16, 4]]))[0][1]), 4))"
        )
        Set-Content -Path $tmp -Value $lignes -Encoding ASCII
        $r = & python $tmp $model 2>&1
        $txt = ("" + ($r | Select-Object -Last 1)).Trim()
        if ($LASTEXITCODE -eq 0 -and $txt -match "^0\.8[6-7]") { Ok ("prediction TU701 = " + $txt + " (attendu environ 0.87) : le modele se charge et predit") }
        else { Ko ("le modele ne repond pas comme prevu : " + $txt) "Memes versions de scikit-learn pour l'entrainement et l'execution, ou relancer ai\train_model.py" }
        Remove-Item $tmp -ErrorAction SilentlyContinue
    }
} else {
    Ko "modele_correspondance.joblib introuvable" "Le copier dans system\ (et ai\), ou lancer : cd ai ; python train_model.py"
}

# 5. Ports
Write-Host ""
Write-Host "5. Ports reseau locaux (5002 = noeud B, 5003 = noeud C)"
try {
    $occ = Get-NetTCPConnection -LocalPort 5002, 5003 -State Listen -ErrorAction SilentlyContinue
    if ($occ) { Warn "Un programme ecoute deja sur 5002 ou 5003" "Fermer les anciens terminaux, ou lancer demo_finale.ps1 (il arrete les anciens noeuds)" }
    else { Ok "ports 5002 et 5003 libres" }
} catch { Warn "verification des ports impossible" "Sans importance" }

# 6. Bilan
Write-Host ""
if ($script:Problemes -eq 0) {
    Write-Host "=== TOUT EST PRET ($($script:Alertes) alerte(s)) ===" -ForegroundColor Green
} else {
    Write-Host "=== $($script:Problemes) PROBLEME(S) A CORRIGER AVANT LA DEMONSTRATION ===" -ForegroundColor Red
}
Write-Host ""
