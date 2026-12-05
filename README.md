<div align="center">

# CrowPanel

**Small touch screens for Home Assistant.**<br>
Open firmware projects for the Elecrow CrowPanel 2.8" ESP32 display.

[![Site](https://github.com/vishalchaudhary/CrowPanel/actions/workflows/pages.yml/badge.svg)](https://github.com/vishalchaudhary/CrowPanel/actions/workflows/pages.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![PlatformIO](https://img.shields.io/badge/built%20with-PlatformIO-f5822a.svg)](https://platformio.org/)
[![Home Assistant](https://img.shields.io/badge/works%20with-Home%20Assistant-18bcf2.svg)](https://www.home-assistant.io/)

[**Website**](https://crowpanel.getmanythings.com) ·
[**Getting started**](https://crowpanel.getmanythings.com/getting-started/) ·
[**Roadmap**](https://crowpanel.getmanythings.com/roadmap/)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset=".github/assets/site-dark.png">
  <img alt="The CrowPanel website: small touch screens for Home Assistant, with a panel showing a movie poster" src=".github/assets/site-light.png" width="840">
</picture>

</div>

## About

The [Elecrow CrowPanel 2.8"](https://www.elecrow.com/) is an ESP32 with a 320 × 240 touch screen in
a small case. This repository turns it into purpose-built screens for a Home Assistant home. Each
project does one thing, is laid out for the panel's size and viewing distance, and talks to Home
Assistant over its REST API.

Every project is a standalone [PlatformIO](https://platformio.org/) folder with its own build
guide, so you only flash the one you want.

## Projects

| Project | Status | What it does |
| --- | --- | --- |
| [Now Playing](nowplaying-firmware/) | Shipped | Shows what a Home Assistant media player is playing as a movie poster, in three designs. Swipe to switch, tap for playback controls. [Overview](https://crowpanel.getmanythings.com/projects/now-playing/) |

<p align="center">
  <img alt="Now Playing: the Theatrical, Marquee and Editorial designs, and the tap-for-controls screen" src="nowplaying-firmware/showcase/designs.png" width="720">
</p>

Plans and ideas for new panels are on the [roadmap](https://crowpanel.getmanythings.com/roadmap/).

## Quick start

You need the basic CrowPanel 2.8" (ESP32 model), a USB data cable, and Home Assistant.

1. **Install a project from your browser.** Open its page, for example
   [Now Playing](https://crowpanel.getmanythings.com/projects/now-playing/), in Chrome or Edge, plug the
   panel in and click **Install**. The installer flashes it and sets up Wi-Fi.
2. **Add the CrowPanel integration to Home Assistant.** In **Settings > Marketplace** (Home Assistant
   2026.11+), select **Add from link** and enter `vishalchaudhary/CrowPanel`; on older versions add it to
   HACS as a custom repository (type: Integration). Install **CrowPanel** and restart Home Assistant.
   The CrowPanel page can also flash new panels over USB from the browser.
3. **Pair the panel.** Home Assistant finds it under Settings > Devices & services. Enter the code shown
   on the panel's screen and pick a media player. No access token to create or paste.
4. **Change it from the sidebar.** The **CrowPanel** page in Home Assistant's sidebar sets each panel's
   project, player, design and names. Firmware updates arrive in Settings > Updates and install over Wi-Fi.

Details, and a token-based fallback for setups without the integration, are in
[Getting started](https://crowpanel.getmanythings.com/getting-started/) and
[Home Assistant](https://crowpanel.getmanythings.com/home-assistant/). To build from source with
PlatformIO, see each project's build guide.

## Hardware

| Part | Detail |
| --- | --- |
| Chip | ESP32-D0WDQ6, 4 MB flash, no PSRAM |
| Screen | 2.8" ILI9341, 320 × 240 |
| Touch | Resistive, XPT2046 |
| Connection | USB (CH340 serial) |

Pin assignments and notes on working without PSRAM are on the [Hardware](https://crowpanel.getmanythings.com/hardware/) page.

## Repository layout

```
CrowPanel/
├── nowplaying-firmware/     one folder per panel project (PlatformIO)
│   ├── src/                 firmware; secrets.h is gitignored
│   ├── tools/               previews, font and screenshot generators
│   └── showcase/            project.json + screenshots for the website
├── custom_components/
│   └── crowpanel/           the Home Assistant integration: install, pairing, updates and the sidebar page
├── website/                 the site (Astro Starlight), built from every showcase/
└── .github/workflows/       builds and publishes the site to GitHub Pages
```

## Contributing

Contributions go through the standard GitHub flow:

1. **Open an issue** to discuss anything bigger than a small fix (bug report or new panel idea).
2. **Fork** the repo and work on a branch.
3. **Open a pull request** to `main`. CI builds every firmware project and the website, and checks
   that no secrets were committed.
4. **The maintainer reviews** it, may ask for changes, and squash-merges it. Merging publishes the site.

Ground rules: never commit `secrets.h` or tokens, keep personal details (IPs, entity IDs, room
names, emails) out of code and screenshots, and only use artwork you're allowed to share.
New panel projects need a `showcase/project.json`, and the site picks them up automatically.

Read [CONTRIBUTING.md](CONTRIBUTING.md) for the details, and the [Code of Conduct](CODE_OF_CONDUCT.md).
Report security issues privately as described in [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE). Bundled fonts keep their own licenses (SIL Open Font License and Apache 2.0); see
[`nowplaying-firmware/tools/fonts/LICENSES.md`](nowplaying-firmware/tools/fonts/LICENSES.md).

Not affiliated with Elecrow, Apple or Home Assistant.
