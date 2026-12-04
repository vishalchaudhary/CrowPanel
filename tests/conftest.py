"""Shared fixtures: custom integrations on, and a fake panel's API."""

import hashlib
from unittest.mock import patch

import pytest

from homeassistant.core_config import async_process_ha_core_config

HOST = "192.0.2.10"
BASE = f"http://{HOST}:80"
DEVICE_ID = "a1b2c3d4e5f6"
KEY = "0123456789abcdef0123456789abcdef"
SITE = "https://crowpanel.getmanythings.com/firmware"
IMAGE = b"\xe9" + bytes(4095)  # an ESP32 app image starts with 0xE9


@pytest.fixture(autouse=True)
def auto_enable_custom_integrations(enable_custom_integrations):
    yield


@pytest.fixture
async def local_url(hass):
    await async_process_ha_core_config(hass, {"internal_url": "http://192.0.2.2:8123"})


def mock_site(aioclient_mock):
    """The CrowPanel site: a catalog with Now Playing 2.4.0, and its image."""
    aioclient_mock.get(
        f"{SITE}/catalog.json",
        json={"version": 1, "projects": [{
            "slug": "now-playing", "name": "Now Playing", "tagline": "t", "version": "2.4.0",
            "manifest": "now-playing/manifest.json",
            "ota": {"path": "now-playing/firmware.bin", "size": len(IMAGE), "md5": hashlib.md5(IMAGE).hexdigest()},
        }]},
    )
    aioclient_mock.get(f"{SITE}/now-playing/firmware.bin", content=IMAGE)


@pytest.fixture
def panel(aioclient_mock):
    """A paired-able panel at HOST. Returns the mock, so tests can read the calls."""
    aioclient_mock.get(
        f"{BASE}/api/info", json={"id": DEVICE_ID, "project": "now-playing", "version": "2.3.0", "paired": False, "ota": True}
    )
    mock_site(aioclient_mock)
    aioclient_mock.post(f"{BASE}/api/pair/start", json={"expires_in": 120})
    aioclient_mock.post(f"{BASE}/api/settings", json={})
    aioclient_mock.get(
        f"{BASE}/api/settings",
        json={"ha_url": "http://192.0.2.2:8123", "token_set": True, "entity": "media_player.tv", "player": "",
              "room_name": "Den", "player_name": "TV", "design": 1, "showing": "media_player.tv"},
    )
    aioclient_mock.post(f"{BASE}/api/unpair", json={})
    return aioclient_mock


@pytest.fixture(autouse=True)
def no_waiting():
    with patch("custom_components.crowpanel.catalog.PAUSE", 0):
        yield
