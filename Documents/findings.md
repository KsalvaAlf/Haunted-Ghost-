# Findings

## What the LLM got wrong and how I fixed it

| What the LLM did | What went wrong | How I fixed it |
|---|---|---|

- What the LLM did wrong, it failed to mention that I have to upload the FileSytem Image from Platform IO to my esp32 that's why when I connected my phone to the esp32 wifi it was saying not found 
- After I upload, it showed me the defeault screen of what it thought my game should look like 
- The LLM keep mixing up my pins and I have to update it everytime I made a change to my pins to make sure it codes the proper connection 
- The LLM keep making it's own decision and changes to my code and to stop it from doing that. When I ask a question or report a problem, I had to be specific and ask it to explain to me what happend and what changes so I understand what it did. 

My first version of the code came from GitHub Copilot because I didn't double check which LLM I was using and after realizing I made use of Claude to help fix any problems that I encountered. 

## What I learned
- The distance sensor reads the closest thing in front of it. 
- The distance sensor is made for 5V. It works on 3.3V, but sometimes gives a bad reading.
- The motion sensor reacts to warm air, not just people. My laptop loud fan set it off.
- The rails on each side of the breadboard aren't connected. My buzzer was silent because its rail had no ground.
- Phones block sound on web pages until you tap the screen. That's a browser rule, not a bug in my code.
- The distance sensor stopped working on female-to-male wires, so I didn't make use of the printed case for the distance sensor.