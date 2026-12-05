"""Adds a CrowPanel: find it, pair with the code on its screen, pick a player."""

from __future__ import annotations

from typing import Any

import voluptuous as vol

from homeassistant.config_entries import ConfigFlow, ConfigFlowResult
from homeassistant.const import CONF_HOST, CONF_PORT
from homeassistant.helpers import area_registry as ar, device_registry as dr, entity_registry as er
from homeassistant.helpers.aiohttp_client import async_get_clientsession
from homeassistant.helpers.network import NoURLAvailableError, get_url
from homeassistant.helpers.selector import EntitySelector, EntitySelectorConfig
from homeassistant.helpers.service_info.zeroconf import ZeroconfServiceInfo

from .api import CrowPanelApi, CrowPanelError
from .auth import async_create_panel_token, async_revoke_panel_token
from .const import CONF_DEVICE_ID, CONF_KEY, CONF_REFRESH_TOKEN_ID, CONF_USER_ID, DOMAIN


def player_names(hass, entity_id: str) -> tuple[str, str]:
    """The player's friendly name and its area (or the name again), for the screen."""
    state = hass.states.get(entity_id)
    name = state.name if state else entity_id
    area_id = None
    if entry := er.async_get(hass).async_get(entity_id):
        area_id = entry.area_id
        if not area_id and entry.device_id and (device := dr.async_get(hass).async_get(entry.device_id)):
            area_id = device.area_id
    area = ar.async_get(hass).async_get_area(area_id) if area_id else None
    return name, area.name if area else name


class CrowPanelConfigFlow(ConfigFlow, domain=DOMAIN):
    """Pairs a CrowPanel with Home Assistant."""

    VERSION = 1

    def __init__(self) -> None:
        self._host = ""
        self._port = 80
        self._id = ""
        self._key = ""

    def _api(self, key: str | None = None) -> CrowPanelApi:
        return CrowPanelApi(async_get_clientsession(self.hass), self._host, self._port, key)

    async def async_step_user(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Added by hand: a panel that's already running, or a new one to set up from this browser."""
        return self.async_show_menu(step_id="user", menu_options=["manual", "install"])

    async def async_step_install(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """A new panel: the CrowPanel sidebar page flashes it over USB, then pairs it."""
        from . import async_register_frontend  # noqa: PLC0415

        await async_register_frontend(self.hass)
        return self.async_abort(reason="use_sidebar")

    async def async_step_manual(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Ask for the panel's address."""
        errors: dict[str, str] = {}
        if user_input is not None:
            self._host = user_input[CONF_HOST].strip().removeprefix("http://").rstrip("/")
            try:
                info = await self._api().info()
            except CrowPanelError:
                errors["base"] = "cannot_connect"
            else:
                return await self._found(info)
        return self.async_show_form(
            step_id="manual",
            data_schema=vol.Schema({vol.Required(CONF_HOST, default=self._host or "crowpanel.local"): str}),
            errors=errors,
        )

    async def async_step_zeroconf(self, discovery_info: ZeroconfServiceInfo) -> ConfigFlowResult:
        """Found on the network."""
        self._host = discovery_info.host
        self._port = discovery_info.port or 80
        device_id = discovery_info.properties.get("id")
        if not device_id:
            return self.async_abort(reason="not_crowpanel")
        await self.async_set_unique_id(device_id)
        self._abort_if_unique_id_configured(updates={CONF_HOST: self._host, CONF_PORT: self._port})
        self._id = device_id
        self.context["title_placeholders"] = {"name": f"CrowPanel {device_id[-4:].upper()}"}
        return await self.async_step_confirm()

    async def _found(self, info: dict[str, Any]) -> ConfigFlowResult:
        self._id = info["id"]
        await self.async_set_unique_id(self._id)
        self._abort_if_unique_id_configured(updates={CONF_HOST: self._host, CONF_PORT: self._port})
        return await self.async_step_pair()

    async def async_step_confirm(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        if user_input is not None:
            return await self.async_step_pair()
        return self.async_show_form(step_id="confirm", description_placeholders={"host": self._host})

    async def async_step_pair(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """The panel shows a code; the person types it here."""
        errors: dict[str, str] = {}
        if user_input is not None:
            try:
                result = await self._api().pair_finish(str(user_input["code"]).replace(" ", ""))
            except CrowPanelError as err:
                if err.status == 403:
                    errors["code"] = "wrong_code"
                elif err.status == 410:
                    errors["code"] = "code_expired"
                    user_input = None  # show a new code
                else:
                    return self.async_abort(reason="cannot_connect")
            else:
                self._key = result["key"]
                return await self.async_step_player()
        if user_input is None:
            try:
                await self._api().pair_start()
            except CrowPanelError as err:
                return self.async_abort(reason="already_paired" if err.status == 409 else "cannot_connect")
        return self.async_show_form(
            step_id="pair", data_schema=vol.Schema({vol.Required("code"): str}), errors=errors
        )

    async def async_step_player(self, user_input: dict[str, Any] | None = None) -> ConfigFlowResult:
        """Which media player the panel shows first; the CrowPanel page changes it later."""
        errors: dict[str, str] = {}
        if user_input is not None:
            entity_id = user_input["player"]
            try:
                ha_url = get_url(self.hass, allow_external=False, allow_cloud=False, prefer_external=False)
            except NoURLAvailableError:
                return self.async_abort(reason="no_url")
            existing = self.hass.config_entries.async_entries(DOMAIN)
            user_id, refresh_id, token = await async_create_panel_token(
                self.hass, existing[0].data.get(CONF_USER_ID) if existing else None
            )
            name, room = player_names(self.hass, entity_id)
            try:
                await self._api(self._key).set_settings(
                    ha_url=ha_url, ha_token=token, entity=entity_id, player="", player_name=name, room_name=room
                )
            except CrowPanelError:
                await async_revoke_panel_token(self.hass, user_id, refresh_id, last=not existing)
                errors["base"] = "cannot_connect"
            else:
                return self.async_create_entry(
                    title=f"CrowPanel {room}" if room else "CrowPanel",
                    data={
                        CONF_HOST: self._host,
                        CONF_PORT: self._port,
                        CONF_KEY: self._key,
                        CONF_DEVICE_ID: self._id,
                        CONF_USER_ID: user_id,
                        CONF_REFRESH_TOKEN_ID: refresh_id,
                    },
                )
        return self.async_show_form(
            step_id="player",
            data_schema=vol.Schema(
                {vol.Required("player"): EntitySelector(EntitySelectorConfig(domain="media_player"))}
            ),
            errors=errors,
        )
