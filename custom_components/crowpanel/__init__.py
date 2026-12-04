"""CrowPanel: pairs Elecrow CrowPanel displays and manages them from a sidebar page.

The panel keeps reading Home Assistant itself; this integration gives it an
address and its own token, and sends the settings people choose on the
CrowPanel page (player, design, names, project).
"""

from __future__ import annotations

from pathlib import Path

from homeassistant.components import frontend, panel_custom
from homeassistant.components.http import StaticPathConfig
from homeassistant.config_entries import ConfigEntry
from homeassistant.const import CONF_HOST, CONF_PORT
from homeassistant.core import HomeAssistant
from homeassistant.helpers import config_validation as cv, device_registry as dr
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.typing import ConfigType

from .api import CrowPanelApi, CrowPanelError
from .auth import async_revoke_panel_token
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
from .websocket import async_register_websocket

CONFIG_SCHEMA = cv.config_entry_only_config_schema(DOMAIN)

type CrowPanelConfigEntry = ConfigEntry[CrowPanelApi]

VERSION = "0.1.0"


async def async_setup(hass: HomeAssistant, config: ConfigType) -> bool:
    await hass.http.async_register_static_paths(
        [StaticPathConfig(STATIC_URL, str(Path(__file__).parent / "frontend"), cache_headers=False)]
    )
    async_register_websocket(hass)
    return True


async def async_setup_entry(hass: HomeAssistant, entry: CrowPanelConfigEntry) -> bool:
    api = CrowPanelApi(
        async_get_clientsession(hass), entry.data[CONF_HOST], entry.data.get(CONF_PORT, 80), entry.data[CONF_KEY]
    )
    entry.runtime_data = api
    sw_version = None
    try:
        sw_version = (await api.info()).get("version")
    except CrowPanelError:
        pass  # the panel may be off; the sidebar page shows it as offline
    dr.async_get(hass).async_get_or_create(
        config_entry_id=entry.entry_id,
        identifiers={(DOMAIN, entry.data[CONF_DEVICE_ID])},
        manufacturer="Elecrow",
        model='CrowPanel 2.8"',
        name=entry.title,
        sw_version=sw_version,
        configuration_url=f"http://{entry.data[CONF_HOST]}/",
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
    return True


async def async_unload_entry(hass: HomeAssistant, entry: CrowPanelConfigEntry) -> bool:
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
