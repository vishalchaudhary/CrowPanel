// The CrowPanel page in Home Assistant's sidebar: every paired panel, and what
// it runs and shows. Plain web component, no build step.
const esc = (s) =>
  String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);

class CrowPanelPanel extends HTMLElement {
  constructor() {
    super();
    this.attachShadow({ mode: "open" });
    this._data = null;
    this._error = "";
    this._loaded = false;
  }

  set hass(hass) {
    const first = !this._hass;
    this._hass = hass;
    if (first) this._load();
  }

  set narrow(narrow) {
    this._narrow = narrow;
    const menu = this.shadowRoot.querySelector("ha-menu-button");
    if (menu) menu.narrow = narrow;
  }

  set panel(_) {}

  async _load() {
    try {
      this._data = await this._hass.callWS({ type: "crowpanel/panels" });
      this._error = "";
    } catch (err) {
      this._error = err.message || String(err);
    }
    this._render();
  }

  _players() {
    return Object.values(this._hass.states)
      .filter((s) => s.entity_id.startsWith("media_player."))
      .map((s) => ({ id: s.entity_id, name: s.attributes.friendly_name || s.entity_id, state: s.state }))
      .sort((a, b) => a.name.localeCompare(b.name));
  }

  // The player's name and area, as the panel prints them.
  _names(entityId) {
    const h = this._hass;
    const state = h.states[entityId];
    const name = state?.attributes.friendly_name || entityId;
    const ent = h.entities?.[entityId];
    const areaId = ent?.area_id || (ent?.device_id && h.devices?.[ent.device_id]?.area_id);
    const area = areaId && h.areas?.[areaId]?.name;
    return { name, room: area || name };
  }

  _notify(message) {
    this.dispatchEvent(new CustomEvent("hass-notification", { detail: { message }, bubbles: true, composed: true }));
  }

  _go(path) {
    history.pushState(null, "", path);
    window.dispatchEvent(new CustomEvent("location-changed"));
  }

  _card(p, designs, projects, players) {
    const s = p.settings || {};
    const chosen = s.player === "auto" ? "auto" : s.player || s.entity || "";
    const playerOptions = [
      `<option value="auto" ${chosen === "auto" ? "selected" : ""}>Follow whatever is playing</option>`,
      ...players.map(
        (m) => `<option value="${esc(m.id)}" ${m.id === chosen ? "selected" : ""}>${esc(m.name)} (${esc(m.state)})</option>`,
      ),
    ];
    if (chosen && chosen !== "auto" && !players.some((m) => m.id === chosen))
      playerOptions.push(`<option value="${esc(chosen)}" selected>${esc(chosen)} (not found)</option>`);
    const project = p.info?.project || "now-playing";
    const disabled = p.online ? "" : "disabled";
    return `
      <section class="card" data-entry="${esc(p.entry_id)}">
        <header>
          <div>
            <h2>${esc(p.title)}</h2>
            <p class="meta">
              <span class="dot ${p.online ? "on" : "off"}"></span>${p.online ? "Online" : "Offline"}
              · <a href="http://${esc(p.host)}/" target="_blank" rel="noreferrer">${esc(p.host)}</a>
              ${p.info?.version ? `· firmware ${esc(p.info.version)}` : ""}
            </p>
          </div>
        </header>
        ${p.online ? "" : `<p class="warn">Can't reach this panel right now${p.error ? ` (${esc(p.error)})` : ""}. Settings can be changed once it's back.</p>`}
        <label>Project
          <select name="project" ${disabled}>
            ${projects
              .map((pr) => `<option value="${esc(pr.slug)}" ${pr.slug === project ? "selected" : ""} ${pr.available ? "" : "disabled"}>${esc(pr.name)}</option>`)
              .join("")}
          </select>
          <small>More projects, installed over Wi-Fi, are on the way.</small>
        </label>
        <label>Media player
          <select name="player" ${disabled}>${playerOptions.join("")}</select>
        </label>
        <label>Design
          <select name="design" ${disabled}>
            ${designs.map((d, i) => `<option value="${i}" ${i === s.design ? "selected" : ""}>${esc(d)}</option>`).join("")}
          </select>
        </label>
        <div class="row">
          <label>Player name<input name="player_name" maxlength="40" value="${esc(s.player_name)}" ${disabled}></label>
          <label>Room name<input name="room_name" maxlength="40" value="${esc(s.room_name)}" ${disabled}></label>
        </div>
        <small>Printed on the screen. Picking a player fills them in from Home Assistant.</small>
        <div class="actions">
          <button class="primary" name="save" ${disabled}>Save</button>
          <button name="device">Device page</button>
        </div>
      </section>`;
  }

  _render() {
    const d = this._data;
    const players = this._hass ? this._players() : [];
    let body;
    if (this._error) body = `<p class="warn">Couldn't load the panels: ${esc(this._error)}</p>`;
    else if (!d) body = `<p class="meta">Loading…</p>`;
    else if (!d.panels.length)
      body = `<section class="card empty"><h2>No panels yet</h2><p>Install a project on your CrowPanel from
        <a href="https://crowpanel.getmanythings.com" target="_blank" rel="noreferrer">crowpanel.getmanythings.com</a>,
        then add it here. Home Assistant usually finds it on its own.</p></section>`;
    else body = d.panels.map((p) => this._card(p, d.designs, d.projects, players)).join("");

    this.shadowRoot.innerHTML = `
      <style>
        :host { display: block; min-height: 100%; background: var(--primary-background-color); color: var(--primary-text-color); font-family: var(--paper-font-body1_-_font-family, Roboto, sans-serif); }
        .toolbar { display: flex; align-items: center; gap: 8px; height: var(--header-height, 56px); padding: 0 12px; background: var(--app-header-background-color, var(--primary-color)); color: var(--app-header-text-color, #fff); }
        .toolbar h1 { flex: 1; margin: 0; font-size: 20px; font-weight: 400; }
        .toolbar button { background: transparent; color: inherit; border: 1px solid currentColor; }
        main { max-width: 720px; margin: 0 auto; padding: 16px; display: grid; gap: 16px; }
        .card { background: var(--card-background-color); border-radius: var(--ha-card-border-radius, 12px); box-shadow: var(--ha-card-box-shadow, none); border: 1px solid var(--divider-color); padding: 16px 20px 20px; display: grid; gap: 12px; }
        h2 { margin: 0; font-size: 20px; font-weight: 500; }
        .meta, small { color: var(--secondary-text-color); font-size: 14px; margin: 4px 0 0; }
        a { color: var(--primary-color); }
        .dot { display: inline-block; width: 8px; height: 8px; border-radius: 50%; margin-right: 6px; }
        .dot.on { background: var(--success-color, #43a047); } .dot.off { background: var(--error-color, #db4437); }
        label { display: grid; gap: 4px; font-size: 14px; font-weight: 500; }
        select, input { font: inherit; font-weight: 400; padding: 8px 10px; border-radius: 6px; border: 1px solid var(--divider-color); background: var(--input-fill-color, var(--secondary-background-color)); color: var(--primary-text-color); }
        .row { display: grid; grid-template-columns: 1fr 1fr; gap: 12px; }
        .actions { display: flex; gap: 8px; margin-top: 4px; }
        button { font: inherit; font-weight: 500; padding: 8px 16px; border-radius: 18px; border: 1px solid var(--divider-color); background: transparent; color: var(--primary-color); cursor: pointer; }
        button.primary { background: var(--primary-color); color: var(--text-primary-color, #fff); border-color: var(--primary-color); }
        button:disabled { opacity: 0.5; cursor: default; }
        .warn { color: var(--error-color, #db4437); margin: 0; }
        @media (max-width: 520px) { .row { grid-template-columns: 1fr; } }
      </style>
      <div class="toolbar">
        <ha-menu-button></ha-menu-button>
        <h1>CrowPanel</h1>
        <button name="add">Add a panel</button>
      </div>
      <main>${body}</main>`;

    const menu = this.shadowRoot.querySelector("ha-menu-button");
    if (menu) {
      menu.hass = this._hass;
      menu.narrow = this._narrow;
    }
    this.shadowRoot.querySelector("[name=add]").onclick = () => this._go("/config/integrations/dashboard/add?domain=crowpanel");
    for (const card of this.shadowRoot.querySelectorAll(".card[data-entry]")) this._wire(card);
  }

  _wire(card) {
    const entryId = card.dataset.entry;
    const panel = this._data.panels.find((p) => p.entry_id === entryId);
    const field = (n) => card.querySelector(`[name=${n}]`);
    field("player").onchange = (e) => {
      if (e.target.value === "auto") return;
      const { name, room } = this._names(e.target.value);
      field("player_name").value = name;
      field("room_name").value = room;
    };
    field("device").onclick = async () => {
      const devices = await this._hass.callWS({ type: "config/device_registry/list" });
      const device = devices.find((d) => d.config_entries.includes(entryId));
      this._go(device ? `/config/devices/device/${device.id}` : "/config/integrations/integration/crowpanel");
    };
    field("save").onclick = async (e) => {
      const player = field("player").value;
      const settings = {
        design: Number(field("design").value),
        player_name: field("player_name").value.trim(),
        room_name: field("room_name").value.trim(),
        ...(player === "auto" ? { player: "auto" } : { entity: player, player: "" }),
      };
      e.target.disabled = true;
      try {
        await this._hass.callWS({ type: "crowpanel/save", entry_id: entryId, settings });
        this._notify(`Saved. ${panel.title} updates in a moment.`);
        await this._load();
      } catch (err) {
        this._notify(err.message || "Couldn't save");
        e.target.disabled = false;
      }
    };
  }
}

customElements.define("crowpanel-panel", CrowPanelPanel);
