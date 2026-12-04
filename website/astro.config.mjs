// @ts-check
import fs from 'node:fs';
import { defineConfig } from 'astro/config';
import starlight from '@astrojs/starlight';

// Written by scripts/sync-projects.mjs, which runs before every dev and build.
const { projects } = JSON.parse(fs.readFileSync(new URL('./src/data/projects.json', import.meta.url), 'utf8'));
const badge = { shipped: undefined, building: { text: 'Building', variant: 'caution' }, planned: { text: 'Planned', variant: 'note' } };

export default defineConfig({
	site: 'https://crowpanel.getmanythings.com',
	integrations: [
		starlight({
			title: 'CrowPanel',
			description: 'Open firmware for the Elecrow CrowPanel 2.8" ESP32 touch display, built around Home Assistant.',
			logo: { src: './src/assets/logo.svg' },
			favicon: '/favicon.svg',
			social: [{ icon: 'github', label: 'GitHub', href: 'https://github.com/vishalchaudhary/CrowPanel' }],
			editLink: { baseUrl: 'https://github.com/vishalchaudhary/CrowPanel/edit/main/website/' },
			customCss: ['@fontsource-variable/inter', './src/styles/custom.css'],
			lastUpdated: false,
			sidebar: [
				{ label: 'Start here', items: ['getting-started', 'home-assistant', 'hardware'] },
				{
					label: 'Projects',
					items: projects.map((p) => ({
						label: p.name,
						items: [
							{ label: 'Overview', link: `/projects/${p.slug}/`, badge: badge[p.status] },
							{ label: 'Build guide', link: `/projects/${p.slug}/build/` },
						],
					})),
				},
				{ label: 'Roadmap', link: '/roadmap/' },
				{ label: 'Add a project', link: '/add-a-project/' },
			],
		}),
	],
});
