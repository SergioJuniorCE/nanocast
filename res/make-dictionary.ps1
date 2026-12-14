# Regenerates build\dictionary.bin from pinned WordNet 3.1 dictionary files.
# Sources are downloaded once to %TEMP% and extracted there; neither the archive nor the
# extracted files are committed. WordNet is (c) Princeton University under the WordNet
# license; see res\WORDNET-LICENSE.txt.
$ErrorActionPreference = 'Stop'

$WordNetVersion = '3.1'
$WordNetUrl = 'https://wordnetcode.princeton.edu/wn3.1.dict.tar.gz'
$WordNetSha256 = '3F7D8BE8EF6ECC7167D39B10D66954EC734280B5BDCD57F7D9EAFE429D11C22A'
$Cache = Join-Path $env:TEMP "tinycast-dictionary-cache-$WordNetVersion"
$Tar = Join-Path $Cache "wn$WordNetVersion.dict.tar.gz"
$Extract = Join-Path $Cache "wn$WordNetVersion"
$Dict = Join-Path $Extract 'dict'
$Out = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\build\dictionary.bin'))
New-Item -ItemType Directory -Force $Cache | Out-Null

if (-not (Test-Path $Tar)) {
    Write-Host "downloading $WordNetUrl"
    $wc = New-Object Net.WebClient
    $wc.DownloadFile($WordNetUrl, $Tar)
    $wc.Dispose()
}
$hash = (Get-FileHash $Tar -Algorithm SHA256).Hash
if ($hash -ne $WordNetSha256) { throw "WordNet archive hash mismatch: $hash" }
if (-not (Test-Path (Join-Path $Dict 'data.noun'))) {
    New-Item -ItemType Directory -Force $Extract | Out-Null
    & tar.exe -xzf $Tar -C $Extract
    if ($LASTEXITCODE -ne 0) { throw "tar failed to extract $Tar" }
}
foreach ($required in @('data.noun', 'data.verb', 'data.adj', 'data.adv', 'index.noun', 'index.verb',
                        'index.adj', 'index.adv', 'cntlist')) {
    if (-not (Test-Path (Join-Path $Dict $required))) { throw "missing $required in $Dict" }
}

$splitChars = [char[]]@(' ', "`t")
$adjMarker = [regex]'\((a|p|ip)\)$'
$exampleRe = [regex]'"([^"]*)"'

# Parse the four data.* files: each synset becomes one sense record, shared by all its lemmas.
# Synset offsets are only unique within a part of speech, so key them by "part:offset".
Write-Host 'reading WordNet data files...'
$synsets = New-Object 'System.Collections.Generic.Dictionary[string,object]' ([StringComparer]::Ordinal)
foreach ($part in @('noun', 'verb', 'adj', 'adv')) {
    foreach ($line in [IO.File]::ReadLines((Join-Path $Dict "data.$part"))) {
        if ($line.Length -lt 10 -or -not [char]::IsDigit($line[0])) { continue }
        $bar = $line.IndexOf(' | ')
        if ($bar -lt 0) { continue }
        $tokens = $line.Substring(0, $bar).Split($splitChars, [StringSplitOptions]::RemoveEmptyEntries)
        if ($tokens.Length -lt 4) { continue }
        $key = "${part}:$($tokens[0])"
        $ssType = $tokens[2]
        $wcnt = [Convert]::ToInt32($tokens[3], 16)  # WordNet writes w_cnt in hex
        $words = New-Object System.Collections.Generic.List[string]
        for ($i = 0; $i -lt $wcnt -and $words.Count -lt 4; $i++) {
            $w = $tokens[4 + 2 * $i]
            $w = $adjMarker.Replace($w, '')
            $words.Add($w.Replace('_', ' '))
        }
        $gloss = $line.Substring($bar + 3).Trim()
        $def = $gloss
        $examples = ''
        $q = $gloss.IndexOf('; "')
        if ($q -ge 0) {
            $def = $gloss.Substring(0, $q).Trim()
            $exMatches = $exampleRe.Matches($gloss.Substring($q + 2))
            $parts = New-Object System.Collections.Generic.List[string]
            for ($i = 0; $i -lt $exMatches.Count -and $i -lt 2; $i++) { $parts.Add($exMatches[$i].Groups[1].Value) }
            $examples = $parts -join "`n"
        }
        $pos = if ($ssType -eq 'n') { 0 } elseif ($ssType -eq 'v') { 1 } elseif ($ssType -eq 'r') { 3 } else { 2 }
        $synsets[$key] = [pscustomobject]@{
            Pos = [byte]$pos
            Syn = ($words -join "`n")
            Def = $def
            Ex = $examples
        }
    }
}
Write-Host "read $($synsets.Count) synsets"

# WordNet has no lemma frequency table besides the SemCor sense counts in cntlist. Keep every
# lemma seen there, plus every single-word lemma with more than one sense; rare single-sense
# words are left out so all lemmas do not fit in the ~8 MB budget.
$freq = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::Ordinal)
foreach ($line in [IO.File]::ReadLines((Join-Path $Dict 'cntlist'))) {
    $sp = $line.IndexOf(' ')
    if ($sp -le 0) { continue }
    $sp2 = $line.IndexOf(' ', $sp + 1)
    if ($sp2 -lt 0) { continue }
    $senseKey = $line.Substring($sp + 1, $sp2 - $sp - 1)
    $pct = $senseKey.IndexOf('%')
    if ($pct -gt 0) { $senseKey = $senseKey.Substring(0, $pct) }
    [void]$freq.Add($senseKey.Replace('_', ' ').ToLowerInvariant())
}

Write-Host 'reading WordNet index files...'
$byLower = New-Object 'System.Collections.Generic.SortedDictionary[string,object]' ([StringComparer]::Ordinal)
foreach ($part in @('noun', 'verb', 'adj', 'adv')) {
    foreach ($line in [IO.File]::ReadLines((Join-Path $Dict "index.$part"))) {
        if ($line.Length -eq 0 -or $line[0] -eq ' ') { continue }
        $tokens = $line.Trim().Split($splitChars, [StringSplitOptions]::RemoveEmptyEntries)
        if ($tokens.Length -lt 7) { continue }  # entries with no pointer symbols have 7 fields
        $synsetCnt = [int]$tokens[2]
        $pCnt = [int]$tokens[3]
        if ($tokens.Length -lt 4 + $pCnt + 2 + $synsetCnt) { continue }
        $lemma = $tokens[0].Replace('_', ' ')
        $folded = $lemma.ToLowerInvariant()
        $senseCnt = [int]$tokens[4 + $pCnt]
        $entry = $null
        if (-not $byLower.TryGetValue($folded, [ref]$entry)) {
            $entry = [pscustomobject]@{
                Key = $lemma
                Senses = 0
                Offsets = (New-Object System.Collections.Generic.List[string])
            }
            $byLower[$folded] = $entry
        }
        $entry.Senses += $senseCnt
        for ($i = $tokens.Length - $synsetCnt; $i -lt $tokens.Length; $i++) {
            $entry.Offsets.Add("${part}:$($tokens[$i])")
        }
    }
}

$kept = New-Object System.Collections.Generic.List[object]
foreach ($kv in $byLower.GetEnumerator()) {
    $e = $kv.Value
    if ($freq.Contains($kv.Key) -or ($e.Senses -ge 2 -and $e.Key.IndexOf(' ') -lt 0)) {
        $kept.Add([pscustomobject]@{ Key = $e.Key; Offsets = $e.Offsets })
    }
}
if ($kept.Count -lt 25000) { throw "suspiciously few lemmas: $($kept.Count)" }

# Assign one sense record to each distinct synset used by the kept lemmas.
$used = New-Object 'System.Collections.Generic.Dictionary[string,uint32]' ([StringComparer]::Ordinal)
$usedList = New-Object System.Collections.Generic.List[string]
foreach ($e in $kept) {
    foreach ($o in $e.Offsets) {
        if (-not $synsets.ContainsKey($o)) { throw "index points at missing synset $o" }
        if (-not $used.ContainsKey($o)) {
            $used[$o] = [uint32]$usedList.Count
            $usedList.Add($o)
        }
    }
}
Write-Host "$($kept.Count) lemmas, $($usedList.Count) sense records"

$headerSize = 32
$indexSize = 12
$senseSize = 16
$indexOff = [uint32]$headerSize
$senseOff = [uint32]($indexOff + $kept.Count * $indexSize)
$dataStart = [uint32]($senseOff + $usedList.Count * $senseSize)

$ms = New-Object IO.MemoryStream
$bw = New-Object IO.BinaryWriter($ms)
$bw.Write((New-Object byte[] $dataStart))

$utf8 = [Text.Encoding]::UTF8
$indexFields = New-Object 'System.Collections.Generic.List[object]'
foreach ($e in $kept) {
    $keyBytes = $utf8.GetBytes($e.Key)
    $keyOff = [uint32]$ms.Position
    $bw.Write($keyBytes)
    $sensesOff = [uint32]$ms.Position
    foreach ($o in $e.Offsets) {
        $bw.Write([uint32]$used[$o])
    }
    if ($keyBytes.Length -gt 65535 -or $e.Offsets.Count -gt 65535) { throw "entry too long: $($e.Key)" }
    $indexFields.Add(@($keyOff, $sensesOff, [uint16]$keyBytes.Length, [uint16]$e.Offsets.Count))
}

$senseFields = New-Object 'System.Collections.Generic.List[object]'
foreach ($o in $usedList) {
    $s = $synsets[$o]
    $defBytes = $utf8.GetBytes($s.Def)
    $exBytes = $utf8.GetBytes($s.Ex)
    $synBytes = $utf8.GetBytes($s.Syn)
    if ($defBytes.Length -gt 1023 -or $exBytes.Length -gt 1023 -or $synBytes.Length -gt 1023) {
        throw "sense field exceeds 10-bit length for $o"
    }
    $defOff = [uint32]$ms.Position
    $bw.Write($defBytes)
    $exOff = [uint32]$ms.Position
    $bw.Write($exBytes)
    $synOff = [uint32]$ms.Position
    $bw.Write($synBytes)
    $packed = [uint32]([uint64]$defBytes.Length -bor ([uint64]$exBytes.Length -shl 10) -bor
        ([uint64]$synBytes.Length -shl 20) -bor ([uint64]$s.Pos -shl 30))
    $senseFields.Add(@($defOff, $exOff, $synOff, $packed))
}
$fileSize = [uint32]$ms.Position

$ms.Position = $indexOff
for ($i = 0; $i -lt $indexFields.Count; $i++) {
    $f = $indexFields[$i]
    $bw.Write([uint32]$f[0])
    $bw.Write([uint32]$f[1])
    $bw.Write([uint16]$f[2])
    $bw.Write([uint16]$f[3])
}
$ms.Position = $senseOff
for ($i = 0; $i -lt $senseFields.Count; $i++) {
    $f = $senseFields[$i]
    $bw.Write([uint32]$f[0])
    $bw.Write([uint32]$f[1])
    $bw.Write([uint32]$f[2])
    $bw.Write([uint32]$f[3])
}
$ms.Position = 0
$bw.Write([byte[]]([Text.Encoding]::ASCII.GetBytes('TCDB')))
$bw.Write([uint32]1)
$bw.Write([uint32]$kept.Count)
$bw.Write([uint32]$usedList.Count)
$bw.Write($indexOff)
$bw.Write($senseOff)
$bw.Write($fileSize)
$bw.Write([uint32]0)
$bw.Flush()

$outDir = Split-Path -Parent $Out
New-Item -ItemType Directory -Force $outDir | Out-Null
[IO.File]::WriteAllBytes($Out, $ms.ToArray())
$bw.Dispose()
$ms.Dispose()
Write-Host "wrote $Out ($($kept.Count) lemmas, $($usedList.Count) senses, $([Math]::Round($fileSize / 1MB, 2)) MB)"
