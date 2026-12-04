"""Talks to a CrowPanel over its local HTTP API."""

from __future__ import annotations

from typing import Any

import aiohttp

TIMEOUT = aiohttp.ClientTimeout(total=10)


class CrowPanelError(Exception):
    """The panel couldn't be reached or refused the request."""

    def __init__(self, message: str, status: int | None = None) -> None:
        super().__init__(message)
        self.status = status


class CrowPanelApi:
    """A CrowPanel at host:port, optionally with the key it gave us when paired."""

    def __init__(self, session: aiohttp.ClientSession, host: str, port: int = 80, key: str | None = None) -> None:
        self._session = session
        self._base = f"http://{host}:{port}"
        self.key = key

    async def _request(self, method: str, path: str, body: dict[str, Any] | None = None) -> dict[str, Any]:
        headers = {"Authorization": f"Bearer {self.key}"} if self.key else {}
        try:
            async with self._session.request(
                method, self._base + path, json=body, headers=headers, timeout=TIMEOUT
            ) as resp:
                data = await resp.json(content_type=None)
                if resp.status >= 400:
                    raise CrowPanelError(str((data or {}).get("error", resp.status)), resp.status)
                return data or {}
        except (aiohttp.ClientError, TimeoutError, ValueError) as err:
            raise CrowPanelError(str(err) or type(err).__name__) from err

    async def info(self) -> dict[str, Any]:
        return await self._request("GET", "/api/info")

    async def pair_start(self) -> dict[str, Any]:
        return await self._request("POST", "/api/pair/start")

    async def pair_finish(self, code: str) -> dict[str, Any]:
        return await self._request("POST", "/api/pair/finish", {"code": code})

    async def settings(self) -> dict[str, Any]:
        return await self._request("GET", "/api/settings")

    async def set_settings(self, **values: Any) -> None:
        await self._request("POST", "/api/settings", values)

    async def unpair(self) -> None:
        await self._request("POST", "/api/unpair")
