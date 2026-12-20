@echo off
REM Instant rollback from i855kmdod back to Windows in-box Microsoft Basic Display Adapter
echo Rolling back Intel 855GM display adapter to BasicDisplay...
for /f "tokens=1,2 delims=:" %%A in ('pnputil -e ^| findstr /i "oem.*inf i855kmdod"') do (
    echo %%A:%%B
)
powershell -NoProfile -Command "$out = pnputil -e; $oem = $null; foreach($line in $out){ if($line -match 'Published name\s*:\s*(oem\d+\.inf)'){ $cur = $Matches[1] } elseif($line -match 'SL10-117 Community'){ $oem = $cur; pnputil -f -d $oem } }; pnputil -i -a C:\Windows\inf\display.inf"
echo Done. If screen did not switch immediately, run: shutdown /r /t 0
