"""Websocket commands behind the CrowPanel sidebar page."""

from __future__ import annotations

import asyncio
from typing import Any

import voluptuous as vol

from homeassistant.components import websocket_api
from homeassistant.core import HomeAssistant, callback

from .api import CrowPanelError
from .catalog import InstallError, async_get_catalog, async_install
from .const import CONF_DEVICE_ID, DESIGNS, DOMAIN, SITE_URL


@callback
def async_register_websocket(hass: HomeAssistant) -> None:
    websocket_api.async_register_command(hass, ws_panels)
    websocket_api.async_register_command(hass, ws_save)
    websocket_api.async_register_command(hass, ws_install)


async def _describe(entry) -> dict[str, Any]:
    api = entry.runtime_data.api
    panel: dict[str, Any] = {
        "entry_id": entry.entry_id,
        "title": entry.title,
        "host": entry.data["host"],
        "device_id": entry.data[CONF_DEVICE_ID],
        "online": False,
    }
    try:
        info, settings = await asyncio.gather(api.info(), api.settings())
    except CrowPanelError as err:
        panel["error"] = str(err)
        return panel
    panel.update(online=True, info=info, settings=settings)
    return panel


@websocket_api.websocket_command({vol.Required("type"): "crowpanel/panels"})
@websocket_api.require_admin
@websocket_api.async_response
async def ws_panels(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Every paired panel, with what it shows now."""
    entries = [e for e in hass.config_entries.async_loaded_entries(DOMAIN)]
    panels = await asyncio.gather(*(_describe(e) for e in entries))
    catalog = await async_get_catalog(hass)
    connection.send_result(
        msg["id"],
        {
            "panels": list(panels),
            "designs": DESIGNS,
            "projects": list(catalog.values()),
            "site": SITE_URL,
        },
    )


@websocket_api.websocket_command(
    {
        vol.Required("type"): "crowpanel/save",
        vol.Required("entry_id"): str,
        vol.Required("settings"): {
            vol.Optional("entity"): vol.All(str, vol.Match(r"^media_player\.[a-z0-9_]+$")),
            vol.Optional("player"): vol.Any("", "auto", vol.Match(r"^media_player\.[a-z0-9_]+$")),
            vol.Optional("room_name"): vol.All(str, vol.Length(max=40)),
            vol.Optional("player_name"): vol.All(str, vol.Length(max=40)),
            vol.Optional("design"): vol.All(int, vol.Range(min=0, max=len(DESIGNS) - 1)),
        },
    }
)
@websocket_api.require_admin
@websocket_api.async_response
async def ws_save(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Send new settings to one panel."""
    entry = _loaded_entry(hass, msg["entry_id"])
    if entry is None:
        connection.send_error(msg["id"], "not_found", "No such CrowPanel")
        return
    try:
        await entry.runtime_data.api.set_settings(**msg["settings"])
    except CrowPanelError as err:
        connection.send_error(msg["id"], "panel_unreachable", f"The panel didn't take it: {err}")
        return
    connection.send_result(msg["id"], {})


def _loaded_entry(hass: HomeAssistant, entry_id: str):
    entry = hass.config_entries.async_get_entry(entry_id)
    if entry is None or entry.domain != DOMAIN or not hasattr(entry, "runtime_data"):
        return None
    return entry


@websocket_api.websocket_command(
    {
        vol.Required("type"): "crowpanel/install",
        vol.Required("entry_id"): str,
        vol.Required("project"): vol.Match(r"^[a-z0-9-]+$"),
    }
)
@websocket_api.require_admin
@websocket_api.async_response
async def ws_install(hass: HomeAssistant, connection: websocket_api.ActiveConnection, msg: dict[str, Any]) -> None:
    """Installs a project's latest firmware on one panel over Wi-Fi: an update, or a switch to another project."""
    entry = _loaded_entry(hass, msg["entry_id"])
    if entry is None:
        connection.send_error(msg["id"], "not_found", "No such CrowPanel")
        return
    try:
        version = await async_install(hass, entry.runtime_data.api, msg["project"])
    except InstallError as err:
        connection.send_error(msg["id"], "install_failed", str(err))
        return
    await entry.runtime_data.coordinator.async_refresh()
    connection.send_result(msg["id"], {"version": version})
