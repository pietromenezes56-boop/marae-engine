<#
.SYNOPSIS
    Monta o pacote portatil Windows da Marae Engine.

.DESCRIPTION
    A engine resolve Editor/, Editor/Thumbnails/Icons, Engine/Localization/langs e
    ScriptRuntime/ a partir do diretorio de trabalho (nao do diretorio do .exe).
    Por isso o ZIP portatil precisa reunir, ao lado do executavel, o runtime C# e
    as pastas de recursos que a engine procura em tempo de execucao. Quando algum
    deles falta, a engine roda sem logo/icones e sem localizacao; quando o
    ScriptRuntime vem com um deps.json incompleto, abrir um projeto com scripts
    derruba o processo.

    Este script reune todos esses arquivos, valida os essenciais e gera
    MaraeEngine-Windows-x64-Portable.zip de forma reproduzivel.

.PARAMETER ExePath
    Caminho do MaraeEngine.exe. Se omitido, usa a build mais recente encontrada
    em build/windows-vs/bin/Release, x64/Release ou qualquer bin/ de build/.

.PARAMETER OutputDir
    Pasta onde o ZIP sera gerado. Padrao: dist/ na raiz do repositorio.

.PARAMETER NoBuild
    Nao executa `dotnet build` do runtime C#; reutiliza o ScriptRuntime ja gerado.

.PARAMETER KeepStaging
    Nao apaga a pasta temporaria de montagem ao final (util para inspecao).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/package-windows.ps1

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File scripts/package-windows.ps1 -ExePath "build\windows-vs\bin\Release\MaraeEngine.exe"
#>
[CmdletBinding()]
param(
    [string]$ExePath,
    [string]$OutputDir,
    [switch]$NoBuild,
    [switch]$KeepStaging
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not (Test-Path (Join-Path $repoRoot 'CMakeLists.txt'))) {
    throw "Nao encontrei a raiz do repositorio a partir de '$PSScriptRoot'."
}
if (-not $OutputDir) { $OutputDir = Join-Path $repoRoot 'dist' }

function Write-Step([string]$Message) { Write-Host "==> $Message" -ForegroundColor Cyan }

function Copy-Tree([string]$Source, [string]$Destination) {
    if (-not (Test-Path $Source)) { throw "Pasta obrigatoria ausente: $Source" }
    New-Item -ItemType Directory -Force -Path $Destination | Out-Null
    Copy-Item -Path (Join-Path $Source '*') -Destination $Destination -Recurse -Force
}

function Copy-FirstExisting([string[]]$Names, [string]$Destination) {
    foreach ($name in $Names) {
        $src = Join-Path $repoRoot $name
        if (Test-Path $src) {
            Copy-Item $src (Join-Path $Destination (Split-Path $src -Leaf)) -Force
            return
        }
    }
    throw "Nenhum dos arquivos obrigatorios existe na raiz: $($Names -join ', ')"
}

# ---------------------------------------------------------------------------
# 1. Executavel
# ---------------------------------------------------------------------------
if (-not $ExePath) {
    $candidates = @(
        (Join-Path $repoRoot 'build\windows-vs\bin\Release\MaraeEngine.exe'),
        (Join-Path $repoRoot 'x64\Release\MaraeEngine.exe'),
        (Join-Path $repoRoot 'build\windows-vs\bin\MaraeEngine.exe')
    ) | Where-Object { Test-Path $_ } | ForEach-Object { Get-Item $_ }

    $buildRoot = Join-Path $repoRoot 'build'
    if (Test-Path $buildRoot) {
        $candidates += Get-ChildItem -Path $buildRoot -Recurse -Filter 'MaraeEngine.exe' -ErrorAction SilentlyContinue
    }
    $ExePath = ($candidates | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
}
if (-not $ExePath -or -not (Test-Path $ExePath)) {
    throw "MaraeEngine.exe nao encontrado. Compile a engine (Release) ou informe -ExePath."
}
$ExePath = (Resolve-Path $ExePath).Path
$exeItem = Get-Item $ExePath
Write-Step ("Executavel: {0} ({1:N2} MB, {2:yyyy-MM-dd HH:mm})" -f `
    $exeItem.FullName, ($exeItem.Length / 1MB), $exeItem.LastWriteTime)

# ---------------------------------------------------------------------------
# 2. Runtime C# (ScriptRuntime)
# ---------------------------------------------------------------------------
$csproj = Join-Path $repoRoot 'MaraeEngine.Scripting\MaraeEngine.Scripting.csproj'
if (-not (Test-Path $csproj)) { throw "Nao encontrei $csproj" }

if (-not $NoBuild) {
    Write-Step 'Compilando o runtime C# (dotnet build -c Release)'
    & dotnet build $csproj -c Release --nologo
    if ($LASTEXITCODE -ne 0) { throw "dotnet build falhou (codigo $LASTEXITCODE)." }
}

[xml]$projXml = Get-Content -Raw $csproj
$outputRel = @($projXml.Project.PropertyGroup.OutputPath | Where-Object { $_ })[0]
if (-not $outputRel) { $outputRel = '..\..\ScriptRuntime\' }
$runtimeDir = [System.IO.Path]::GetFullPath((Join-Path (Split-Path -Parent $csproj) $outputRel))

foreach ($required in 'MaraeEngine.Scripting.dll', 'MaraeEngine.Scripting.runtimeconfig.json', 'MaraeEngine.Scripting.deps.json') {
    if (-not (Test-Path (Join-Path $runtimeDir $required))) {
        throw "ScriptRuntime incompleto em '$runtimeDir' (falta $required)."
    }
}
$depsJson = Get-Content -Raw (Join-Path $runtimeDir 'MaraeEngine.Scripting.deps.json')
if ($depsJson -notmatch 'Microsoft\.CodeAnalysis') {
    throw "O deps.json em '$runtimeDir' nao lista o Microsoft.CodeAnalysis. " +
          "Isso faz a engine fechar ao abrir projetos com scripts. Recompile o runtime."
}
Write-Step "Runtime C#: $runtimeDir"

# ---------------------------------------------------------------------------
# 3. Montagem do pacote
# ---------------------------------------------------------------------------
$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("marae-pkg-" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Force -Path $stage | Out-Null

try {
    Write-Step "Montando em $stage"

    Copy-Item $ExePath (Join-Path $stage 'MaraeEngine.exe') -Force

    $nethost = Join-Path $repoRoot 'nethost.dll'
    if (-not (Test-Path $nethost)) { throw "nethost.dll nao encontrado na raiz do repositorio." }
    Copy-Item $nethost (Join-Path $stage 'nethost.dll') -Force

    # ScriptRuntime: copia o runtime gerado, sem PDBs, assemblies de user scripts
    # compilados em testes, backups e artefatos do api-build.
    $runtimeStage = Join-Path $stage 'ScriptRuntime'
    New-Item -ItemType Directory -Force -Path $runtimeStage | Out-Null
    Get-ChildItem -Path $runtimeDir -Recurse -File | Where-Object {
        $_.Name -notlike '*.pdb' -and
        $_.Name -notlike 'MaraeEngine.UserScripts.*' -and
        $_.Name -notlike '*.pre_api_backup*' -and
        $_.FullName -notlike '*\api-build\*' -and
        $_.Name -ne 'csc.log'
    } | ForEach-Object {
        $rel = $_.FullName.Substring($runtimeDir.Length).TrimStart('\')
        $dest = Join-Path $runtimeStage $rel
        New-Item -ItemType Directory -Force -Path (Split-Path $dest -Parent) | Out-Null
        Copy-Item $_.FullName $dest -Force
    }

    # Recursos que a engine resolve pelo diretorio de trabalho.
    Copy-Tree (Join-Path $repoRoot 'Editor\Branding')             (Join-Path $stage 'Editor\Branding')
    Copy-Tree (Join-Path $repoRoot 'Editor\Thumbnails\Icons')     (Join-Path $stage 'Editor\Thumbnails\Icons')
    Copy-Tree (Join-Path $repoRoot 'Engine\Localization\langs')   (Join-Path $stage 'Engine\Localization\langs')

    # Avisos/licencas.
    Copy-FirstExisting @('LICENSE') $stage | Out-Null
    Copy-FirstExisting @('README.md') $stage | Out-Null
    Copy-FirstExisting @('THIRD_PARTY_NOTICES.md') $stage | Out-Null
    Copy-FirstExisting @('OPEN_SOURCE_NOTICE.md') $stage | Out-Null
    Copy-FirstExisting @('TERMS_OF_USE_v1.5.md', 'TERMS_OF_USE.md') $stage | Out-Null

    Copy-Tree (Join-Path $repoRoot 'ThirdParty\dotnet-host')              (Join-Path $stage 'ThirdParty\dotnet-host')
    if (Test-Path (Join-Path $repoRoot 'ThirdParty\microsoft-codeanalysis')) {
        Copy-Tree (Join-Path $repoRoot 'ThirdParty\microsoft-codeanalysis') (Join-Path $stage 'ThirdParty\microsoft-codeanalysis')
    }

    # -----------------------------------------------------------------------
    # 4. ZIP
    # -----------------------------------------------------------------------
    New-Item -ItemType Directory -Force -Path $OutputDir | Out-Null
    $zipPath = Join-Path $OutputDir 'MaraeEngine-Windows-x64-Portable.zip'
    if (Test-Path $zipPath) { Remove-Item $zipPath -Force }

    Write-Step "Gerando $zipPath"
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zipPath -Force

    # -----------------------------------------------------------------------
    # 5. Resumo
    # -----------------------------------------------------------------------
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        $entries = $zip.Entries | ForEach-Object { $_.FullName.Replace('\', '/') }
        $size = (Get-Item $zipPath).Length
        Write-Step ("Pacote pronto: {0} arquivos, {1:N2} MB" -f $entries.Count, ($size / 1MB))
        Write-Host "  raiz (exe, nethost, licencas): $(($entries | Where-Object { $_ -notmatch '/' }).Count) arquivos"
        Write-Host "  Editor/Branding:               $(($entries | Where-Object { $_ -like 'Editor/Branding/*' }).Count) arquivos"
        Write-Host "  Editor/Thumbnails/Icons:       $(($entries | Where-Object { $_ -like 'Editor/Thumbnails/Icons/*' }).Count) arquivos"
        Write-Host "  Engine/Localization/langs:     $(($entries | Where-Object { $_ -like 'Engine/Localization/langs/*' }).Count) arquivos"
        Write-Host "  ScriptRuntime:                 $(($entries | Where-Object { $_ -like 'ScriptRuntime/*' }).Count) arquivos"
    } finally {
        $zip.Dispose()
    }
    Write-Host $zipPath
} finally {
    if (-not $KeepStaging) { Remove-Item -Recurse -Force $stage -ErrorAction SilentlyContinue }
}
