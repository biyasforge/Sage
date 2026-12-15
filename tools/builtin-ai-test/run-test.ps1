# Sage Built-in AI tool-call test. Starts llama-server like Sage does and sends each request body N times.
param(
  [Parameter(Mandatory=$true)][string]$BuiltinDir,   # folder with llama-server.exe and the .gguf
  [string]$BodiesDir = "",
  [string]$OutDir = "",
  [int]$Runs = 3,
  [string]$Ngl = "auto"
)
$ErrorActionPreference = "Stop"
# Windows PowerShell 5.1 leaves $PSScriptRoot empty inside param() defaults.
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not $BodiesDir) { $BodiesDir = Join-Path $here "cases" }
if (-not $OutDir) { $OutDir = Join-Path $here "results" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$exe = Join-Path $BuiltinDir "llama-server.exe"
$model = Get-ChildItem $BuiltinDir -Filter *.gguf | Where-Object { $_.Name -notmatch "mmproj" } | Sort-Object Length -Descending | Select-Object -First 1
$ErrorActionPreference = "Continue"   # --version prints to stderr
& $exe --version 2>&1 | Out-File "$OutDir\llama-version.txt"
$ErrorActionPreference = "Stop"
$port = 8799
$sargs = @("-m", "`"$($model.FullName)`"", "--host", "127.0.0.1", "--port", "$port", "-c", "16384", "--jinja", "-ngl", $Ngl)
$p = Start-Process -FilePath $exe -ArgumentList $sargs -PassThru -WindowStyle Hidden -RedirectStandardError "$OutDir\server-stderr.txt" -RedirectStandardOutput "$OutDir\server-stdout.txt"
try {
  $ok = $false
  for ($i = 0; $i -lt 180; $i++) {
    Start-Sleep -Seconds 1
    try { if ((Invoke-WebRequest "http://127.0.0.1:$port/health" -UseBasicParsing -TimeoutSec 3).StatusCode -eq 200) { $ok = $true; break } } catch {}
  }
  if (-not $ok) { throw "llama-server did not become ready" }
  $summary = @()
  foreach ($f in Get-ChildItem $BodiesDir -Filter *.json | Sort-Object Name) {
    $body = [IO.File]::ReadAllText($f.FullName, [Text.Encoding]::UTF8)
    for ($r = 1; $r -le $Runs; $r++) {
      $t0 = Get-Date
      $resp = Invoke-WebRequest "http://127.0.0.1:$port/v1/chat/completions" -Method Post -ContentType "application/json; charset=utf-8" -Body ([Text.Encoding]::UTF8.GetBytes($body)) -UseBasicParsing -TimeoutSec 900
      $raw = [Text.Encoding]::UTF8.GetString($resp.RawContentStream.ToArray())
      [IO.File]::WriteAllText("$OutDir\$($f.BaseName)-run$r.json", $raw, [Text.Encoding]::UTF8)
      $j = $raw | ConvertFrom-Json
      $m = $j.choices[0].message
      $calls = @($m.tool_calls | ForEach-Object { "$($_.function.name) $($_.function.arguments)" }) -join " | "
      $text = "$($m.content)"; if ($text.Length -gt 160) { $text = $text.Substring(0,160) }
      $summary += [pscustomobject]@{ case = $f.BaseName; run = $r; secs = [int]((Get-Date) - $t0).TotalSeconds; tool_calls = $calls; text = $text -replace "`r?`n", " " }
      Write-Host "$($f.BaseName) run $r : $calls"
    }
  }
  $summary | ConvertTo-Json -Depth 4 | Out-File "$OutDir\summary.json" -Encoding utf8
} finally {
  Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
}
