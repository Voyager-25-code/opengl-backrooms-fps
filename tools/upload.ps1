param(
  [string]$Token,
  [string]$Repo = 'Voyager-25-code/opengl-backrooms-fps',
  [string]$Branch = 'main'
)

# 用 GitHub Contents API 上传/更新文件（无需 git 客户端）
$env:Path = 'C:\Windows\System32;C:\Windows;' + $env:Path
$Headers = @{
  Authorization           = "Bearer $Token"
  'User-Agent'            = 'ps-uploader'
  Accept                  = 'application/vnd.github+json'
  'X-GitHub-Api-Version'  = '2022-11-28'
}

function Get-Sha([string]$Path) {
  try {
    $r = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/contents/$Path" -Headers $Headers -TimeoutSec 30
    return $r.sha
  } catch { return $null }
}

function Put-File([string]$Local, [string]$Remote, [string]$Message) {
  if (-not (Test-Path -LiteralPath $Local)) { return "SKIP(no file) $Remote" }
  $name = Split-Path -Leaf $Local
  $bytes = [System.IO.File]::ReadAllBytes($Local)
  $b64 = [Convert]::ToBase64String($bytes)
  $sha = Get-Sha $Remote
  $body = @{ message = $Message; content = $b64; branch = $Branch }
  if ($sha) { $body.sha = $sha }
  $json = $body | ConvertTo-Json -Compress
  try {
    $r = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/contents/$Remote" -Method Put -Headers $Headers -Body $json -ContentType 'application/json' -TimeoutSec 60
    return "OK $Remote  ($($bytes.Length) bytes)"
  } catch {
    return "FAIL $Remote : $($_.Exception.Message)"
  }
}
