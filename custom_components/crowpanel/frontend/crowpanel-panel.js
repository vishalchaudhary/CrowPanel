// The CrowPanel page in Home Assistant's sidebar: set up new panels over USB,
// pair the ones found on the network, and choose what each paired panel runs
// and shows. Plain web component, no build step.

// ESP Web Tools (the installer WLED and ESPHome use), pinned. It is loaded only
// when the browser can talk to USB, the first time the page needs it.
const ESP_WEB_TOOLS = "https://unpkg.com/esp-web-tools@10.5.2/dist/web/install-button.js?module";

const ABORTS = {
  already_configured: "This panel is already added.",
  already_paired: "This panel is paired with another Home Assistant. Remove it there, or reinstall it with erase.",
  cannot_connect: "Couldn't reach the panel. Check it's on and on the same network.",
  no_url: "Home Assistant doesn't know its own local address. Set it under Settings > System > Network.",
};

// "2.10.0" > "2.9.1"
const newer = (a, b) => {
  const pa = String(a).split(".").map(Number), pb = String(b).split(".").map(Number);
  for (let i = 0; i < Math.max(pa.length, pb.length); i++) {
    if ((pa[i] || 0) !== (pb[i] || 0)) return (pa[i] || 0) > (pb[i] || 0);
  }
  return false;
};

const esc = (s) =>
  String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);

class CrowPanelPanel extends HTMLElement {
  constructor() {
    super();
    this.attachShadow({ mode: "open" });
    this._data = null;
    this._error = "";
    this._found = [];       // panels Home Assistant discovered and hasn't paired yet
    this._pairing = null;   // { flowId, step, errors, busy, message } while pairing one
    this._installing = {};  // entry_id -> message, while firmware goes over Wi-Fi
  }

  connectedCallback() {
    this._timer = setInterval(() => this._refreshFound(), 5000);
  }

  disconnectedCallback() {
    clearInterval(this._timer);
  }

  set hass(hass) {
    const first = !this._hass;
    this._hass = hass;
    if (first) {
      this._load();
      this._refreshFound();
    }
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

  // Discovered, not yet paired: the zeroconf flows Home Assistant has open.
  async _refreshFound() {
    if (!this._hass || this._pairing) return;
    try {
      const flows = await this._hass.callWS({ type: "config_entries/flow/progress" });
      const found = flows
        .filter((f) => f.handler === "crowpanel" && f.context?.source === "zeroconf")
        .map((f) => ({ flowId: f.flow_id, name: f.context?.title_placeholders?.name || "CrowPanel" }));
      if (JSON.stringify(found) !== JSON.stringify(this._found)) {
        const paired = found.length < this._found.length;
        this._found = found;
        this._renderFound();
        if (paired) this._load();
      }
    } catch (_) {
      // not fatal: the page still works without discovery
    }
  }

  async _flow(data) {
    const p = this._pairing;
    p.busy = true;
    this._renderFound();
    try {
      const r = await this._hass.callApi("POST", `config/config_entries/flow/${p.flowId}`, data);
      p.busy = false;
      if (r.type === "create_entry") {
        this._pairing = null;
        this._notify("Paired. The panel picks up its settings in a moment.");
        this._found = [];
        await this._load();
        this._refreshFound();
        return;
      }
      if (r.type === "abort") {
        p.step = "done";
        p.message = ABORTS[r.reason] || `Stopped: ${r.reason}`;
      } else {
        p.step = r.step_id;
        p.errors = r.errors || {};
      }
    } catch (err) {
      p.busy = false;
      p.step = "done";
      p.message = err.body?.message || err.message || "Pairing stopped.";
    }
    this._renderFound();
  }

  _foundHtml() {
    const p = this._pairing;
    if (!this._found.length && !p) return "";
    const errors = { wrong_code: "That code doesn't match the one on the panel.", code_expired: "That code expired. A new one is on the panel now.", cannot_connect: "Couldn't reach the panel." };
    const errorText = p && Object.values(p.errors || {}).map((e) => errors[e] || e).join(" ");
    let body;
    if (!p) {
      body = this._found
        .map((f) => `<div class="found"><span>${esc(f.name)}</span><button class="primary" data-flow="${esc(f.flowId)}">Pair</button></div>`)
        .join("");
    } else if (p.step === "pair") {
      body = `<p>The panel now shows a 6-digit code. It works for 2 minutes.</p>
        <label>Code<input name="code" inputmode="numeric" autocomplete="one-time-code" maxlength="7" ${p.busy ? "disabled" : ""}></label>
        ${errorText ? `<p class="warn">${esc(errorText)}</p>` : ""}
        <div class="actions"><button class="primary" name="next" ${p.busy ? "disabled" : ""}>Pair</button><button name="cancel">Cancel</button></div>`;
    } else if (p.step === "player") {
      const players = this._players();
      body = `<p>Which media player should it show first? You can change it below later.</p>
        <label>Media player<select name="player">${players.map((m) => `<option value="${esc(m.id)}">${esc(m.name)} (${esc(m.state)})</option>`).join("")}</select></label>
        ${errorText ? `<p class="warn">${esc(errorText)}</p>` : ""}
        <div class="actions"><button class="primary" name="next" ${p.busy ? "disabled" : ""}>Finish</button><button name="cancel">Cancel</button></div>`;
    } else if (p.step === "done") {
      body = `<p class="warn">${esc(p.message)}</p><div class="actions"><button name="cancel">OK</button></div>`;
    } else {
      body = `<p class="meta">Talking to the panel…</p>`;
    }
    return `<section class="card"><h2>Found on your network</h2>${body}</section>`;
  }

  _renderFound() {
    const slot = this.shadowRoot.querySelector("#found");
    if (!slot) return;
    slot.innerHTML = this._foundHtml();
    for (const b of slot.querySelectorAll("[data-flow]")) {
      b.onclick = () => {
        this._pairing = { flowId: b.dataset.flow, step: "confirm", errors: {} };
        this._flow({});  // confirm: the panel shows its code
      };
    }
    const next = slot.querySelector("[name=next]");
    if (next) {
      next.onclick = () => {
        const p = this._pairing;
        if (p.step === "pair") this._flow({ code: slot.querySelector("[name=code]").value.trim() });
        else if (p.step === "player") this._flow({ player: slot.querySelector("[name=player]").value });
      };
    }
    const cancel = slot.querySelector("[name=cancel]");
    if (cancel) {
      cancel.onclick = async () => {
        const p = this._pairing;
        this._pairing = null;
        if (p && p.step !== "done") {
          // Leave the panel discoverable: drop this attempt; the panel announces itself again.
          try { await this._hass.callApi("DELETE", `config/config_entries/flow/${p.flowId}`); } catch (_) {}
        }
        this._found = [];
        this._renderFound();
        this._refreshFound();
      };
    }
    slot.querySelector("[name=code]")?.focus();
  }

  // Set up a new panel: flash it over USB from this browser, like WLED's and
  // ESPHome's web installers. Web Serial needs Chrome or Edge on a computer,
  // and a secure page (HTTPS, or localhost).
  _installHtml(projects, site) {
    const installable = projects.filter((p) => p.manifest_url);
    const secure = window.isSecureContext;
    const serial = "serial" in navigator;
    let action;
    if (!installable.length) {
      action = `<p class="meta">Can't reach the firmware list on ${esc(site)} right now. Try again in a minute.</p>`;
    } else if (!secure) {
      action = `<p class="warn">Your browser only allows USB on secure pages, and this Home Assistant is open over plain
        http. Open it over https (your Home Assistant Cloud address works), or use the installer at
        <a href="${esc(site)}/getting-started/" target="_blank" rel="noreferrer">${esc(site.replace("https://", ""))}</a>,
        which does the same from any computer. Home Assistant finds the panel afterwards.</p>`;
    } else if (!serial) {
      action = `<p class="warn">This browser can't use USB. Open this page in Chrome or Edge on a computer, or use the installer at
        <a href="${esc(site)}/getting-started/" target="_blank" rel="noreferrer">${esc(site.replace("https://", ""))}</a>.</p>`;
    } else {
      action = `<label>Project<select name="install-project">
          ${installable.map((p) => `<option value="${esc(p.manifest_url)}">${esc(p.name)} ${esc(p.version)}</option>`).join("")}
        </select></label>
        <esp-web-install-button manifest="${esc(installable[0].manifest_url)}">
          <button slot="activate" class="primary">Install</button>
        </esp-web-install-button>`;
    }
    return `<section class="card">
        <h2>Set up a new panel</h2>
        <ol>
          <li>Plug the CrowPanel into this computer with a USB data cable.</li>
          <li>Select Install, pick its port, and enter your Wi-Fi when asked.</li>
          <li>It joins Wi-Fi and shows up under "Found on your network" here. Select Pair.</li>
        </ol>
        ${action}
        <small>Panels from before firmware 2.3 also need this once, to get updates over Wi-Fi.</small>
      </section>`;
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
    const current = projects.find((pr) => pr.slug === project);
    const ota = p.online && p.info?.ota;
    const busy = this._installing[p.entry_id];
    const update = ota && current && newer(current.version, p.info.version) ? current.version : "";
    const projectOptions = [...projects];
    if (!current) projectOptions.unshift({ slug: project, name: project });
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
        ${busy ? `<p class="meta"><b>${esc(busy)}</b></p>` : ""}
        <label>Project
          <select name="project" ${ota && !busy ? "" : "disabled"}>
            ${projectOptions.map((pr) => `<option value="${esc(pr.slug)}" ${pr.slug === project ? "selected" : ""}>${esc(pr.name)}</option>`).join("")}
          </select>
          <small>${
            !p.online ? ""
            : !ota ? "To switch projects or update over Wi-Fi, install once over USB with Set up a new panel below."
            : update ? `Firmware ${esc(update)} is available.`
            : "Switching installs the other project over Wi-Fi; it takes about a minute."
          }</small>
        </label>
        ${update && !busy ? `<div class="actions"><button name="update">Update to ${esc(update)}</button></div>` : ""}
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
    else
      body =
        d.panels.map((p) => this._card(p, d.designs, d.projects, players)).join("") +
        `<div id="found"></div>` +
        this._installHtml(d.projects, d.site);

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
        ol { margin: 0; padding-left: 20px; line-height: 1.6; }
        .found { display: flex; align-items: center; justify-content: space-between; gap: 12px; }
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
    this._renderFound();
    const button = this.shadowRoot.querySelector("esp-web-install-button");
    if (button) {
      if (!customElements.get("esp-web-install-button")) import(ESP_WEB_TOOLS).catch(() => this._notify("Couldn't load the installer. Check this computer's internet connection."));
      this.shadowRoot.querySelector("[name=install-project]").onchange = (e) => button.setAttribute("manifest", e.target.value);
    }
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
    const install = async (slug, what) => {
      if (!confirm(`${what} on ${panel.title}? It takes about a minute, and the panel restarts. Keep it plugged in.`)) {
        field("project").value = panel.info?.project || "now-playing";
        return;
      }
      this._installing[entryId] = `${what}… about a minute. Keep the panel plugged in.`;
      this._render();
      try {
        const r = await this._hass.callWS({ type: "crowpanel/install", entry_id: entryId, project: slug });
        this._notify(`${panel.title} now runs firmware ${r.version}.`);
      } catch (err) {
        this._notify(err.message || "The install didn't finish.");
      }
      delete this._installing[entryId];
      await this._load();
    };
    field("project").onchange = (e) => {
      const pr = this._data.projects.find((x) => x.slug === e.target.value);
      install(e.target.value, `Install ${pr ? pr.name : e.target.value}`);
    };
    const upd = field("update");
    if (upd) upd.onclick = () => install(panel.info?.project || "now-playing", "Update the firmware");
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
