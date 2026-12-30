# Runs the test programs that a solution has built, side by side. The exit code is the number of failed ones.
#   powershell -ExecutionPolicy Bypass -File scripts\run_tests.ps1 -Folder out\vs2022\Release
param([Parameter(Mandatory = $true)][string]$Folder, [int]$Seconds = 300)
$logs = Join-Path $Folder 'test-logs'
New-Item -ItemType Directory -Force $logs | Out-Null
$running = @(foreach ($test in Get-ChildItem (Join-Path $Folder 'test_*.exe')) {
    # Not Start-Process: it loses the exit code of programs that end at once
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = "$env:SystemRoot\System32\cmd.exe"
    $info.Arguments = "/c `"`"$($test.FullName)`" > `"$((Resolve-Path $logs).Path)\$($test.BaseName).txt`" 2>&1`""
    $info.UseShellExecute = $false
    [pscustomobject]@{ Name = $test.BaseName; Process = [System.Diagnostics.Process]::Start($info); Log = Join-Path $logs "$($test.BaseName).txt" }
})
if (-not $running) { Write-Host "There are no tests in $Folder"; exit 1 }
$failed = 0
$end = (Get-Date).AddSeconds($Seconds)
foreach ($r in $running) {
    $left = [Math]::Max(1, ($end - (Get-Date)).TotalMilliseconds)
    if (-not $r.Process.WaitForExit($left)) {
        & taskkill /t /f /pid $r.Process.Id | Out-Null # only this test and its cmd
        Write-Host "$($r.Name): stopped after $Seconds s"
        ++$failed
    } elseif ($r.Process.ExitCode -ne 0) {
        Write-Host "$($r.Name): FAILED, exit code $($r.Process.ExitCode)"
        Get-Content $r.Log | Where-Object { $_ -match '^FAILED' } | Select-Object -First 10
        ++$failed
    }
    $groups = @(Get-Content $r.Log | Where-Object { $_ -match '^ok ' }).Count
    Write-Host "$($r.Name): $groups groups ok"
}
Write-Host "$($running.Count - $failed) of $($running.Count) test programs passed"
exit $failed
