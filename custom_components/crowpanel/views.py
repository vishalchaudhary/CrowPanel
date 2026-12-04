"""An HTTP endpoint the panels read with their own token.

Panels sign in as the non-admin CrowPanel user, which can't render templates,
so without this they would have to read every entity to find the media
players (seconds on an ESP32). This lists only the players, in the same
line format the firmware already parses for its template.
"""

from __future__ import annotations

from aiohttp import web

from homeassistant.components.http import HomeAssistantView
from homeassistant.core import callback
from homeassistant.helpers import area_registry as ar, device_registry as dr, entity_registry as er
from homeassistant.helpers.http import KEY_HASS


def _clean(value: object) -> str:
    return str(value or "").replace("|", "/").replace("\n", " ")


class CrowPanelPlayersView(HomeAssistantView):
    """GET /api/crowpanel/players: entity_id|name|state|app|area, one per line."""

    url = "/api/crowpanel/players"
    name = "api:crowpanel:players"
    requires_auth = True

    @callback
    def get(self, request: web.Request) -> web.Response:
        hass = request.app[KEY_HASS]
        entities, devices, areas = er.async_get(hass), dr.async_get(hass), ar.async_get(hass)
        lines = []
        for state in hass.states.async_all("media_player"):
            area_id = None
            if entry := entities.async_get(state.entity_id):
                area_id = entry.area_id
                if not area_id and entry.device_id and (device := devices.async_get(entry.device_id)):
                    area_id = device.area_id
            area = areas.async_get_area(area_id) if area_id else None
            fields = (state.entity_id, state.name, state.state, state.attributes.get("app_name"), area.name if area else "")
            lines.append("|".join(_clean(f) for f in fields))
        return web.Response(text="".join(line + "\n" for line in lines), content_type="text/plain")
