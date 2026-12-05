// Collects every panel project into the site before Astro builds it.
//
// A project is any top-level folder of the repository with showcase/project.json.
// For each one this writes:
//   src/content/docs/projects/<slug>/index.mdx   overview page (from the manifest)
//   src/content/docs/projects/<slug>/build.md    build guide (the folder's README.md)
//   public/projects/<slug>/*.png                 the screenshots listed in the manifest
//   public/firmware/<slug>/manifest.json         web installer manifest, for projects with "firmware"
//   public/firmware/catalog.json                 what Home Assistant offers as updates and projects
// and src/data/projects.json, which the home page, roadmap and sidebar read.
// All of these are generated, so they are gitignored. The firmware images
// themselves (public/firmware/<slug>/*.bin) come from
// .github/scripts/build-firmware.sh, which CI runs before this.
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const site = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const repo = path.resolve(site, '..');
const STATUSES = ['shipped', 'building', 'planned'];

const fail = (msg) => {
	console.error(`sync-projects: ${msg}`);
	process.exit(1);
};

const reset = (dir) => {
	fs.rmSync(dir, { recursive: true, force: true });
	fs.mkdirSync(dir, { recursive: true });
};

const projects = [];
const catalog = []; // public/firmware/catalog.json, read by the Home Assistant integration
for (const entry of fs.readdirSync(repo, { withFileTypes: true })) {
	if (!entry.isDirectory() || entry.name.startsWith('.') || entry.name === 'website') continue;
	const manifest = path.join(repo, entry.name, 'showcase', 'project.json');
	if (!fs.existsSync(manifest)) continue;
	let p;
	try {
		p = JSON.parse(fs.readFileSync(manifest, 'utf8'));
	} catch (err) {
		fail(`${entry.name}/showcase/project.json is not valid JSON: ${err.message}`);
	}
	for (const key of ['slug', 'name', 'tagline', 'status']) {
		if (!p[key]) fail(`${entry.name}/showcase/project.json needs "${key}"`);
	}
	if (!/^[a-z0-9-]+$/.test(p.slug)) fail(`${entry.name}: slug may only use a-z, 0-9 and -`);
	if (!STATUSES.includes(p.status)) fail(`${entry.name}: status must be one of ${STATUSES.join(', ')}`);
	for (const s of p.screens ?? []) {
		if (!fs.existsSync(path.join(repo, entry.name, 'showcase', s.src))) {
			fail(`${entry.name}: screenshot ${s.src} is missing`);
		}
	}
	projects.push({ order: 99, screens: [], features: [], needs: [], plans: [], summary: [], ...p, folder: entry.name });
}
if (new Set(projects.map((p) => p.slug)).size !== projects.length) fail('two projects share a slug');
projects.sort((a, b) => a.order - b.order || a.name.localeCompare(b.name));

const docs = path.join(site, 'src', 'content', 'docs', 'projects');
const media = path.join(site, 'public', 'projects');
reset(docs);
reset(media);

const yaml = (s) => JSON.stringify(String(s));
const statusLabel = { shipped: 'Shipped', building: 'Building', planned: 'Planned' };
const statusVariant = { shipped: 'success', building: 'caution', planned: 'note' };

for (const p of projects) {
	const out = path.join(docs, p.slug);
	fs.mkdirSync(out, { recursive: true });
	fs.mkdirSync(path.join(media, p.slug), { recursive: true });
	for (const s of p.screens) {
		fs.copyFileSync(path.join(repo, p.folder, 'showcase', s.src), path.join(media, p.slug, s.src));
	}

	fs.writeFileSync(
		path.join(out, 'index.mdx'),
		`---
title: ${yaml(p.name)}
description: ${yaml(p.tagline)}
sidebar:
  label: Overview
  order: 0
tableOfContents: false
---
import ProjectOverview from '../../../../components/ProjectOverview.astro';

<ProjectOverview slug=${yaml(p.slug)} />
`,
	);

	const readme = path.join(repo, p.folder, 'README.md');
	if (fs.existsSync(readme)) {
		let body = fs.readFileSync(readme, 'utf8');
		body = body.replace(/^# .*\n+/, ''); // the page title comes from the front matter
		body = body.replace(/^!\[[^\]]*\]\(showcase\/[^)]*\)\n+/gm, ''); // screenshots are on the overview page
		body = body.replace(/\]\((?!https?:|#|\/)([^)]+)\)/g, (m, rel) => {
			const target = path.posix.normalize(path.posix.join(p.folder, rel));
			return `](https://github.com/vishalchaudhary/CrowPanel/tree/main/${target})`;
		});
		fs.writeFileSync(
			path.join(out, 'build.md'),
			`---
title: ${yaml(`Build ${p.name}`)}
description: ${yaml(`How to configure, build and flash ${p.name}.`)}
sidebar:
  label: Build guide
  order: 1
editUrl: https://github.com/vishalchaudhary/CrowPanel/edit/main/${p.folder}/README.md
---
${body}`,
		);
	}
	p.installable = false;
	if (p.firmware) {
		// ESP Web Tools manifest. The parts are flashed separately, not as one merged
		// image, so the stored Wi-Fi and settings (NVS, between them) survive an update.
		const dir = path.join(site, 'public', 'firmware', p.slug);
		const parts = [
			{ path: 'bootloader.bin', offset: 0x1000 },
			{ path: 'partitions.bin', offset: 0x8000 },
			{ path: 'boot_app0.bin', offset: 0xe000 },
			{ path: 'firmware.bin', offset: 0x10000 },
		];
		for (const key of ['version', 'env', 'chip']) {
			if (!p.firmware[key]) fail(`${p.folder}: "firmware" needs "${key}"`);
		}
		if (parts.every((part) => fs.existsSync(path.join(dir, part.path)))) {
			fs.writeFileSync(
				path.join(dir, 'manifest.json'),
				JSON.stringify(
					{
						name: `CrowPanel ${p.name}`,
						version: p.firmware.version,
						new_install_prompt_erase: true,
						builds: [{ chipFamily: p.firmware.chip, parts }],
					},
					null,
					2,
				),
			);
			p.installable = true;
			// Over-the-air updates send only the app image; the flash layout stays.
			const image = fs.readFileSync(path.join(dir, 'firmware.bin'));
			catalog.push({
				slug: p.slug,
				name: p.name,
				tagline: p.tagline,
				version: p.firmware.version,
				manifest: `${p.slug}/manifest.json`,
				ota: { path: `${p.slug}/firmware.bin`, size: image.length, md5: crypto.createHash('md5').update(image).digest('hex') },
			});
		} else {
			console.warn(`sync-projects: no firmware images for ${p.slug} in public/firmware/${p.slug}; the install button is hidden`);
		}
	}
	p.statusLabel = statusLabel[p.status];
	p.statusVariant = statusVariant[p.status];
}

const roadmap = JSON.parse(fs.readFileSync(path.join(site, 'roadmap.json'), 'utf8'));
fs.mkdirSync(path.join(site, 'src', 'data'), { recursive: true });
fs.writeFileSync(
	path.join(site, 'src', 'data', 'projects.json'),
	JSON.stringify({ projects, ideas: roadmap.ideas ?? [] }, null, 2),
);
if (catalog.length) {
	fs.writeFileSync(
		path.join(site, 'public', 'firmware', 'catalog.json'),
		JSON.stringify({ version: 1, projects: catalog }, null, 2),
	);
}
console.log(`sync-projects: ${projects.length} project(s), ${catalog.length} with firmware`);
