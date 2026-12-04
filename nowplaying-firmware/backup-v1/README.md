# Now Playing, version 1 (media card style)

Shows a Home Assistant media player the way Home Assistant's media control card
does: the artwork fills the screen and fades into a colour
taken from it on the left, with the title, artist and a progress bar.

Touch controls, as on the card:
- power (top right): turns the Apple TV off, or on when it is off
- previous, play/pause, next (bottom left); only play when the Apple TV is idle
- tap the progress bar (bottom edge) to jump to that point

The screen turns off 2 minutes after the Apple TV turns off; tap it to wake it.

## Before the first build

1. In Home Assistant open your profile > Security > Long-lived access tokens,
   create a token named "CrowPanel", and paste it into `src/secrets.h` as `HA_TOKEN`.
   Treat `secrets.h` like a password.
2. Set `HA_BASE` in `src/secrets.h` to Home Assistant's address as the panel sees it,
   and `ENTITY` and `NAME` at the top of `main.cpp` to your media player.

## Build and flash

```bash
cd nowplaying-firmware
uvx --with pip --from platformio pio run -t upload --upload-port /dev/cu.usbserial-XXX
```

Flashing keeps the saved Wi-Fi.

On the first start the panel asks you to tap the arrow in each corner to set up
touch. Hold a finger on the screen while it starts to do that again.

## Text

Text is Roboto and the buttons are Material Design Icons, as in Home Assistant,
drawn with smooth edges by `src/text.h`. To change sizes or characters, edit and
run `tools/make_fonts.py` (the command is at its top). Scripts other than Latin
are not included.
