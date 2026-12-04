"""The Home Assistant user and tokens that paired panels sign in with.

Each panel gets its own token for one shared, non-admin system user, so
nobody has to create or paste a long-lived token. Removing a panel revokes its
token; removing the last one removes the user.
"""

from __future__ import annotations

from datetime import timedelta

from homeassistant.auth.const import GROUP_ID_USER
from homeassistant.auth.models import User
from homeassistant.core import HomeAssistant

from .const import USER_NAME

TOKEN_LIFETIME = timedelta(days=3650)  # like a long-lived access token


async def _panel_user(hass: HomeAssistant, user_id: str | None) -> User:
    if user_id and (user := await hass.auth.async_get_user(user_id)):
        return user
    for user in await hass.auth.async_get_users():
        if user.system_generated and user.name == USER_NAME:
            return user
    return await hass.auth.async_create_system_user(USER_NAME, group_ids=[GROUP_ID_USER], local_only=True)


async def async_create_panel_token(hass: HomeAssistant, user_id: str | None) -> tuple[str, str, str]:
    """Return (user_id, refresh_token_id, access_token) for a new panel."""
    user = await _panel_user(hass, user_id)
    refresh = await hass.auth.async_create_refresh_token(user, access_token_expiration=TOKEN_LIFETIME)
    return user.id, refresh.id, hass.auth.async_create_access_token(refresh)


async def async_revoke_panel_token(hass: HomeAssistant, user_id: str | None, refresh_token_id: str | None, last: bool) -> None:
    """Revoke a panel's token, and remove the user when no panel is left."""
    if refresh_token_id and (refresh := hass.auth.async_get_refresh_token(refresh_token_id)):
        hass.auth.async_remove_refresh_token(refresh)
    if last and user_id and (user := await hass.auth.async_get_user(user_id)) and user.system_generated:
        await hass.auth.async_remove_user(user)
