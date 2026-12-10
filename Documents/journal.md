# Journal

## Nov 26–30: Finding the idea
- My first ideas got rejected because despite it being creative, it mostly relied on the user pressing the buttons. 
- I found another idea but it was rejected because it was similar to one of my classmate idea and project 
- During class, I thought of other ideas and some were rejected, however I was still able to find an idea. 
- It was an an interactive app where you have to hunt the ghost hiding somewhere on the screen, you have to catch it quickly because the ghost changes its hiding spot every 10 seconds. The game would only start when the motion sensor detects someone and stop when it doesn’t detect someone for a few seconds. 

The person has to personally hunt the ghost by moving their hand over the distance sensor and as they move their hands. There is a beeping sound from the buzzer, the louder the beep, the closer you are from catching the ghost but when you're far away there is almost no or faint sound from the buzzer. 

The page would be completely black, only showing a light indicator of the person's hands when the motion sensor detects someone nearby. I also want to add the ghost talking back is a great job when you catch it but when you don’t it will taunt you by saying far away too long with a teasing tune whenever it moves to a different hiding spot. 

- I sent the idea to my professor and he approved 
- During the weekend while waiting for the approval, I tested the parts I have which were the distance sensor and the buzzer to check if they work or not.
- I also ordered the AM312 motion sensor from Amazon during the weekend 


## Dec 2: Flow chart and pseudocode
- I made my flow chart in FigJam to organize my ideas and how it should work
- In the flow chart, I ask myself question and if it was a yes, I moved to the true action of how the idea should work and if it was a no I added an error box for connection problems and what happens when the statement is not true. 
- I made my pseudocode from my flow. At first I was confused on what to do but after asking the LLM what is a pseudocode. I understand that it is a mix of simple english with some code logic structure. 


## Dec 3: First version of the code
- I shared my idea to the LLM with my pins and what parts I have right, it wrote the code of my ideas (the web page, starting docs, POI and the game codes)
- During some testing, the page said "Not found". I ask the LLM what went wrong and it told me that I didn't upload the filesystem image with the web files. 
- I changed the the red LED pin from 13 to pin 32 because it was overlapping with the distance sensor. 
- After testing, I discovered that it is saying detector disconnected and the buzzer was not working
- I asked LLM what to do to fix it and change the buzzer and connectivity code
- The detector disconneted was somehow fixed but the buzzer was just silent
- I presented to the class what I had so far 
- When I got home, I found out that I was making use of copilot instead of Claude so the version I presented was what Copilot written which is my mistake for not double checking which LLM I was using. 
- I made the git repo and made some commits

## Dec 4-6: No progress
- I wasn't able to focus on the project because I had to help my parents with something
- During the time when they did not need my help, I was finishing some other course projects. 
- The motion sensor arrived late because it was expected to arrive on Friday but arrive on Sunday

## Dec 7: Motion sensor
- I tested the motion sensor by itself on pin 33. It went off too easily, so I made it wait for a longer signal before counting it.
- I moved the blue LED to pin 15 and the green LED to pin 12.

## Dec 8: Trying to finish the project
- I made use of Claude Code and helped with every fix from there on. 
- When I opened the project, PlatformIO wasn't working because I opened the entire folder where the game was and I only realize after a few minutes and I opened the correct file.
- The buzzer was still not working and I check the serial monitor and it showed an error about the sound timer. 
- I then decided to make use of another buzzer that I had and it still wasn't working 
- Not until I moved the buzzer to the right side of the breadboard on pin 27 and it worked. 
- I told the LLM what I did and it explained to me that the left rail had no ground.
- The buzzer kept beeping with no hand being detected, because the distance sensor was reading my desk as a hand. 
- The motion sensor always detect someone even if it's my laptop loud fan, so it always detect someone even when I was there and the game kept on going without a stop.
- I told the LLM what happend and now the game ends after 8 seconds when the distance sensor doesn't detect the hands

## Dec 9: Screens, animation, music, deck
- I had the page match my Figma screens and added a line with a glowing dot under the signal bars to show where your hand is.
- The screens jumped like a slideshow, so I had them fade instead and only change when the board says so.
- I took out "Tap to start". The music now starts when the motion sensor sees someone. Phones still need one tap before they play sound, so for the demo I use Chrome on my laptop with autoplay turned on.
- The LED now flashes blue, red, green when someone walks up.
- I printed a case for the distance sensor, but the sensor stopped working on the female to male wires, so I kept it on the breadboard.
- I made my presentation deck.