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

SITE_URL = "https://crowpanel.getmanythings.com"
# Every project with firmware, its latest version and where its images are;
# written by website/scripts/sync-projects.mjs when the site is built.
CATALOG_URL = f"{SITE_URL}/firmware/catalog.json"
