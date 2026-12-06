<?php

$latestScriptPath = __DIR__ . '/latest-script.py';
$latestResultPath = __DIR__ . '/latest-result.txt';

$action = $_GET['action'] ?? null;
if ($action === 'handle_browser_request') {
    $rawBody = file_get_contents('php://input');
    $bodyJson = json_decode($rawBody, true);
    
    $scriptUploaded = false;
    if ($bodyJson['scriptLoaded'] === file_get_contents($latestScriptPath) && $bodyJson['script'] !== file_get_contents($latestScriptPath)) {
        file_put_contents($latestScriptPath, $bodyJson['script']);
        $scriptUploaded = true;
    }
    
    echo json_encode([
        'latestScript' => file_get_contents($latestScriptPath),
        'latestResult' => file_get_contents($latestResultPath),
        'latestScriptModifiedDt' => filemtime($latestScriptPath),
        'latestResultModifiedDt' => filemtime($latestResultPath),
        'scriptUploaded' => $scriptUploaded,
    ]);
} elseif ($action === 'get_latest_script') {
    echo file_get_contents($latestScriptPath);
} elseif ($action === 'upload_latest_result') {
    file_put_contents($latestResultPath, file_get_contents('php://input'));
    echo 'saved';
} else {
    echo <<<'HTML'
    <!DOCTYPE html>
    <html lang="en">
    <head>
      <meta charset="UTF-8">
      <title>esp32 dev control</title>
    </head>
    <body>
      script <span id="dt-script"></span>:<br><textarea id="area-script" rows="30" cols="160" readonly></textarea>
      <br><br>
      result <span id="dt-result"></span>:<br><textarea id="area-result" rows="10" cols="160" readonly></textarea>

      <script>
        const interval = 200; // milliseconds
        const area_script = document.getElementById('area-script');
        const dt_script = document.getElementById('dt-script');
        
        const area_result = document.getElementById('area-result');
        const dt_result = document.getElementById('dt-result');
        
        let scriptLatestServerLoaded = false;

        async function intervalTick() {
          try {
            const response = await fetch('https://esp32.rostiapp.cz/main.php?action=handle_browser_request', {
                cache: 'no-store',
                method: 'POST',
                headers: {
                    'Content-Type': 'application/json',
                },
                body: JSON.stringify({ script: area_script.value, scriptLoaded: scriptLatestServerLoaded }),
            });
            
            var resultText;
            var resultModifiedDt;
            if (!response.ok) {
                resultText = `HTTP error! Status: ${response.status}`;
            } else {
                const serverJson = await response.text();
                const serverData = JSON.parse(serverJson);
                
                resultText = serverData.latestResult;
                resultModifiedDt = new Date(serverData.latestResultModifiedDt * 1000);
                scriptodifiedDt = new Date(serverData.latestScriptModifiedDt * 1000);
                
                if (scriptLatestServerLoaded === false || area_script.value === scriptLatestServerLoaded || serverData.scriptUploaded) {
                    if (!serverData.scriptUploaded) {
                        area_script.value = serverData.latestScript;
                    }
                    scriptLatestServerLoaded = serverData.latestScript;
                    dt_script.innerHTML = '(latest upload: ' + scriptodifiedDt.toISOString() + ', latest reload: ' + (new Date()).toISOString() + ')';
                    dt_script.style.backgroundColor = null;
                } else if (area_script.value !== serverData.latestScript) {
                    dt_script.innerHTML = 'LOCAL/SERVER MISMATCH - SCRIPT NOT RELOADED NOR UPLOADED';
                    dt_script.style.backgroundColor = 'red';
                }
            }

          } catch (error) {
            resultText = `Exception: ${error}`;
          }
          
          dt_result.innerHTML = '(latest upload: ' + (resultModifiedDt ? resultModifiedDt.toISOString() : 'n/a') + ', latest reload: ' + (new Date()).toISOString() + ')';
          area_result.value = resultText;
        }

        intervalTick(); // Load immediately on page open
        setInterval(intervalTick, interval);
      </script>

    </body>
    </html>
    
    HTML;
}
