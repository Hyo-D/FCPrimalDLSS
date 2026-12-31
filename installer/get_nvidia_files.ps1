# Downloads NVIDIA's files for the Far Cry Primal DLAA / DLSS mod, because the mod may not include them itself.
# This is plain text on purpose: please read it before you run it. In short, it
#   1. asks you first, and stops if you say no
#   2. downloads only from NVIDIA's own pages on github.com (the two addresses below)
#   3. checks that every file is exactly the expected one (SHA-256) and is signed by NVIDIA
#   4. copies them into the game's folder "bin". It never replaces a file that is already there.
# It needs no administrator rights, changes no Windows settings, and sends nothing about you or your PC.
# More about this, and how to do the same by hand: https://github.com/Hyo-D/FCPrimalDLSS/blob/main/SECURITY.md

$ErrorActionPreference = 'Stop'

# ---- What is downloaded ----

$DlssAddress = 'https://github.com/NVIDIA/DLSS/raw/v310.9.16/lib/Windows_x86_64/rel/nvngx_dlss.dll'
$DlssHash = 'd00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e'

# NVIDIA offers these six only inside a ZIP of 263 MB. First and Last say where each one lies in it, so that only
# those parts have to be downloaded. If anything were different there, the check of the hash would fail.
$StreamlineAddress = 'https://github.com/NVIDIA-RTX/Streamline/releases/download/v2.14.16/streamline-sdk-v2.14.16.zip'
$StreamlineFiles = @(
    @{ Name = 'sl.interposer.dll'; First = 60146399; Last = 60430919; Hash = 'b1d7395aebd7b9722841d64dcf7433680020b6a8e421f851c16d5ba0c2182edf' }
    @{ Name = 'sl.common.dll'; First = 58724780; Last = 59115390; Hash = '38eea3b4209afc455636ea372b5933d65fcc13becec6c84d101dcfc4d8648f75' }
    @{ Name = 'sl.dlss_g.dll'; First = 59659917; Last = 59951331; Hash = '3ed9538df724993bea8a050195a6a78b9c8c8a566d5b05ade477aab3c390e90f' }
    @{ Name = 'sl.reflex.dll'; First = 61287639; Last = 61468624; Hash = '443577e869352436ff7ec8f4d9c90418d3e95368436ce219261e0f4f07a38122' }
    @{ Name = 'sl.pcl.dll'; First = 61120315; Last = 61287587; Hash = '5698c38e722318681f215c9fe68e45b9bedd51378acc699d8eee26e961e57770' }
    @{ Name = 'nvngx_dlssg.dll'; First = 54977042; Last = 58717055; Hash = '8d59d49b36410dd6b62fef2503a5871d347415bd85d943fa0848563a95dd50c7' }
)

# ---- Texts ----

$Spanish = (Get-UICulture).TwoLetterISOLanguageName -eq 'es'
function Tr($English, $InSpanish) { if ($Spanish) { $InSpanish } else { $English } }
function Say($English, $InSpanish, $Color = 'Gray') { Write-Host (Tr $English $InSpanish) -ForegroundColor $Color }
function Ask($English, $InSpanish)
{
    $answer = Read-Host (Tr "$English [Y/N]" "$InSpanish [S/N]")
    return "$answer".Trim() -match '^(y|yes|s|si|sí)$'
}

# ---- Downloading and checking ----

function Test-Hash($File, $Hash) { return (Get-FileHash -LiteralPath $File -Algorithm SHA256).Hash -eq $Hash }

function Get-Download($Address, $Target, $Range)
{
    $options = @('--fail', '--location', '--proto', '=https', '--proto-redir', '=https', '--retry', '2', '--progress-bar', '--output', $Target)
    if ($Range) { $options += @('--range', $Range) }
    & "$env:SystemRoot\System32\curl.exe" @options $Address
    if ($LASTEXITCODE -ne 0) { throw (Tr "the download failed (curl $LASTEXITCODE): $Address" "la descarga falló (curl $LASTEXITCODE): $Address") }
}

function Expand-Part($Packed, $Target, $Name)
{
    $from = [IO.File]::OpenRead($Packed)
    $to = [IO.File]::Create($Target)
    try { (New-Object IO.Compression.DeflateStream($from, [IO.Compression.CompressionMode]::Decompress)).CopyTo($to) }
    catch { throw (Tr "$Name did not arrive as expected, not used" "$Name no llegó como se esperaba, no se usa") }
    finally { $to.Dispose(); $from.Dispose() }
}

function Install-Checked($File, $Hash, $Target)
{
    $name = Split-Path $Target -Leaf
    if (-not (Test-Hash $File $Hash)) { throw (Tr "$name is not the expected file (SHA-256), not used" "$name no es el archivo esperado (SHA-256), no se usa") }
    $signature = Get-AuthenticodeSignature -LiteralPath $File
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch 'O=NVIDIA Corporation(,|$)') { throw (Tr "$name is not signed by NVIDIA, not used" "$name no está firmado por NVIDIA, no se usa") }
    Move-Item -LiteralPath $File -Destination $Target
    Say "  $name - checked and copied" "  $name - comprobado y copiado" Green
}

# Is this file still needed? One that is already there is never touched.
function Test-Needed($Target, $Hash)
{
    if (-not (Test-Path -LiteralPath $Target)) { return $true }
    $name = Split-Path $Target -Leaf
    if (Test-Hash $Target $Hash) { Say "  $name - already there" "  $name - ya estaba" }
    else { Say "  $name - another version is already there and stays. To get the tested one, move it away and run this again." "  $name - ya hay otra versión y se queda. Para usar la probada, quítala de ahí y vuelve a ejecutar esto." Yellow }
    return $false
}

# ---- Start ----

$bin = Split-Path $PSScriptRoot -Parent   # this file lies in bin\primal_dlaa
$framegen = Join-Path $PSScriptRoot 'framegen'
$work = $null
try
{
    Write-Host ''
    Say "NVIDIA files for the Far Cry Primal DLAA / DLSS mod" "Archivos de NVIDIA para el mod DLAA / DLSS de Far Cry Primal" White
    Write-Host ''
    if (-not (Test-Path -LiteralPath (Join-Path $bin 'FCPrimal.exe')))
    {
        Say "FCPrimal.exe is not here: $bin`nExtract the whole ZIP into the game's folder `"bin`" and start this again from there." "FCPrimal.exe no está aquí: $bin`nExtrae todo el ZIP en la carpeta `"bin`" del juego y ejecuta esto desde ahí." Red
        exit 1
    }
    if (Get-Process -Name FCPrimal -ErrorAction SilentlyContinue)
    {
        Say "Please close the game first." "Cierra primero el juego." Red
        exit 1
    }

    try { $probe = Join-Path $bin 'primal_dlaa\write_test.tmp'; [IO.File]::WriteAllText($probe, ''); Remove-Item -LiteralPath $probe }
    catch { throw (Tr "Windows does not allow writing to $bin" "Windows no deja escribir en $bin") }

    Say "This downloads files from NVIDIA's pages on github.com, checks them, and copies them into:`n  $bin" "Esto baja archivos de las páginas de NVIDIA en github.com, los comprueba y los copia en:`n  $bin"
    Say "They are NVIDIA's software, under NVIDIA's terms:" "Son software de NVIDIA, con sus condiciones:"
    Write-Host "  https://github.com/NVIDIA/DLSS/blob/v310.9.16/LICENSE.txt"
    Write-Host "  https://github.com/NVIDIA-RTX/Streamline/tree/v2.14.16"
    Write-Host ''
    if (-not (Ask "Download DLSS and frame generation (62 MB) and accept NVIDIA's terms?" "¿Bajar DLSS y frame generation (62 MB) y aceptar las condiciones de NVIDIA?")) { Say "Nothing was changed." "No se ha cambiado nada."; exit 0 }
    Write-Host ''

    $work = Join-Path ([IO.Path]::GetTempPath()) ('primal_dlaa_' + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    $part = Join-Path $work 'part'
    $file = Join-Path $work 'file.dll'

    $target = Join-Path $bin 'nvngx_dlss.dll'
    if (Test-Needed $target $DlssHash)
    {
        Get-Download $DlssAddress $file
        Install-Checked $file $DlssHash $target
    }
    New-Item -ItemType Directory -Path $framegen -Force | Out-Null
    foreach ($one in $StreamlineFiles)
    {
        $target = Join-Path $framegen $one.Name
        if (-not (Test-Needed $target $one.Hash)) { continue }
        Get-Download $StreamlineAddress $part "$($one.First)-$($one.Last)"
        Expand-Part $part $file $one.Name
        Install-Checked $file $one.Hash $target
    }
    Write-Host ''
    Say "Done. In the game, set Anti-Aliasing to SMAA. Insert opens the mod's menu." "Listo. En el juego, pon Anti-Aliasing en SMAA. Insert abre el menú del mod." Green
}
catch
{
    Write-Host ''
    Say "It did not work: $($_.Exception.Message)" "No ha funcionado: $($_.Exception.Message)" Red
    Say "You can run this again, or copy the files by hand: README_EN.txt says how." "Puedes ejecutarlo otra vez o copiar los archivos a mano: LEEME_ES.txt explica cómo."
    exit 1
}
finally
{
    if ($work -and (Test-Path -LiteralPath $work)) { Remove-Item -LiteralPath $work -Recurse -Force }
}
