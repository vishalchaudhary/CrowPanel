"""The firmware catalog on the CrowPanel site, and installing from it.

The site publishes catalog.json: every project with firmware, its version, its
web installer manifest and the app image that over-the-air updates send. An
update and a project switch are the same thing here: Home Assistant downloads
the image, checks it, and uploads it to the panel's /api/ota with the panel's
key. The panel checks it again before it boots it.
"""

from __future__ import annotations

import asyncio
import hashlib
import logging
import time
from typing import Any

import aiohttp

from homeassistant.core import HomeAssistant
from homeassistant.helpers.aiohttp_client import async_get_clientsession

from .api import CrowPanelApi, CrowPanelError
from .const import CATALOG_URL, DOMAIN

_LOGGER = logging.getLogger(__name__)

CATALOG_MAX_AGE = 6 * 3600
DOWNLOAD_TIMEOUT = aiohttp.ClientTimeout(total=120)
MAX_IMAGE = 0x1C0000  # an app slot in partitions.csv
RESTART_WAIT = 90  # seconds for the panel to come back on the new firmware
PAUSE = 3  # between looks while it restarts


class InstallError(Exception):
    """The firmware couldn't be installed; the message says why, for people."""


def _store(hass: HomeAssistant) -> dict[str, Any]:
    return hass.data.setdefault(DOMAIN, {})


async def async_get_catalog(hass: HomeAssistant, *, force: bool = False) -> dict[str, dict[str, Any]]:
    """Projects by slug, with absolute URLs. Cached; the last good copy is kept if the site is unreachable."""
    store = _store(hass)
    cached = store.get("catalog")
    if cached is not None and not force and time.monotonic() - store.get("catalog_at", 0) < CATALOG_MAX_AGE:
        return cached
    base = CATALOG_URL.rsplit("/", 1)[0] + "/"
    try:
        async with async_get_clientsession(hass).get(CATALOG_URL, timeout=aiohttp.ClientTimeout(total=15)) as resp:
            resp.raise_for_status()
            data = await resp.json(content_type=None)
        projects = {}
        for p in data.get("projects", []):
            if not isinstance(p, dict) or not p.get("slug") or not p.get("version") or not p.get("ota"):
                continue
            projects[p["slug"]] = {
                "slug": p["slug"],
                "name": p.get("name", p["slug"]),
                "tagline": p.get("tagline", ""),
                "version": p["version"],
                "manifest_url": base + p["manifest"] if p.get("manifest") else None,
                "ota_url": base + p["ota"]["path"],
                "md5": p["ota"]["md5"].lower(),
                "size": int(p["ota"]["size"]),
            }
    except (aiohttp.ClientError, TimeoutError, ValueError, KeyError, TypeError, AttributeError) as err:
        _LOGGER.debug("CrowPanel catalog unavailable: %s", err)
        store["catalog_at"] = time.monotonic() - CATALOG_MAX_AGE + 600  # try again in 10 minutes
        return cached or {}
    store["catalog"] = projects
    store["catalog_at"] = time.monotonic()
    return projects


async def async_install(hass: HomeAssistant, api: CrowPanelApi, slug: str) -> str:
    """Puts the latest firmware of project `slug` on the panel. Returns the version it runs afterwards."""
    locks: dict[str, asyncio.Lock] = _store(hass).setdefault("install_locks", {})
    lock = locks.setdefault(api.base, asyncio.Lock())
    if lock.locked():
        raise InstallError("An install on this panel is already running.")
    async with lock:
        try:
            info = await api.info()
        except CrowPanelError as err:
            raise InstallError(f"Can't reach the panel: {err}") from err
        if not info.get("ota"):
            raise InstallError(
                "This panel's firmware can't take updates over Wi-Fi yet. Install once over USB from the "
                "CrowPanel page in the sidebar; after that, updates come over Wi-Fi."
            )
        project = (await async_get_catalog(hass, force=True)).get(slug)
        if project is None:
            raise InstallError(f"No firmware for {slug} on the CrowPanel site right now.")
        try:
            async with async_get_clientsession(hass).get(project["ota_url"], timeout=DOWNLOAD_TIMEOUT) as resp:
                resp.raise_for_status()
                image = await resp.read()
        except (aiohttp.ClientError, TimeoutError) as err:
            raise InstallError(f"Couldn't download the firmware: {err}") from err
        md5 = hashlib.md5(image).hexdigest()
        if len(image) != project["size"] or md5 != project["md5"] or len(image) > MAX_IMAGE or image[:1] != b"\xe9":
            raise InstallError("The downloaded firmware didn't match the catalog; nothing was installed.")
        try:
            await api.upload_firmware(image, md5, f"{slug}-{project['version']}.bin")
        except CrowPanelError as err:
            raise InstallError(f"The panel didn't take the firmware: {err}") from err
        # The panel restarts into the new firmware; wait until it answers again.
        deadline = time.monotonic() + RESTART_WAIT
        await asyncio.sleep(PAUSE * 2)
        while time.monotonic() < deadline:
            try:
                info = await api.info()
            except CrowPanelError:
                await asyncio.sleep(PAUSE)
                continue
            return str(info.get("version", ""))
        raise InstallError("The firmware was sent, but the panel hasn't come back yet. Check it's powered.")
