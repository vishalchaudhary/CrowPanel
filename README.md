# CrowPanel

Firmware, designs and plans for the Elecrow CrowPanel 2.8" (ESP32-D0WDQ6, 4 MB flash,
no PSRAM, ILI9341 320x240, XPT2046 touch on CS 33), built around Home Assistant.
Each folder is a standalone PlatformIO project.

**Site:** https://crowpanel.getmanythings.com

| Project | What it does |
| --- | --- |
| [nowplaying-firmware/](nowplaying-firmware/) | Shows a Home Assistant media player's now playing as a movie poster (Theatrical, Marquee, Editorial designs). Swipe to change design, tap for controls. |

![Now Playing on the panel](nowplaying-firmware/showcase/sheet.png)

## Build and flash

```bash
cd <project>
cp src/secrets.example.h src/secrets.h   # then fill it in; secrets.h is gitignored
pio run -t upload --upload-port /dev/cu.usbserial-XXX
```

## Adding a project

1. Make a new folder with its own `platformio.ini` and `src/`. Keep credentials in
   `src/secrets.h` (gitignored everywhere) and commit a `src/secrets.example.h`
   with placeholders.
2. Add `showcase/project.json` and a few 320x240 PNG screenshots next to it. Copy
   [`nowplaying-firmware/showcase/project.json`](nowplaying-firmware/showcase/project.json)
   as a start. Fields:

   | Field | Required | Meaning |
   | --- | --- | --- |
   | `slug` | yes | Page address: `/projects/<slug>/` |
   | `name`, `tagline` | yes | Title and one line under it |
   | `status` | yes | `shipped`, `building` (shows under Now) or `planned` (under Next) |
   | `order` | | Position on the home page, lowest first |
   | `accent` | | The project's colour on the site, such as `#FFB86B` |
   | `updated` | | Date, `YYYY-MM-DD` |
   | `summary` | | Paragraphs; the first one is on the home page |
   | `screens` | | `{ "src", "caption" }` list; the first four are on the home page and in the hero |
   | `features`, `needs` | | Lists for the project page |
   | `plans` | | `{ "title", "detail", "when" }` with `when` = `now`, `next` or `later`; they go on the roadmap |

3. Add a row to the table above, and push. The site rebuilds and the project shows up.

Ideas that have no folder yet go in [`site/roadmap.json`](site/roadmap.json).

## The site

`scripts/build_site.py` (Python standard library only) builds the site from `site/`
and every `*/showcase/project.json` into `_site/`, and `.github/workflows/pages.yml`
publishes it on every push to `main`. To look at it locally:

```bash
python3 scripts/build_site.py && python3 -m http.server -d _site 8000
```
