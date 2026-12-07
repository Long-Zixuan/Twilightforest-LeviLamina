$ErrorActionPreference = "Stop"
Set-Location 'D:\MC_MOD\twilightforest-v'

$p = (Resolve-Path src\mod\TwilightForest.cpp).Path
$t = [System.IO.File]::ReadAllText($p, [System.Text.Encoding]::UTF8)

$s = $t.IndexOf('            auto report = [&]')
if ($s -lt 0) { throw "report lambda not found" }
$e = $t.IndexOf("            };`r`n", $s)
if ($e -lt 0) { $e = $t.IndexOf("            };`n", $s) }
if ($e -lt 0) { throw "report end not found" }
$e = $e + 14

$new = @'
            // manual placeholder substitution: fmt::format with a runtime string did
            // not substitute here, so keep it simple and dependency free
            auto fill = [](std::string tmpl, std::vector<std::string> const& vals) {
                for (size_t i = 0; i < vals.size(); ++i) {
                    std::string const ph = "{" + std::to_string(i) + "}";
                    size_t            pos;
                    while ((pos = tmpl.find(ph)) != std::string::npos) {
                        tmpl.replace(pos, ph.size(), vals[i]);
                    }
                }
                return tmpl;
            };

            auto report = [&](bool tower, char const* key, char const* missingKey) {
                auto const found = worldgen::findNearestStructure(from.x, from.z, tower);
                std::string const kind = i18n(tower ? "tf.command.lich" : "tf.command.naga");

                if (!found) {
                    output.success(fill(i18n(missingKey), {kind}));
                    return;
                }

                int const dx   = found->x - from.x;
                int const dz   = found->z - from.z;
                int const dist = static_cast<int>(std::sqrt(static_cast<double>(dx * dx + dz * dz)));

                output.success(fill(
                    i18n(key),
                    {kind, std::to_string(found->x), std::to_string(found->y), std::to_string(found->z), std::to_string(dist)}
                ));
            };
'@

$t = $t.Substring(0, $s) + $new + $t.Substring($e)
if (-not $t.Contains('#include <vector>')) {
    $t = $t.Replace('#include <string>', "#include <string>
#include <vector>")
}
[System.IO.File]::WriteAllText($p, $t, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "tffind formatting patched"
