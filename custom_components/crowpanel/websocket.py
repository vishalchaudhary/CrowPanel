"""Websocket commands behind the CrowPanel sidebar page."""

from __future__ import annotations

import asyncio
from typing import Any

import voluptuous as vol

from homeassistant.components import websocket_api
from homeassistant.core import HomeAssistant, callback

from .api import CrowPanelError
from .const import CONF_DEVICE_ID, DESIGNS, DOMAIN, PROJECTS


@callback
def async_register_websocket(hass: HomeAssistant) -> None:
    websocket_api.async_register_command(hass, ws_panels)
    websocket_api.async_register_command(hass, ws_save)


async def _describe(entry) -> dict[str, Any]:
    api = entry.runtime_data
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
    connection.send_result(msg["id"], {"panels": list(panels), "designs": DESIGNS, "projects": PROJECTS})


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
    entry = hass.config_entries.async_get_entry(msg["entry_id"])
    if entry is None or entry.domain != DOMAIN or not hasattr(entry, "runtime_data"):
        connection.send_error(msg["id"], "not_found", "No such CrowPanel")
        return
    try:
        await entry.runtime_data.set_settings(**msg["settings"])
    except CrowPanelError as err:
        connection.send_error(msg["id"], "panel_unreachable", f"The panel didn't take it: {err}")
        return
    connection.send_result(msg["id"], {})
