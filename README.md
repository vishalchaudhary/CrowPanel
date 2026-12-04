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

Make a folder with its own `platformio.ini`, `src/` and `README.md`, add
`showcase/project.json` plus a few 320x240 screenshots, and push. The site gives it a
card on the home page, an overview page, a build guide (from its README) and roadmap
entries. The manifest fields are listed on the site's
[Add a project](https://crowpanel.getmanythings.com/add-a-project/) page.

Keep credentials in `src/secrets.h` (gitignored everywhere) and commit a
`src/secrets.example.h` with placeholders.

## The site

`website/` is an [Astro Starlight](https://starlight.astro.build/) site. Its
`scripts/sync-projects.mjs` collects every `*/showcase/project.json` before each build,
and `.github/workflows/pages.yml` publishes it on every push to `main`.

```bash
cd website && npm ci && npm run dev
```
