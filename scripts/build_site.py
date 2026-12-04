#!/usr/bin/env python3
"""Builds the CrowPanel site into _site/ (or the folder given as the first argument).

Every top-level folder with a showcase/project.json becomes a project on the
home page and gets its own page at /projects/<slug>/. Screenshots listed in the
manifest are copied from the same showcase/ folder. Ideas without a folder yet
live in site/roadmap.json. Only the Python standard library is needed:

    python3 scripts/build_site.py            # writes _site/
    python3 -m http.server -d _site 8000     # look at it on http://localhost:8000
"""
import html
import json
import shutil
import sys
from datetime import date
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SITE = ROOT / "site"
OUT = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / "_site"

STATUSES = {"shipped": "Shipped", "building": "Building", "planned": "Planned"}
WHENS = [("now", "Now", "Being built"), ("next", "Next", "Up after that"), ("later", "Later", "On the list")]

e = html.escape


def fail(msg):
    sys.exit(f"build_site: {msg}")


def load_projects():
    projects = []
    for manifest in sorted(ROOT.glob("*/showcase/project.json")):
        folder = manifest.parent.parent
        try:
            p = json.loads(manifest.read_text())
        except json.JSONDecodeError as err:
            fail(f"{manifest.relative_to(ROOT)} is not valid JSON: {err}")
        for key in ("slug", "name", "tagline", "status"):
            if not p.get(key):
                fail(f"{manifest.relative_to(ROOT)} needs a '{key}'")
        if p["status"] not in STATUSES:
            fail(f"{manifest.relative_to(ROOT)}: status must be one of {', '.join(STATUSES)}")
        for s in p.get("screens", []):
            if not (manifest.parent / s["src"]).is_file():
                fail(f"{manifest.relative_to(ROOT)}: screenshot {s['src']} is missing")
        p["folder"] = folder.name
        p["showcase"] = manifest.parent
        p.setdefault("accent", "#EEF1F6")
        p.setdefault("order", 99)
        projects.append(p)
    slugs = [p["slug"] for p in projects]
    if len(slugs) != len(set(slugs)):
        fail("two projects share a slug")
    return sorted(projects, key=lambda p: (p["order"], p["name"]))


def nice_date(iso):
    if not iso:
        return ""
    d = date.fromisoformat(iso)
    return d.strftime("%B %Y")


def page(site, title, description, body, path_to_root, page_url, extra_head=""):
    full_title = site["title"] if title == site["title"] else f"{title} | {site['title']}"
    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{e(full_title)}</title>
<meta name="description" content="{e(description)}">
<meta property="og:title" content="{e(full_title)}">
<meta property="og:description" content="{e(description)}">
<meta property="og:url" content="{e(page_url)}">
<meta name="theme-color" content="#141B30">
<link rel="icon" href="{path_to_root}assets/icon.svg" type="image/svg+xml">
<link rel="preload" href="{path_to_root}assets/fonts/Anton-Regular.ttf" as="font" type="font/ttf" crossorigin>
<link rel="stylesheet" href="{path_to_root}assets/site.css">
{extra_head}</head>
<body>
<a class="skip" href="#main">Skip to content</a>
{body}
<footer class="foot">
  <div class="wrap foot-grid">
    <p class="foot-mark"><a href="{path_to_root}">CrowPanel</a></p>
    <p>Firmware, designs and plans for small screens around the house. Source and build guides are on <a href="{e(site['repo'])}">GitHub</a>.</p>
    <p class="foot-small">Screenshots are drawn by the firmware's own code with original demo artwork. Not affiliated with Elecrow or Apple.</p>
  </div>
</footer>
</body>
</html>
"""


def screen_img(src, alt, scale_class="", loading="lazy"):
    return f'<img class="px {scale_class}" src="{e(src)}" alt="{e(alt)}" width="320" height="240" loading="{loading}">'


def repo_link(site, folder):
    return f"{site['repo']}/tree/{site['branch']}/{folder}"


def status_line(p):
    label = STATUSES[p["status"]]
    when = nice_date(p.get("updated"))
    return f'<span class="status status-{p["status"]}">{label}</span>' + (f'<span class="updated">Updated {e(when)}</span>' if when else "")


def roadmap_items(projects, ideas):
    items = {w: [] for w, _, _ in WHENS}
    for p in projects:
        if p["status"] == "building":
            items["now"].append({"title": p["name"], "detail": p["tagline"], "project": p, "href": f"projects/{p['slug']}/"})
        elif p["status"] == "planned":
            items["next"].append({"title": p["name"], "detail": p["tagline"], "project": p, "href": f"projects/{p['slug']}/"})
        for plan in p.get("plans", []):
            items.setdefault(plan.get("when", "later"), []).append({**plan, "project": p, "href": f"projects/{p['slug']}/"})
    for idea in ideas:
        items.setdefault(idea.get("when", "later"), []).append({**idea, "project": None, "href": None})
    return items


def render_roadmap(projects, ideas):
    items = roadmap_items(projects, ideas)
    cols = []
    for when, label, note in WHENS:
        cards = []
        for it in items.get(when, []):
            p = it["project"]
            tag = (
                f'<a class="road-tag" href="{e(it["href"])}" style="--accent:{e(p["accent"])}">{e(p["name"])}</a>'
                if p else '<span class="road-tag road-tag-new">New panel</span>'
            )
            cards.append(f"""<li class="road-item">{tag}<h4>{e(it["title"])}</h4><p>{e(it.get("detail", ""))}</p></li>""")
        if not cards:
            cards.append('<li class="road-empty">Nothing on the bench right now.</li>')
        cols.append(f"""<div class="road-col">
  <h3><span class="road-when">{label}</span><span class="road-note">{note}</span></h3>
  <ol class="road-list">{"".join(cards)}</ol>
</div>""")
    return "\n".join(cols)


def render_home(site, projects, ideas):
    slides = []
    for p in projects:
        hero = p.get("hero") or [s["src"] for s in p.get("screens", [])][:4]
        caps = {s["src"]: s.get("caption", "") for s in p.get("screens", [])}
        for src in hero:
            slides.append((p, f"projects/{p['slug']}/{src}", caps.get(src, "")))
    slide_html = "".join(
        f'<figure class="slide{" is-on" if i == 0 else ""}" data-caption="{e(p["name"])}: {e(cap.split(":")[0])}">'
        f'{screen_img(src, cap or p["name"], "", "eager" if i == 0 else "lazy")}</figure>'
        for i, (p, src, cap) in enumerate(slides)
    )
    first_caption = f"{slides[0][0]['name']}: {slides[0][2].split(':')[0]}" if slides else ""

    rows = []
    for p in projects:
        shots = "".join(
            f'<li>{screen_img(f"projects/{p["slug"]}/{s["src"]}", s.get("caption", ""))}</li>'
            for s in p.get("screens", [])[:4]
        )
        feats = "".join(f"<li>{e(f)}</li>" for f in p.get("features", [])[:6])
        summary = "".join(f"<p>{e(par)}</p>" for par in p.get("summary", [])[:1])
        rows.append(f"""<article class="proj" style="--accent:{e(p['accent'])}">
  <header class="proj-head">
    <h3 class="proj-name"><a href="projects/{e(p['slug'])}/">{e(p['name'])}</a></h3>
    <p class="proj-meta">{status_line(p)}</p>
  </header>
  <p class="proj-tagline">{e(p['tagline'])}</p>
  <ul class="strip">{shots}</ul>
  <div class="proj-body">
    <div class="proj-summary">{summary}
      <p class="actions"><a class="btn" href="projects/{e(p['slug'])}/">See every screen</a><a class="btn btn-quiet" href="{e(repo_link(site, p['folder']))}">Build guide on GitHub</a></p>
    </div>
    <ul class="ticks">{feats}</ul>
  </div>
</article>""")

    body = f"""<header class="hero" id="main">
  <div class="wrap">
    <h1 class="mark" aria-label="CrowPanel"><span>Crow</span><span>Panel</span></h1>
    <div class="hero-grid">
      <div class="hero-copy">
        <p class="lede">Little screens for a Home Assistant house.</p>
        <p>Open firmware for the Elecrow CrowPanel, a 2.8-inch ESP32 touch display small enough to sit on a shelf or a desk. Each project turns it into one thing done well, with the polish of a poster rather than a dashboard.</p>
        <nav class="hero-nav" aria-label="Sections"><a href="#projects">Projects</a><a href="#roadmap">Roadmap</a><a href="#hardware">Hardware</a><a href="{e(site['repo'])}">GitHub</a></nav>
      </div>
      <div class="device-wrap">
        <div class="device" role="region" aria-roledescription="slideshow" aria-label="Screens from the projects">
          <div class="screen">{slide_html}</div>
          <span class="device-led" aria-hidden="true"></span>
        </div>
        <p class="device-caption" aria-live="polite">{e(first_caption)}</p>
        <p class="device-note">Enlarged pixel for pixel. The real screen is 320 by 240.</p>
      </div>
    </div>
  </div>
</header>

<main>
<section class="section" id="projects" aria-labelledby="projects-h">
  <div class="wrap">
    <h2 class="sec-h" id="projects-h">Projects</h2>
    {"".join(rows) if rows else '<p>No projects yet.</p>'}
  </div>
</section>

<section class="section section-road" id="roadmap" aria-labelledby="roadmap-h">
  <div class="wrap">
    <h2 class="sec-h" id="roadmap-h">Roadmap</h2>
    <p class="sec-intro">What is being built, what comes next, and the panels that are still ideas.</p>
    <div class="road">{render_roadmap(projects, ideas)}</div>
  </div>
</section>

<section class="section" id="hardware" aria-labelledby="hardware-h">
  <div class="wrap hw">
    <h2 class="sec-h" id="hardware-h">Hardware</h2>
    <dl class="spec">
      <div><dt>Board</dt><dd>Elecrow CrowPanel 2.8" (the basic ESP32 model)</dd></div>
      <div><dt>Chip</dt><dd>ESP32-D0WDQ6, 4 MB flash, no PSRAM</dd></div>
      <div><dt>Screen</dt><dd>ILI9341, 320 by 240, 16-bit colour</dd></div>
      <div><dt>Touch</dt><dd>Resistive, XPT2046</dd></div>
      <div><dt>Power and flashing</dt><dd>USB, with PlatformIO</dd></div>
    </dl>
    <div class="add">
      <h3>Add a project</h3>
      <ol>
        <li>Make a folder at the top of the repository with its own <code>platformio.ini</code> and <code>src/</code>.</li>
        <li>Add <code>showcase/project.json</code> and a few 320 by 240 screenshots next to it.</li>
        <li>Push to <code>main</code>. The site rebuilds and the project shows up here, with its own page and its plans on the roadmap.</li>
      </ol>
    </div>
  </div>
</section>
</main>
<script src="assets/site.js" defer></script>"""
    return page(site, site["title"], site["description"], body, "", site["url"] + "/")


def render_project(site, p):
    screens = "".join(
        f'<figure class="shot">{screen_img(s["src"], s.get("caption", ""), "x2")}<figcaption>{e(s.get("caption", ""))}</figcaption></figure>'
        for s in p.get("screens", [])
    )
    summary = "".join(f"<p>{e(par)}</p>" for par in p.get("summary", []))
    feats = "".join(f"<li>{e(f)}</li>" for f in p.get("features", []))
    needs = "".join(f"<li>{e(n)}</li>" for n in p.get("needs", []))
    whens = {w: label for w, label, _ in WHENS}
    plans = "".join(
        f'<li><span class="plan-when">{e(whens.get(pl.get("when", "later"), "Later"))}</span><h4>{e(pl["title"])}</h4><p>{e(pl.get("detail", ""))}</p></li>'
        for pl in p.get("plans", [])
    )
    body = f"""<header class="p-hero" id="main" style="--accent:{e(p['accent'])}">
  <div class="wrap">
    <p class="crumb"><a href="../../">CrowPanel</a></p>
    <h1 class="p-name">{e(p['name'])}</h1>
    <p class="proj-tagline">{e(p['tagline'])}</p>
    <p class="proj-meta">{status_line(p)}</p>
  </div>
</header>
<main style="--accent:{e(p['accent'])}">
  <section class="section">
    <div class="wrap p-grid">
      <div class="p-copy">{summary}
        <p class="actions"><a class="btn" href="{e(repo_link(site, p['folder']))}">Build guide on GitHub</a></p>
      </div>
      <div>
        {"<h2 class='p-h'>What it does</h2><ul class='ticks'>" + feats + "</ul>" if feats else ""}
        {"<h2 class='p-h'>What you need</h2><ul class='plain'>" + needs + "</ul>" if needs else ""}
      </div>
    </div>
  </section>
  <section class="section section-shots" aria-labelledby="screens-h">
    <div class="wrap">
      <h2 class="sec-h" id="screens-h">Screens</h2>
      <p class="sec-intro">Drawn by the firmware's own code and enlarged pixel for pixel. The real screen is 320 by 240.</p>
      <div class="shots">{screens}</div>
    </div>
  </section>
  {f'''<section class="section" aria-labelledby="plans-h"><div class="wrap"><h2 class="sec-h" id="plans-h">Plans</h2><ol class="plans">{plans}</ol></div></section>''' if plans else ""}
</main>"""
    return page(site, p["name"], p["tagline"], body, "../../", f"{site['url']}/projects/{p['slug']}/")


def main():
    site = json.loads((SITE / "site.json").read_text())
    ideas = json.loads((SITE / "roadmap.json").read_text()).get("ideas", [])
    projects = load_projects()

    if OUT.exists():
        shutil.rmtree(OUT)
    shutil.copytree(SITE / "assets", OUT / "assets")
    (OUT / "index.html").write_text(render_home(site, projects, ideas))
    for p in projects:
        dest = OUT / "projects" / p["slug"]
        dest.mkdir(parents=True)
        for s in p.get("screens", []):
            shutil.copy2(p["showcase"] / s["src"], dest / s["src"])
        (dest / "index.html").write_text(render_project(site, p))
    host = site["url"].split("://", 1)[-1].strip("/")
    (OUT / "CNAME").write_text(host + "\n")
    (OUT / ".nojekyll").write_text("")
    print(f"Built {len(projects)} project(s) into {OUT}")


if __name__ == "__main__":
    main()
