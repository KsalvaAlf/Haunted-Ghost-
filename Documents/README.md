# Haunted Ghost

A spooky hand-tracking game: move your hand in front of the distance sensor to find a hidden ghost, with lights and sound from the ESP32.

The motion sensor is not part of this version yet. The HC-SR04 stands in for it until the motion sensor arrives.

## Parts

- Freenove ESP32-WROVER (FNK0060B), with its onboard camera attached
- HC-SR04 distance sensor
- 2-leg buzzer (plain buzzer, not a 3-pin module)
- Common-cathode RGB LED and one 220 ohm resistor
- Breadboard and male-to-male jumper wires

The project does not use the camera. It uses no 5V wiring. Many HC-SR04 versions are designed for 5V and may be unreliable when powered from 3.3V; check your exact sensor's specifications if readings are inconsistent. The Echo connection in this wiring is directly connected to the ESP32, with no voltage divider, as specified for this build.

## Wiring

Connect the ESP32 3.3V pin to the breadboard's far-right positive rail and an ESP32 GND pin to its far-right negative rail.

| Part / pin | Connect to |
| --- | --- |
| HC-SR04 Vcc | Positive rail (3.3V) |
| HC-SR04 Gnd | Negative rail |
| HC-SR04 Trig | GPIO 13 |
| HC-SR04 Echo | GPIO 14 |
| Buzzer + leg | GPIO 27 |
| Buzzer other leg | Negative rail |
| RGB LED Red | GPIO 32 |
| RGB LED Green | GPIO 15 |
| RGB LED Blue | GPIO 33 |
| RGB LED longest/common leg | Through the single 220 ohm resistor to the negative rail |

Each GPIO has only one part connected to it. GPIO 15 is an ESP32 boot-configuration pin; if the board does not start reliably with the parts connected, disconnect that part while programming/starting it, then reconnect it.

## Upload the project

1. Open this project folder in VS Code with the PlatformIO extension installed.
2. Connect the ESP32 by USB and select its serial port if PlatformIO asks.
3. Use the PlatformIO **Upload** arrow in the bottom toolbar to compile and upload the firmware.
4. In the PlatformIO sidebar, open **Project Tasks → esp32dev → Platform → Build Filesystem Image**.
5. After that finishes, select **Upload Filesystem Image** in the same PlatformIO sidebar. This uploads `data/index.html`, `data/style.css`, and `data/script.js` to LittleFS.
6. Open the Serial Monitor at 115200 baud. The board prints the page address, normally `http://192.168.4.1`, logs WebSocket client connections/disconnections, and prints a distance reading once per second.

Upload both the firmware and the filesystem image. Uploading only the firmware leaves the web page files off the ESP32.

## Connect a phone

1. On the phone, open Wi-Fi settings and join **HauntedGhost**.
2. Enter the password **ghost1234**. The access point does not provide internet access.
3. Open a browser and visit **http://192.168.4.1**.
4. Keep the phone connected to this Wi-Fi network while playing.

## What to see and hear

- At first, the page is nearly black and says **Waiting for someone**.
- Hold a hand 5–45 cm in front of the HC-SR04. A soft beam appears and follows the measured distance. The ghost appears with **Find me if you can** for a short introduction, then hides at a new spot.
- Move your hand to search. As it gets nearer to the ghost, the ghost fades in and glows redder. The buzzer beeps faster and higher, and the LED glows red when the gap is 5 cm or less. Farther away, the buzzer beeps slower and lower, and the LED glows blue.
- Stay within 2 cm of the ghost for 2 seconds to catch it. The page shows expanding rings and **You got me**, the buzzer plays a short victory tune, and the red LED blinks three times.
- If a round lasts 10 seconds without a catch, the ghost moves and the page says **Haha better luck next time**. The buzzer beeps three times and the LED shows green.
- After a catch, if a hand is still detected, the page says **You won't get me this time** and the board plays a short playful tune before another search. If no hand is detected for 5 seconds, the page says **Game Stops** and waits for someone again.
- If the board stops sending data for 3 seconds, the page turns grey and displays **Detector disconnected, reconnecting…** while it retries the WebSocket connection.

The page does not display sensor numbers; distance values are used internally to position the beam and calculate the game.

## Troubleshooting

- **Page not found:** Confirm the phone is connected to **HauntedGhost**, use `http://192.168.4.1` (not HTTPS), and check the Serial Monitor for the printed address. Re-upload the filesystem image if the firmware reports a LittleFS error.
- **No distance readings:** Check Trig on GPIO 13, Echo on GPIO 14, and the sensor's rail connections. HC-SR04 modules differ; some do not work reliably from 3.3V. Keep hands within the stated range and point the sensor at a broad, flat surface.
- **No sound:** Check that the buzzer's + leg goes to GPIO 27 and the other leg to the negative rail. A 2-leg buzzer has a polarity: if it is the wrong way round, it can stay silent. At startup the Serial Monitor prints **Buzzer test A** (pin held HIGH: an active buzzer beeps, a passive buzzer only clicks) and **Buzzer test B** (a 1000 Hz tone: a passive buzzer beeps). The board outputs sound only during the startup test and game events.
- **Wrong LED colours:** Confirm the LED is common-cathode, the longest leg goes through the shared resistor to GND, and Red/Green/Blue go to GPIO 32/15/33 respectively. RGB leg order can vary between LED models.
- **Can't connect to Wi-Fi:** Move closer to the ESP32, verify the exact network name and password, and check Serial Monitor for Wi-Fi startup messages. The network has no internet connection, so choose the option to stay connected if the phone warns about that.
