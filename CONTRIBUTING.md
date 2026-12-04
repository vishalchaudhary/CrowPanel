# Contributing to CrowPanel

Thanks for helping. Fixes, new designs, docs and whole new panel projects are all welcome.

## How changes get in

CrowPanel uses the usual GitHub flow: **fork, branch, pull request, review, merge.**

1. **Start with an issue** for anything bigger than a small fix, so we can agree on the idea before
   you build it. Use the templates: *Bug report* or *New panel idea*.
2. **Fork** the repository and create a branch from `main` (for example `fix-touch-calibration` or
   `weather-panel`).
3. **Make your change** and run the checks below.
4. **Open a pull request** against `main` and fill in the template. Draft PRs are fine for early
   feedback.
5. **Checks run automatically**: every firmware project is built, the website is built, and a
   secrets check looks for committed tokens. All of them must pass.
6. **Review**: the maintainer reviews every PR (see [`CODEOWNERS`](.github/CODEOWNERS)), may ask
   for changes, and merges with a squash when it's ready. Merging to `main` publishes the website.

Nobody pushes to `main` directly, including the maintainer, so every change goes through review.

## Ground rules

- **No secrets, ever.** Credentials go in `src/secrets.h`, which is gitignored. Commit a
  `src/secrets.example.h` with placeholders only.
- **No personal details.** No real IP addresses, hostnames, Wi-Fi names, Home Assistant entity
  IDs, room names, serial port names or email addresses in code, docs or screenshots. Use generic
  examples such as `homeassistant.local` and `media_player.living_room`.
- **Only artwork you may share.** Screenshots must not show film posters, album covers or other
  art you don't have rights to. Draw your own demo art, as `nowplaying-firmware/tools/demo_art.py`
  does.
- **Keep projects standalone.** A project builds from its own folder and doesn't depend on another
  project's files.
- **Be kind.** This project follows the [Code of Conduct](CODE_OF_CONDUCT.md).

## Adding a new panel project

```
my-panel/
├── platformio.ini            the [env] the CI builds
├── README.md                 becomes the project's build guide on the website
├── src/
│   ├── main.cpp
│   └── secrets.example.h     placeholders only
└── showcase/
    ├── project.json          name, tagline, status, screens, features, plans
    └── *.png                 320 × 240 screenshots
```

- Copy `nowplaying-firmware/platformio.ini` for the board settings and pins.
- Copy `nowplaying-firmware/showcase/project.json` and edit it. The fields are explained on the
  site's [Add a project](https://crowpanel.getmanythings.com/add-a-project/) page.
- Name the folder in lowercase with dashes. The project's `slug` in `project.json` is its address
  on the site.

## Checks to run before you open a PR

**Firmware** (from the project folder):

```bash
cp -n src/secrets.example.h src/secrets.h   # only if you don't have one yet
pio run                                     # must build without errors
```

**Website** (only if you changed `website/` or a `showcase/`):

```bash
cd website
npm ci
npm run build      # or: npm run dev, then open http://localhost:4321
```

**Secrets and personal details**: read your diff once more (`git diff main`), then make sure
`git status` doesn't list any `secrets.h`.

## Commit messages and PRs

- Write the subject in the imperative, under about 70 characters: "Add weather panel", "Fix seek
  bar on wide artwork".
- Keep one topic per PR. Small PRs get reviewed faster.
- Add screenshots for anything you can see on the panel.

## Reporting security issues

Don't open a public issue for a security problem. See [SECURITY.md](SECURITY.md).
