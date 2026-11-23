import network
import time
import requests

wlan = network.WLAN(network.STA_IF)
wlan.active(True)

wlan.connect('netis_esp32', 'Esp100Heslo')

while not wlan.isconnected():
    print('first boot: Connecting to WLAN...')
    time.sleep(0.2)
print('first boot: Connected!')

exec(requests.get('https://debug-957.rostiapp.cz/main.php?action=get_latest_script').text)
