"""Pairing, the sidebar page's commands, and removal."""

import json

from homeassistant import config_entries
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo
from ipaddress import ip_address

from custom_components.crowpanel.const import CONF_KEY, CONF_REFRESH_TOKEN_ID, CONF_USER_ID, DOMAIN, PANEL_URL

from .conftest import BASE, DEVICE_ID, HOST, KEY


def _calls(mock, method, path):
    return [c for c in mock.mock_calls if c[0] == method and str(c[1]).endswith(path)]


async def _pair(hass, panel):
    """Walks the manual flow; returns the created entry."""
    hass.states.async_set("media_player.tv", "playing", {"friendly_name": "Den TV"})
    result = await hass.config_entries.flow.async_init(DOMAIN, context={"source": config_entries.SOURCE_USER})
    assert result["step_id"] == "user"
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"host": HOST})
    assert result["step_id"] == "pair"
    assert _calls(panel, "POST", "/api/pair/start")

    panel.post(f"{BASE}/api/pair/finish", status=403, json={"error": "wrong_code"})
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"code": "000000"})
    assert result["errors"] == {"code": "wrong_code"}

    panel.clear_requests()
    panel.get(f"{BASE}/api/info", json={"id": DEVICE_ID, "version": "2.2.0"})
    panel.post(f"{BASE}/api/pair/finish", json={"key": KEY, "id": DEVICE_ID})
    panel.post(f"{BASE}/api/settings", json={})
    panel.get(f"{BASE}/api/settings", json={"entity": "media_player.tv", "player": "", "design": 0})
    panel.post(f"{BASE}/api/unpair", json={})
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"code": "123 456"})
    assert result["step_id"] == "player"
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"player": "media_player.tv"})
    assert result["type"] is FlowResultType.CREATE_ENTRY
    await hass.async_block_till_done()
    return result["result"]


async def test_pair_creates_user_and_sends_settings(hass, local_url, panel):
    entry = await _pair(hass, panel)
    assert entry.unique_id == DEVICE_ID
    assert entry.data[CONF_KEY] == KEY

    sent = _calls(panel, "POST", "/api/settings")[0][2]
    assert sent["ha_url"] == "http://192.0.2.2:8123"
    assert sent["entity"] == "media_player.tv"
    assert sent["player_name"] == "Den TV"
    assert sent["ha_token"]

    user = await hass.auth.async_get_user(entry.data[CONF_USER_ID])
    assert user.system_generated and not user.is_admin and user.local_only
    refresh = hass.auth.async_get_refresh_token(entry.data[CONF_REFRESH_TOKEN_ID])
    assert refresh.user.id == user.id
    # The token the panel got is a working access token for that user.
    assert hass.auth.async_validate_access_token(sent["ha_token"]).id == refresh.id

    assert PANEL_URL in hass.data["frontend_panels"]


async def test_sidebar_commands(hass, local_url, panel, hass_ws_client):
    entry = await _pair(hass, panel)
    ws = await hass_ws_client(hass)
    await ws.send_json({"id": 1, "type": "crowpanel/panels"})
    msg = await ws.receive_json()
    assert msg["success"], msg
    (p,) = msg["result"]["panels"]
    assert p["online"] and p["entry_id"] == entry.entry_id
    assert msg["result"]["designs"] == ["Theatrical", "Marquee", "Editorial"]

    panel.clear_requests()
    panel.post(f"{BASE}/api/settings", json={})
    await ws.send_json(
        {"id": 2, "type": "crowpanel/save", "entry_id": entry.entry_id, "settings": {"player": "auto", "design": 2}}
    )
    msg = await ws.receive_json()
    assert msg["success"], msg
    assert _calls(panel, "POST", "/api/settings")[0][2] == {"player": "auto", "design": 2}
    headers = _calls(panel, "POST", "/api/settings")[0][3]
    assert headers["Authorization"] == f"Bearer {KEY}"

    await ws.send_json(
        {"id": 3, "type": "crowpanel/save", "entry_id": entry.entry_id, "settings": {"player": "not a player"}}
    )
    assert not (await ws.receive_json())["success"]


async def test_remove_unpairs_and_cleans_up(hass, local_url, panel):
    entry = await _pair(hass, panel)
    user_id = entry.data[CONF_USER_ID]
    await hass.config_entries.async_remove(entry.entry_id)
    await hass.async_block_till_done()
    assert _calls(panel, "POST", "/api/unpair")
    assert await hass.auth.async_get_user(user_id) is None
    assert PANEL_URL not in hass.data["frontend_panels"]


async def test_zeroconf_discovery(hass, local_url, panel):
    info = ZeroconfServiceInfo(
        ip_address=ip_address(HOST), ip_addresses=[ip_address(HOST)], port=80, hostname="crowpanel.local.",
        type="_crowpanel._tcp.local.", name="crowpanel._crowpanel._tcp.local.",
        properties={"id": DEVICE_ID, "version": "2.2.0"},
    )
    result = await hass.config_entries.flow.async_init(DOMAIN, context={"source": config_entries.SOURCE_ZEROCONF}, data=info)
    assert result["step_id"] == "confirm"
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {})
    assert result["step_id"] == "pair"
