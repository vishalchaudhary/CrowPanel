"""Constants for the CrowPanel integration."""

DOMAIN = "crowpanel"

CONF_KEY = "key"  # the panel's API key, from pairing
CONF_DEVICE_ID = "device_id"
CONF_USER_ID = "user_id"  # the Home Assistant user the panels sign in as
CONF_REFRESH_TOKEN_ID = "refresh_token_id"

USER_NAME = "CrowPanel"

PANEL_URL = "crowpanel"
PANEL_ELEMENT = "crowpanel-panel"
STATIC_URL = "/crowpanel_static"

DESIGNS = ["Theatrical", "Marquee", "Editorial"]

# Projects a panel can run. Only Now Playing exists today; switching projects
# needs over-the-air updates (phase 3 of the plan), so others are listed as
# coming later.
PROJECTS = [{"slug": "now-playing", "name": "Now Playing", "available": True}]
