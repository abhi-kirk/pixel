# Pixel plan

Desk cat for the M5Stack Dial v1.1. Firmware is in this repo. The dial is running the clock build.

## Repository

```
src/main.cpp          setup, loop, and the current pet
src/net/              Wi-Fi portal, weather, clock
src/gfx/              frame tables and sprite sizes
art/                  source paintings
tools/convert_art.py  paintings to src/gfx tables
prototype/            browser player, not compiled or flashed
```

New animation code goes in `src/scene/` and `src/pet/` when Phase 1 starts. Generated tables stay `extern const`. The Wi-Fi password is never written to source or the serial log.

Work one step at a time. For anything visual, prototype it in the browser on a 240-pixel circle, agree on how it looks, then flash. After each step that lands on the device, test it and commit.

## Where we are

1. The painted loaf and room are on the dial, with Feed, Play, Focus, and Lamp on the knob.
2. Touch pets the cat. A short hold sleeps. A 4-second hold opens the Wi-Fi page on the phone.
3. Hunger, energy, mood, and bond persist on the device, including time unplugged.
4. The clock is set from the network. The phone sends its time zone when Wi-Fi is saved. The time on the dial matched the phone.
5. Weather is fetched about every 20 minutes, then the radio turns off. Rain, snow, and wind are drawn across the whole screen, so rain falls on the cat. The place for that weather comes from the dial’s network address, which has resolved to the wrong city.
6. Focus is a 60-second demo. The cat is one picture with a bob.

The Dial v1.1 inputs are the touchscreen, the knob, the button under the screen, the RFID reader, the clock, and Wi-Fi. There is no gyroscope. The app slot is 3.2 MB. A cat pose is about 41 KB, and roughly 40 extra poses fit beside the firmware that is already there.

## Phase 1 — Room, animation, and sky

Prototype locally, then move the approved frames onto the dial. Weather stays outside the glass. The cat stays one loaf between the bowl, the plant, and the window, and reaches them.

### Art and the browser prototype

1. Build a local player: a 240-pixel circle, layered drawing, stand-in controls for touch zones and the knob, and a speed control. Nothing in this step is flashed.
2. Split the room into layers: exterior discs for clear, cloud, rain, snow, dusk, and night; a room shell whose window is a hole; the bowl; the plant; the cat body; the tail.
3. Size the loaf so the window stays visible and the bowl and plant sit beside it.
4. Idle loop: a breath of about 8 frames near 8 fps, a blink on its own timer every few seconds, and a tail sway on a slower clock. Hold the pose at each end of the breath longer than the in-between frames. Keep the face still inside the breath so it does not shimmer.
5. Sleep loop: eyes closed, tail only twitching. Focus loop: a stiller loaf, slower blink, quiet tail.
6. One-shots, each returning to idle: glance (head to the window and back), stretch (paws forward, back long, tail a frame behind, then settle), pet (lean into the finger), eat (head into the bowl, chew, settle), play (paw taps the plant, one leaf bobs).
7. Play stretch after a stretch of idle with no input, and once when the cat wakes. Let a touch cut idle immediately. Let the middle of a bite finish before another action cuts in.
8. Drive the prototype sky from sample forecasts: pick the window disc from cloud cover and weather code, dim the floor light when the sky is grey, warm the patch of light around sunrise and sunset, flash the glass on thunder, and move the plant with wind. A rising chance of rain triggers glance.
9. Tint the plant by season, and put the moon in the night window. Both come from the clock and the latitude, with no extra request.
10. Review the loops in the player and change drawings there until a loop looks right.

### Firmware

11. Convert the approved sheets into flash tables.
12. Draw in this order: exterior, room shell, cat body, tail, bowl and plant where they overlap the cat, then the rim and the clock label. Stop drawing rain, snow, and wind across the whole screen.
13. Add the state machine from the prototype. Touch maps to the cat, the bowl, the plant, and the window. The knob keeps Feed, Play, Focus, and Lamp. The button confirms, sleeps, and still opens Wi-Fi setup on a long hold.
14. Extend the weather request with sunrise, sunset, cloud cover, and the chance of rain. Keep the 20-minute wake. Thunder uses the weather code already returned. Wind drives the plant.
15. Compute season and moon phase on the device from the clock and the stored latitude.
16. Flash, test each state on the dial, then commit and push.

## Phase 2 — Phone, home sky, and company

The phone page and the here-versus-away behavior. Live tracking through work, other, and traveling stays out of this phase.

1. Leave Wi-Fi connected while the dial is plugged in, and publish `pixel.local` on the home network.
2. Serve a phone page with hunger, energy, mood, the sky, and actions for feed, play, and sleep.
3. The cat’s name stays Pixel. The dial can remember several networks and joins whichever one is nearby. The window follows that network: when Pixel connects, and again when it joins a different saved network, it looks up the place and uses that weather, sunrise, and sunset.
4. Point the window, the floor light, the temperature, sunrise, and sunset at the place Pixel just found.
5. When the phone is on a different network from the dial, use the away loops: a calm loaf, a glance at the window, then a nap.
6. When the phone is on the same Wi-Fi, use the full idle at any hour. The dial learns the phone’s address from the page, then checks that the phone is still on its network.
7. Add one optional request for a recent nearby earthquake. On a hit, play a single ears-up pose, then return to the loaf.
8. Turn the RFID reader back on. A treat card plays eat. A toy card plays play. Use a card-sized tag. The reader misses smaller ones.
9. Test on the phone and on the dial, then commit and push.

## Left out

- Following the person through work, other, and traveling, and pointing the window at wherever they are.
- A native app, Bluetooth from the browser, and control from outside the house.
- A gyroscope. This board does not have one. Tilt would need a module on PORT.A or PORT.B.
- A USB volume knob.
