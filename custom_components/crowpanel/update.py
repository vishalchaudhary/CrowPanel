"""Firmware updates for a CrowPanel, from the catalog on the CrowPanel site."""

from __future__ import annotations

from typing import Any

from homeassistant.components.update import UpdateEntity, UpdateEntityFeature
from homeassistant.core import HomeAssistant
from homeassistant.exceptions import HomeAssistantError
from homeassistant.helpers.device_registry import DeviceInfo
from homeassistant.helpers.entity_platform import AddConfigEntryEntitiesCallback
from homeassistant.helpers.update_coordinator import CoordinatorEntity

from . import CrowPanelConfigEntry, CrowPanelCoordinator
from .catalog import InstallError, async_install
from .const import CONF_DEVICE_ID, DOMAIN, SITE_URL


async def async_setup_entry(
    hass: HomeAssistant, entry: CrowPanelConfigEntry, async_add_entities: AddConfigEntryEntitiesCallback
) -> None:
    async_add_entities([CrowPanelFirmware(entry.runtime_data.coordinator, entry.data[CONF_DEVICE_ID])])


class CrowPanelFirmware(CoordinatorEntity[CrowPanelCoordinator], UpdateEntity):
    """The firmware the panel runs, and the newest one for its project."""

    _attr_has_entity_name = True
    _attr_translation_key = "firmware"
    _attr_title = "CrowPanel firmware"

    def __init__(self, coordinator: CrowPanelCoordinator, device_id: str) -> None:
        super().__init__(coordinator)
        self._attr_unique_id = f"{device_id}_firmware"
        self._attr_device_info = DeviceInfo(identifiers={(DOMAIN, device_id)})
        self._installing = False

    @property
    def _info(self) -> dict[str, Any]:
        return (self.coordinator.data or {}).get("info", {})

    @property
    def _project(self) -> dict[str, Any] | None:
        catalog = (self.coordinator.data or {}).get("catalog", {})
        return catalog.get(self._info.get("project", "now-playing"))

    @property
    def supported_features(self) -> UpdateEntityFeature:
        # Firmware from before over-the-air updates needs one USB install first.
        return UpdateEntityFeature.INSTALL if self._info.get("ota") else UpdateEntityFeature(0)

    @property
    def installed_version(self) -> str | None:
        return self._info.get("version")

    @property
    def latest_version(self) -> str | None:
        project = self._project
        return project["version"] if project else self.installed_version

    @property
    def in_progress(self) -> bool:
        return self._installing

    @property
    def release_url(self) -> str | None:
        project = self._project
        return f"{SITE_URL}/projects/{project['slug']}/" if project else None

    @property
    def release_summary(self) -> str | None:
        if self._info and not self._info.get("ota"):
            return "Install this version once over USB from the CrowPanel page; later updates come over Wi-Fi."
        return None

    async def async_install(self, version: str | None, backup: bool, **kwargs: Any) -> None:
        project = self._project
        if project is None:
            raise HomeAssistantError("No firmware for this panel's project in the catalog right now.")
        self._installing = True
        self.async_write_ha_state()
        try:
            await async_install(self.hass, self.coordinator.api, project["slug"])
        except InstallError as err:
            raise HomeAssistantError(str(err)) from err
        finally:
            self._installing = False
            await self.coordinator.async_refresh()
