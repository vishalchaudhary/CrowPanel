"""CrowPanel: installs, pairs and manages Elecrow CrowPanel displays from a sidebar page.

The panel keeps reading Home Assistant itself; this integration gives it an
address and its own token, sends the settings people choose on the CrowPanel
page (player, design, names), and installs firmware: updates and other
projects, over Wi-Fi.
"""

from __future__ import annotations

from dataclasses import dataclass
from datetime import timedelta
import logging
from pathlib import Path
from typing import Any

from homeassistant.components import frontend, panel_custom
from homeassistant.components.http import StaticPathConfig
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST, CONF_PORT, Platform
from homeassistant.core import HomeAssistant
from homeassistant.helpers import config_validation as cv, device_registry as dr
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.typing import ConfigType
from homeassistant.helpers.update_coordinator import DataUpdateCoordinator, UpdateFailed

from .api import CrowPanelApi, CrowPanelError
from .auth import async_revoke_panel_token
from .catalog import async_get_catalog
from .const import (
    CONF_DEVICE_ID,
    CONF_KEY,
    CONF_REFRESH_TOKEN_ID,
    CONF_USER_ID,
    DOMAIN,
    PANEL_ELEMENT,
    PANEL_URL,
    STATIC_URL,
)
from .views import CrowPanelPlayersView
from .websocket import async_register_websocket

_LOGGER = logging.getLogger(__name__)

CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)
PLATFORMS = [Platform.UPDATE]
VERSION = "0.2.2"


class CrowPanelCoordinator(DataUpdateCoordinator[dict[str, Any]]):
    """What the panel runs (/api/info) and the newest firmware for it."""

    def __init__(self, hass: HomeAssistant, entry: ConfigEntry, api: CrowPanelApi) -> None:
        super().__init__(
            hass, _LOGGER, config_entry=entry, name=f"CrowPanel {entry.title}", update_interval=timedelta(minutes=15)
        )
        self.api = api

    async def _async_update_data(self) -> dict[str, Any]:
        try:
            info = await self.api.info()
        except CrowPanelError as err:
            raise UpdateFailed(f"Can't reach the panel: {err}") from err
        return {"info": info, "catalog": await async_get_catalog(self.hass)}


@dataclass
class CrowPanelData:
    api: CrowPanelApi
    coordinator: CrowPanelCoordinator


type CrowPanelConfigEntry = ConfigEntry[CrowPanelData]


async def async_register_frontend(hass: HomeAssistant) -> None:
    """Serves the page, the commands behind it, and puts CrowPanel in the sidebar (admins only).

    Runs from async_setup, and also from the "set up a new panel" option of the
    config flow, where the integration isn't set up yet (no panels paired).
    """
    store = hass.data.setdefault(DOMAIN, {})
    if not store.get("api"):
        store["api"] = True
        async_register_websocket(hass)
        hass.http.register_view(CrowPanelPlayersView())
    if not store.get("static"):
        store["static"] = True
        await hass.http.async_register_static_paths(
            [StaticPathConfig(STATIC_URL, str(Path(__file__).parent / "frontend"), cache_headers=False)]
        )
    if PANEL_URL not in hass.data.get(frontend.DATA_PANELS, {}):
        await panel_custom.async_register_panel(
            hass,
            frontend_url_path=PANEL_URL,
            webcomponent_name=PANEL_ELEMENT,
            sidebar_title="CrowPanel",
            sidebar_icon="mdi:tablet-dashboard",
            module_url=f"{STATIC_URL}/crowpanel-panel.js?v={VERSION}",
            require_admin=True,
        )


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    store = hass.data.setdefault(DOMAIN, {})
    if not store.get("api"):
        store["api"] = True
        async_register_websocket(hass)
        hass.http.register_view(CrowPanelPlayersView())
    return True


async def async_setup_entry(hass: HomeAssistant, entry: CrowPanelConfigEntry) -> bool:
    api = CrowPanelApi(
        async_get_clientsession(hass), entry.data[CONF_HOST], entry.data.get(CONF_PORT, 80), entry.data[CONF_KEY]
    )
    coordinator = CrowPanelCoordinator(hass, entry, api)
    # Not first_refresh: a panel that is off still gets its card on the page.
    await coordinator.async_refresh()
    entry.runtime_data = CrowPanelData(api, coordinator)
    info = (coordinator.data or {}).get("info", {})
    dr.async_get(hass).async_get_or_create(
        config_entry_id=entry.entry_id,
        identifiers={(DOMAIN, entry.data[CONF_DEVICE_ID])},
        manufacturer="Elecrow",
        model='CrowPanel 2.8"',
        name=entry.title,
        sw_version=info.get("version"),
        configuration_url=f"http://{entry.data[CONF_HOST]}/",
    )
    await async_register_frontend(hass)
    await hass.config_entries.async_forward_entry_setups(entry, PLATFORMS)
    return True


async def async_unload_entry(hass: HomeAssistant, entry: CrowPanelConfigEntry) -> bool:
    if not await hass.config_entries.async_unload_platforms(entry, PLATFORMS):
        return False
    others = [e for e in hass.config_entries.async_loaded_entries(DOMAIN) if e.entry_id != entry.entry_id]
    if not others:
        frontend.async_remove_panel(hass, PANEL_URL, warn_if_unknown=False)
    return True


async def async_remove_entry(hass: HomeAssistant, entry: ConfigEntry) -> None:
    """Removed from Home Assistant: unlock the panel and revoke its token."""
    api = CrowPanelApi(
        async_get_clientsession(hass), entry.data[CONF_HOST], entry.data.get(CONF_PORT, 80), entry.data[CONF_KEY]
    )
    try:
        await api.unpair()
    except CrowPanelError:
        pass  # offline: reinstall with erase from the web installer to unlock it
    others = [e for e in hass.config_entries.async_entries(DOMAIN) if e.entry_id != entry.entry_id]
    await async_revoke_panel_token(
        hass, entry.data.get(CONF_USER_ID), entry.data.get(CONF_REFRESH_TOKEN_ID), last=not others
    )
