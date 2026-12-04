# Now Playing

Shows what a Home Assistant media player (an Apple TV, in our case) is playing
as a movie poster, in one of three designs:

![The three designs and the controls](showcase/designs.png)


- **Theatrical**: the poster on the right, a big condensed title (Bebas Neue)
  and the time left on a panel tinted from the artwork. Wide artwork fills the
  screen behind a dark scrim.
- **Marquee**: the artwork fills the screen like a one-sheet, with the title
  (Anton) centred over a dark fade at the bottom.
- **Editorial**: a sharp poster card on the blurred artwork, with "Now playing"
  in Playfair Display and a tall title (League Gothic).

Titles like "Harbour Lights: The Night Ferry" are split: the part before the colon is a
small spaced-out line above the main title. Labels and times use Barlow
Condensed. The accent colour is taken from the artwork.

## Touch

- **Swipe left or right** to change design. The panel remembers it.
- **Tap** to show the media card's controls for 5 seconds: power (top right),
  previous, play/pause, next, and the progress bar (tap it to jump there). The
  dots at the bottom show which design is chosen. Tap elsewhere to go back.
- When the Apple TV is idle or off: power (top right), and play when idle.
- **Hold a finger down** (or tap the player's name, top left of the controls or
  the idle screen) to choose which media player to show. The list has every
  `media_player` in Home Assistant, playing ones first, and **Auto** at the top,
  which follows whichever player is playing (it stays on the current one while
  it plays, so two players don't take turns). Swipe up or down for more. The
  panel remembers the choice across restarts.

![The player picker](showcase/picker.png)

The screen turns off 2 minutes after the player turns off; touch it to wake it.

## Install from your browser

The easiest way: open the [Now Playing page](https://crowpanel.getmanythings.com/projects/now-playing/)
in Chrome or Edge, plug the panel in over USB and click **Install**. The installer
flashes the latest release and asks for your Wi-Fi. Then add the panel in Home
Assistant with the [CrowPanel integration](https://crowpanel.getmanythings.com/home-assistant/):
type the code the panel shows, pick a player, and change the player, design and
names later on the **CrowPanel** page in Home Assistant's sidebar.

Without the integration, open the address the panel shows and use **Advanced:
connect with an access token instead**.

## Build it yourself

The rest of this page is for building from source.

### Optional: built-in settings

Builds need no `secrets.h`: the panel's setup page stores everything. To skip the
setup page on your own panel, copy `src/secrets.example.h` to `src/secrets.h` (it is
gitignored) and fill it in. Its values are defaults; anything saved on the setup page
wins.

1. In Home Assistant open your profile > Security > Long-lived access tokens,
   create a token named "CrowPanel", and paste it into `src/secrets.h` as `HA_TOKEN`.
   Treat `secrets.h` like a password.
2. Set `HA_BASE` in `src/secrets.h` to Home Assistant's address as the panel sees it.
3. Pick the player to show first with `HA_ENTITY`, and the names printed on screen
   for it with `ROOM_NAME` and `PLAYER_NAME` (see `src/secrets.example.h`). You can
   change the player later on the panel; other players show their Home Assistant
   name and area.

The picker lists players with Home Assistant's template API, which needs a token
from an admin user. With any other token it reads all states instead, which is
slower, and Auto then checks every 15 seconds.

### Build and flash

```bash
cd nowplaying-firmware
uvx --with pip --from platformio pio run -t upload --upload-port /dev/cu.usbserial-XXX
```

The serial port name can change between USB sockets; `ls /dev/cu.usbserial-*` lists it.
Flashing keeps the saved Wi-Fi.

Once the panel has joined Wi-Fi the first time, it asks you to tap the arrow in each corner to set up
touch. Hold a finger on the screen while it starts to do that again.

## Preview on a computer

`tools/preview.cpp` draws the same screens with the firmware's own layout code:

```bash
g++ -O2 -std=c++17 -Isrc tools/preview.cpp -o /tmp/preview
# art.rgb: raw 8-bit RGB of the artwork, or "-" for none
/tmp/preview art.rgb 400 600 "Harbour Lights: The Night Ferry" "" Plex 1723 8475 /tmp/out
```

## Fonts

Roboto and Material Design Icons (Apache 2.0); Bebas Neue, Anton, League Gothic,
Barlow Condensed and Playfair Display (SIL Open Font License), all in
`tools/fonts`. `tools/make_fonts.py` turns them into `src/font_data.h` (the
command is at its top). The poster fonts carry capitals only, to save flash.
