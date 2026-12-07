<#
.SYNOPSIS
使用 CubeMX CLI 重新生成 Core，并检查 USER CODE 是否保留。
.DESCRIPTION
先在 build/cubemx 下备份并生成，校验成功后才复制回 Core。
只调用 generate code，不更新固定的 Drivers、Startup、Linker 或 EIDE 配置。
.PARAMETER CubeMxDirectory
包含 STM32CubeMX.exe 和 jre/bin/java.exe 的 CubeMX 安装目录。
.PARAMETER ProjectDirectory
包含 f407_bringup.ioc 的工程根目录，默认是本脚本的上级目录。
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$CubeMxDirectory,
    [string]$ProjectDirectory = (Split-Path $PSScriptRoot -Parent)
)

$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path -LiteralPath $ProjectDirectory).Path
$cubeRoot = (Resolve-Path -LiteralPath $CubeMxDirectory).Path
$java = Join-Path $cubeRoot 'jre/bin/java.exe'
$cube = Join-Path $cubeRoot 'STM32CubeMX.exe'
$ioc = Join-Path $projectRoot 'f407_bringup.ioc'
foreach ($required in @($java, $cube, $ioc)) {
    if (-not (Test-Path -LiteralPath $required -PathType Leaf)) {
        throw "缺少文件：$required"
    }
}
if ((Get-Content -LiteralPath $ioc -Raw) -notmatch '(?m)^ProjectManager.KeepUserCode=true\s*$') {
    throw '请先在 CubeMX 中启用 Keep User Code。'
}

# 唯一目录保留原文件和生成日志；失败时正式工程不受影响。
$runName = (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0, 8)
$runRoot = Join-Path $projectRoot "build/cubemx/$runName"
$before = Join-Path $runRoot 'before'
$stage = Join-Path $runRoot 'generated'
New-Item -ItemType Directory -Path $before, $stage -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $projectRoot 'Core') -Destination $before -Recurse
Copy-Item -LiteralPath (Join-Path $projectRoot 'Core') -Destination $stage -Recurse
Copy-Item -LiteralPath $ioc -Destination $before
$coreOut = Join-Path $stage 'Core'
$scriptFile = Join-Path $runRoot 'generate.txt'
$logFile = Join-Path $runRoot 'cubemx.log'
$commands = @(
    ('config load "{0}"' -f $ioc.Replace('\', '/')),
    ('generate code "{0}"' -f $coreOut.Replace('\', '/')),
    'exit'
)
[IO.File]::WriteAllLines($scriptFile, $commands, [Text.UTF8Encoding]::new($false))

Write-Host "CubeMX 正在临时目录生成；日志：$logFile"
Push-Location $cubeRoot
try {
    # 固定源文件编码，避免 Windows 默认字符集损坏 USER CODE 中的中文注释。
    & $java '-Dfile.encoding=UTF-8' -jar $cube -q $scriptFile *> $logFile
    $cubeExitCode = $LASTEXITCODE
} finally {
    Pop-Location
}
$log = Get-Content -LiteralPath $logFile -Raw
if ($cubeExitCode -ne 0 -or $log -notmatch 'Code succes+fully generated under') {
    throw "CubeMX 未确认生成成功；原 Core 未修改。请检查 $logFile"
}

# 避免模板变化吞掉自定义代码。仅忽略换行风格和块首尾空白。
$pattern = '/\* USER CODE BEGIN (?<name>[^\r\n]+?) \*/(?<body>.*?)/\* USER CODE END \k<name> \*/'
$regex = [regex]::new($pattern, [Text.RegularExpressions.RegexOptions]::Singleline)
$beforeCore = Join-Path $before 'Core'
foreach ($oldFile in Get-ChildItem -LiteralPath $beforeCore -Recurse -File) {
    $relative = $oldFile.FullName.Substring($beforeCore.Length + 1)
    $newFile = Join-Path $coreOut $relative
    if (-not (Test-Path -LiteralPath $newFile -PathType Leaf)) {
        throw "生成结果缺少 $relative；原 Core 未修改。"
    }
    $oldText = [IO.File]::ReadAllText($oldFile.FullName)
    $newText = [IO.File]::ReadAllText($newFile)
    $oldBlocks = $regex.Matches($oldText)
    if ($oldBlocks.Count -eq 0) {
        if ((Get-FileHash -LiteralPath $oldFile.FullName).Hash -ne (Get-FileHash -LiteralPath $newFile).Hash) {
            throw "不含 USER CODE 的文件被改动：$relative；请单独审查。"
        }
        continue
    }
    $newBlocks = @{}
    foreach ($block in $regex.Matches($newText)) {
        $newBlocks[$block.Groups['name'].Value] = $block.Groups['body'].Value.Replace("`r`n", "`n").Trim()
    }
    foreach ($block in $oldBlocks) {
        $name = $block.Groups['name'].Value
        $body = $block.Groups['body'].Value.Replace("`r`n", "`n").Trim()
        if ($body.Length -gt 0 -and (-not $newBlocks.ContainsKey($name) -or $newBlocks[$name] -cne $body)) {
            throw "USER CODE 未保留：$relative / $name；原 Core 未修改。"
        }
    }
}
foreach ($required in @('Src/main.c', 'Src/gpio.c', 'Src/stm32f4xx_it.c', 'Src/stm32f4xx_hal_msp.c', 'Inc/main.h', 'Inc/stm32f4xx_hal_conf.h')) {
    if (-not (Test-Path -LiteralPath (Join-Path $coreOut $required))) {
        throw "生成结果缺少 $required；原 Core 未修改。"
    }
}
# 到这里才写回正式工程。App/BSP 和第三方库不在复制范围内。
foreach ($folder in @('Inc', 'Src')) {
    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $coreOut $folder) -File) {
        if ($file.Extension -in @('.c', '.h', '.s')) {
            Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $projectRoot "Core/$folder/$($file.Name)")
        }
    }
}
Write-Host "Core 已更新，USER CODE 检查通过。备份：$before"
Write-Host '请在 EIDE 中重载并完整重编译；新增外设时另行补齐同版本 HAL 模块。'
