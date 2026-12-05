"""Pairing, the sidebar page's commands, and removal."""

import hashlib
import json

from homeassistant import config_entries
from homeassistant.data_entry_flow import FlowResultType
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo
from ipaddress import ip_address

from custom_components.crowpanel.const import CONF_KEY, CONF_REFRESH_TOKEN_ID, CONF_USER_ID, DOMAIN, PANEL_URL

from .conftest import BASE, DEVICE_ID, HOST, IMAGE, KEY, SITE, mock_site


def _calls(mock, method, path):
    return [c for c in mock.mock_calls if c[0] == method and str(c[1]).endswith(path)]


async def _pair(hass, panel):
    """Walks the manual flow; returns the created entry."""
    hass.states.async_set("media_player.tv", "playing", {"friendly_name": "Den TV"})
    result = await hass.config_entries.flow.async_init(DOMAIN, context={"source": config_entries.SOURCE_USER})
    assert result["type"] is FlowResultType.MENU
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"next_step_id": "manual"})
    assert result["step_id"] == "manual"
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"host": HOST})
    assert result["step_id"] == "pair"
    assert _calls(panel, "POST", "/api/pair/start")

    panel.post(f"{BASE}/api/pair/finish", status=403, json={"error": "wrong_code"})
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"code": "000000"})
    assert result["errors"] == {"code": "wrong_code"}

    panel.clear_requests()
    mock_site(panel)
    panel.get(f"{BASE}/api/info", json={"id": DEVICE_ID, "project": "now-playing", "version": "2.3.0", "ota": True})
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


async def test_install_option_opens_the_sidebar(hass):
    result = await hass.config_entries.flow.async_init(DOMAIN, context={"source": config_entries.SOURCE_USER})
    result = await hass.config_entries.flow.async_configure(result["flow_id"], {"next_step_id": "install"})
    assert result["type"] is FlowResultType.ABORT and result["reason"] == "use_sidebar"
    assert PANEL_URL in hass.data["frontend_panels"]


async def test_update_entity_and_install(hass, local_url, panel, hass_ws_client):
    await _pair(hass, panel)
    state = hass.states.get("update.crowpanel_den_tv_firmware")
    assert state is not None, [s.entity_id for s in hass.states.async_all("update")]
    assert state.state == "on"
    assert state.attributes["installed_version"] == "2.3.0"
    assert state.attributes["latest_version"] == "2.4.0"

    panel.post(f"{BASE}/api/ota", json={"restarting": True})
    await hass.services.async_call("update", "install", {"entity_id": state.entity_id}, blocking=True)
    (call,) = _calls(panel, "POST", "/api/ota")
    headers = call[3]
    assert headers["Authorization"] == f"Bearer {KEY}"
    assert headers["X-MD5"] == hashlib.md5(IMAGE).hexdigest()


async def test_install_refuses_old_firmware(hass, local_url, panel, hass_ws_client):
    entry = await _pair(hass, panel)
    panel.clear_requests()
    panel.get(f"{BASE}/api/info", json={"id": DEVICE_ID, "project": "now-playing", "version": "2.2.0"})
    panel.get(f"{SITE}/catalog.json", json={"projects": []})
    ws = await hass_ws_client(hass)
    await ws.send_json({"id": 1, "type": "crowpanel/install", "entry_id": entry.entry_id, "project": "now-playing"})
    msg = await ws.receive_json()
    assert not msg["success"] and msg["error"]["code"] == "install_failed"
    assert "USB" in msg["error"]["message"]
    assert not _calls(panel, "POST", "/api/ota")


async def test_players_endpoint_for_the_panel_token(hass, local_url, panel, hass_client_no_auth):
    await _pair(hass, panel)
    token = _calls(panel, "POST", "/api/settings")[0][2]["ha_token"]
    hass.states.async_set("media_player.den", "playing", {"friendly_name": "Den | TV", "app_name": "Plex"})
    client = await hass_client_no_auth()
    resp = await client.get("/api/crowpanel/players", headers={"Authorization": f"Bearer {token}"})
    assert resp.status == 200
    lines = (await resp.text()).splitlines()
    assert "media_player.den|Den / TV|playing|Plex|" in lines
    assert (await client.get("/api/crowpanel/players")).status == 401


async def test_sidebar_works_before_any_panel(hass, hass_ws_client, aioclient_mock):
    """Set up a new panel from this browser: the page must load with no panels paired yet."""
    from .conftest import mock_site

    mock_site(aioclient_mock)
    result = await hass.config_entries.flow.async_init(DOMAIN, context={"source": config_entries.SOURCE_USER})
    await hass.config_entries.flow.async_configure(result["flow_id"], {"next_step_id": "install"})
    ws = await hass_ws_client(hass)
    await ws.send_json({"id": 1, "type": "crowpanel/panels"})
    msg = await ws.receive_json()
    assert msg["success"], msg
    assert msg["result"]["panels"] == []
    assert msg["result"]["projects"][0]["manifest_url"].endswith("now-playing/manifest.json")
