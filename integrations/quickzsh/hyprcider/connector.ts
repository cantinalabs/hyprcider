// belongs to hyprcider and is replaced when it updates
// change the files in widgets and themes instead

import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { homedir } from "node:os";
import { join } from "node:path";
import {
  EMPTY_WINDOW_MANAGER_STATE,
  registerWindowManager,
  setWindowManager,
  type WindowLayout,
  type WindowManagerConnector,
  type WindowManagerState,
} from "quickzsh";

interface Client {
  address: string;
  at: [number, number];
  size: [number, number];
  workspace: { id: number };
  monitor: number;
  floating: boolean;
  pinned: boolean;
  hidden: boolean;
  urgent: boolean;
  fullscreen: number;
  focusHistoryID: number;
  grouped: string[];
  title: string;
  class: string;
  appName: string;
  pid: number;
}
interface HyprWorkspace {
  id: number;
  name: string;
  monitor: string;
  tiledLayout: string;
  urgent: boolean;
}
interface HyprMonitor {
  id: number;
  name: string;
  focused: boolean;
  workArea: [number, number, number, number];
  activeWorkspace: { id: number };
  specialWorkspace: { id: number };
}
interface Bind {
  submap: string;
  dispatcher: string;
  arg: string;
  shown?: string;
  macKeys: string;
}

export interface HyprciderWindow {
  id: number;
  title: string;
  app: string;
  class: string;
  pid: number;
  workspace: number;
  monitor: string;
  x: number;
  y: number;
  width: number;
  height: number;
  floating: boolean;
  pinned: boolean;
  fullscreen: boolean;
  urgent: boolean;
  focused: boolean;
  recent: number; // 0 had the focus last
}
export interface HyprciderWorkspace {
  id: number;
  name: string; // what dispatchers take
  label: string;
  monitor: string;
  layout: string;
  special: boolean; // a scratchpad
  focused: boolean;
  visible: boolean;
  urgent: boolean;
  windows: HyprciderWindow[];
}
export interface HyprciderMonitor {
  id: number;
  name: string;
  focused: boolean;
  workspace: number;
  special: number | null; // the open scratchpad
  workArea: { x: number; y: number; width: number; height: number }; // without the menu bar and dock
}
export interface HyprciderColors {
  active: string[]; // more than one is a gradient
  inactive: string[];
}
export interface HyprciderState {
  connected: boolean;
  monitors: HyprciderMonitor[];
  workspaces: HyprciderWorkspace[];
  windows: HyprciderWindow[];
  activeWindow: HyprciderWindow | null;
  submap: string | null;
  colors: HyprciderColors;
}
export interface Edges {
  top?: number;
  bottom?: number;
  left?: number;
  right?: number;
}
export type HyprciderEvent = (name: string, data: string) => void;

export const EMPTY_HYPRCIDER_STATE: HyprciderState = {
  connected: false,
  monitors: [],
  workspaces: [],
  windows: [],
  activeWindow: null,
  submap: null,
  colors: { active: ["#33ccff"], inactive: ["#595959"] },
};

const APPS = ["/Applications/Hyprcider.app", join(homedir(), "Applications/Hyprcider.app")];
const RETRY_MS = 2000;
const SETTLE_MS = 25; // one change sends several events
const SCROLL_MS = 240;

const runtimeDir = () => join(process.env.XDG_RUNTIME_DIR || `/tmp/hypr-runtime-${process.getuid?.()}`, "hypr");

// newest one that still runs
function findInstance(): string | null {
  const root = runtimeDir();
  let best: string | null = null;
  let newest = -1;
  try {
    for (const name of readdirSync(root)) {
      const dir = join(root, name);
      if (!existsSync(join(dir, ".socket2.sock"))) continue;
      try {
        process.kill(Number.parseInt(readFileSync(join(dir, "hyprland.lock"), "utf8"), 10), 0);
        const { mtimeMs } = statSync(dir);
        if (mtimeMs > newest) [best, newest] = [dir, mtimeMs];
      } catch {} // left over from a crash
    }
  } catch {}
  return best;
}

function request(dir: string, text: string): Promise<string> {
  return new Promise((resolve, reject) => {
    const chunks: Uint8Array[] = [];
    Bun.connect({
      unix: join(dir, ".socket.sock"),
      socket: {
        open: (socket) => void socket.write(text),
        data: (_socket, chunk) => void chunks.push(Uint8Array.from(chunk)),
        close: () => resolve(Buffer.concat(chunks).toString("utf8")),
        error: (_socket, error) => reject(error),
      },
    }).catch(reject);
  });
}

const idOf = (address: string) => Number.parseInt(address, 16);
const workspaceName = ({ id, name }: HyprWorkspace) => (id > 0 ? String(id) : name.startsWith("special") ? name : `name:${name}`);
const near = (a: number, b: number) => Math.abs(a - b) <= 2;

const byNumber = (a: HyprWorkspace, b: HyprWorkspace) =>
  Number(a.id < 0) - Number(b.id < 0) || Math.abs(a.id) - Math.abs(b.id); // named ones last

const toWindow = (client: Client, monitor: string, focused: boolean): HyprciderWindow => ({
  id: idOf(client.address),
  title: client.title,
  app: client.appName,
  class: client.class,
  pid: client.pid,
  workspace: client.workspace.id,
  monitor,
  x: client.at[0],
  y: client.at[1],
  width: client.size[0],
  height: client.size[1],
  floating: client.floating,
  pinned: client.pinned,
  fullscreen: client.fullscreen >= 2,
  urgent: client.urgent,
  focused,
  recent: client.focusHistoryID,
});

// how the window sits next to its neighbour
function layoutOf(active: Client | undefined, clients: Client[]): WindowLayout | undefined {
  if (!active) return undefined;
  if (active.grouped.length > 0) return "tabbed";
  if (active.floating) return undefined;
  const others = clients.filter((c) => c !== active && !c.floating && !c.hidden && c.workspace.id === active.workspace.id);
  if (others.some((c) => near(c.at[1], active.at[1]) && near(c.size[1], active.size[1]))) return "columns";
  if (others.some((c) => near(c.at[0], active.at[0]) && near(c.size[0], active.size[0]))) return "rows";
  return undefined;
}

// keys of the first bind that does one of these
function keysFor(binds: Bind[], ...actions: string[]): string | undefined {
  for (const action of actions)
    for (const bind of binds) if (!bind.submap && (bind.shown ?? `${bind.dispatcher} ${bind.arg}`).trim() === action) return bind.macKeys;
  return undefined;
}

const NO_SPACE = "0 0 0 0";

class HyprciderConnector implements WindowManagerConnector {
  readonly id = "hyprcider";
  readonly name = "Hyprcider";

  private state: WindowManagerState = EMPTY_WINDOW_MANAGER_STATE;
  private listeners = new Set<(state: WindowManagerState) => void>();
  private dir: string | null = null;
  private events: { end(): void } | null = null;
  private run = 0; // changes with every start and stop
  private retry: ReturnType<typeof setTimeout> | undefined;
  private settle: ReturnType<typeof setTimeout> | undefined;
  private connecting = false;
  private reading = false;
  private stale = false;
  private tiledLayout = "";
  private barSpace: Edges = {}; // from quickzshs own bars on every display
  private edges = new Map<object, { monitor: string; edges: Edges }>();
  private sentSpace = new Map<string, string>(); // by monitor
  private binds: Bind[] = [];
  private full: HyprciderState = EMPTY_HYPRCIDER_STATE;
  private watchers = new Set<(state: HyprciderState) => void>();
  private eventListeners = new Set<HyprciderEvent>();
  private rest = ""; // of an event that isnt whole yet
  private spaceQueued = false;
  private sending: Promise<unknown> = Promise.resolve();
  private lastScroll = 0;

  isAvailable() {
    return APPS.some((app) => existsSync(app)) || findInstance() !== null;
  }

  getState() {
    return this.state;
  }

  subscribe(listener: (state: WindowManagerState) => void) {
    this.listeners.add(listener);
    this.wake();
    listener(this.state);
    return () => {
      this.listeners.delete(listener);
      this.update();
    };
  }

  getFullState() {
    return this.full;
  }

  // like subscribe with all that hyprcider tells
  watch(listener: (state: HyprciderState) => void) {
    this.watchers.add(listener);
    this.wake();
    listener(this.full);
    return () => {
      this.watchers.delete(listener);
      this.update();
    };
  }

  onEvent(listener: HyprciderEvent) {
    this.eventListeners.add(listener);
    this.wake();
    return () => {
      this.eventListeners.delete(listener);
      this.update();
    };
  }

  // what hyprctl would answer
  async request(command: string): Promise<string> {
    const dir = this.dir ?? findInstance();
    if (!dir) throw new Error("Hyprcider isn't running");
    return request(dir, command.startsWith("j/") || command.startsWith("[[BATCH]]") ? command : `/${command.replace(/^\//, "")}`);
  }

  setSpace(top: number, bottom: number) {
    this.barSpace = { top, bottom };
    this.update();
  }

  // bars on the same edge add up
  reserve(owner: object, monitor: string, edges: Edges | null) {
    if (edges) this.edges.set(owner, { monitor, edges });
    else this.edges.delete(owner);
    this.update();
  }

  focusWorkspace(name: string) {
    this.dispatch(`workspace ${name}`);
  }

  cycleWorkspace(deltaY: number) {
    if (this.acceptScroll(deltaY)) this.dispatch(`workspace ${deltaY > 0 ? "m-1" : "m+1"}`);
  }

  leaveMode() {
    this.dispatch("submap reset");
  }

  focusWindow(id: number) {
    this.dispatch(`focuswindow address:0x${id.toString(16)}`);
  }

  focusTab(id: number) {
    this.focusWindow(id);
  }

  cycleTab(deltaY: number) {
    if (this.state.tabs.length > 1 && this.acceptScroll(deltaY)) this.dispatch(`changegroupactive ${deltaY > 0 ? "b" : "f"}`);
  }

  setLayout(layout: WindowLayout) {
    const now = this.state.layout;
    if (now === layout) return;
    if (layout === "tabbed" || now === "tabbed") this.dispatch("togglegroup");
    else if (this.tiledLayout === "master") this.dispatch(`layoutmsg ${layout === "columns" ? "orientationleft" : "orientationtop"}`);
    else if (this.tiledLayout === "dwindle" && now) this.dispatch("togglesplit");
  }

  toggleFullscreen() {
    this.dispatch("fullscreen 0");
  }

  private acceptScroll(deltaY: number) {
    const now = Date.now();
    if (deltaY === 0 || now - this.lastScroll < SCROLL_MS) return false;
    this.lastScroll = now;
    return true;
  }

  private send(text: string) {
    const dir = this.dir;
    if (!dir) return;
    this.sending = this.sending.then(() => request(dir, text)).catch(() => {});
  }

  dispatch(command: string) {
    this.send(`/dispatch ${command}`);
    void this.sending.then(() => this.refreshSoon()); // not everything sends an event
  }

  private get used() {
    return this.listeners.size + this.watchers.size + this.eventListeners.size + this.edges.size > 0;
  }

  private wake() {
    if (!this.events && !this.retry && !this.connecting) void this.connect();
  }

  // a theme change drops and sets the space at once so wait for the last word
  private update() {
    if (this.spaceQueued) return;
    this.spaceQueued = true;
    queueMicrotask(() => {
      this.spaceQueued = false;
      if (this.listeners.size === 0) this.barSpace = {};
      this.sendSpace();
      if (!this.used) this.disconnect();
      else this.wake();
    });
  }

  // hyprcider gives the space back by itself when this process ends
  private sendSpace() {
    if (!this.dir) return;
    const all = new Map<string, [number, number, number, number]>();
    const add = (monitor: string, { top = 0, bottom = 0, left = 0, right = 0 }: Edges) => {
      const sum = all.get(monitor) ?? [0, 0, 0, 0];
      [top, bottom, left, right].forEach((space, edge) => (sum[edge]! += Math.max(0, space)));
      all.set(monitor, sum);
    };
    add("", this.barSpace);
    for (const { monitor, edges } of this.edges.values()) add(monitor, edges);
    for (const monitor of this.sentSpace.keys()) if (!all.has(monitor)) add(monitor, {});
    for (const [monitor, space] of all) {
      const text = space.join(" ");
      if (text === (this.sentSpace.get(monitor) ?? NO_SPACE)) continue;
      this.sentSpace.set(monitor, text);
      this.send(`/reserve ${text} ${process.pid} ${monitor}`.trimEnd());
    }
  }

  private disconnect() {
    this.run += 1;
    clearTimeout(this.retry);
    clearTimeout(this.settle);
    this.retry = this.settle = undefined;
    const events = this.events;
    this.events = this.dir = null;
    this.sentSpace.clear();
    this.rest = "";
    this.connecting = this.reading = this.stale = false;
    events?.end();
    this.state = EMPTY_WINDOW_MANAGER_STATE;
    this.full = EMPTY_HYPRCIDER_STATE;
  }

  private lost() {
    const wasConnected = this.state.connected;
    this.disconnect();
    if (!this.used) return;
    this.retry = setTimeout(() => {
      this.retry = undefined;
      void this.connect();
    }, RETRY_MS);
    if (wasConnected) this.emit(EMPTY_WINDOW_MANAGER_STATE, EMPTY_HYPRCIDER_STATE);
  }

  private async connect() {
    const run = ++this.run;
    this.connecting = true;
    const current = () => run === this.run;
    const dir = findInstance();
    if (!dir) return this.lost();
    const decoder = new TextDecoder(); // a letter can be split over two chunks
    try {
      const events = await Bun.connect({
        unix: join(dir, ".socket2.sock"),
        socket: {
          data: (_socket, chunk) => {
            if (current()) this.readEvents(decoder.decode(chunk, { stream: true }));
          },
          close: () => {
            if (current()) this.lost();
          },
          error: () => {
            if (current()) this.lost();
          },
        },
      });
      if (!current()) return void events.end();
      this.events = events;
      this.dir = dir;
      this.connecting = false;
      this.sendSpace();
      await this.readBinds();
      await this.refresh();
    } catch {
      if (current()) this.lost();
    }
  }

  private readEvents(text: string) {
    const lines = (this.rest + text).split("\n");
    this.rest = lines.pop()!;
    for (const line of lines) {
      const at = line.indexOf(">>");
      if (at < 0) continue;
      const name = line.slice(0, at);
      if (name === "configreloaded") void this.readBinds().then(() => this.refreshSoon());
      for (const listener of [...this.eventListeners]) listener(name, line.slice(at + 2));
    }
    this.refreshSoon();
  }

  private async readBinds() {
    try {
      this.binds = JSON.parse(await this.request("j/binds"));
    } catch {
      this.binds = [];
    }
  }

  private shortcuts(now: WindowLayout | undefined): WindowManagerState["shortcuts"] {
    const group = keysFor(this.binds, "togglegroup");
    const split = this.tiledLayout === "dwindle" ? keysFor(this.binds, "layoutmsg togglesplit", "togglesplit") : undefined;
    const master = this.tiledLayout === "master";
    const other = (side: string) => (now === "tabbed" ? group : master ? keysFor(this.binds, `layoutmsg ${side}`) : split);
    const all = {
      columns: other("orientationleft"),
      rows: other("orientationtop"),
      tabbed: group,
      fullscreen: keysFor(this.binds, "fullscreen 0", "fullscreen"),
    };
    return Object.fromEntries(Object.entries(all).filter(([, keys]) => keys));
  }

  private refreshSoon() {
    if (!this.dir || this.settle) return;
    this.settle = setTimeout(() => {
      this.settle = undefined;
      void this.refresh();
    }, SETTLE_MS);
  }

  private async refresh() {
    if (!this.dir) return;
    if (this.reading) {
      this.stale = true;
      return;
    }
    const run = this.run;
    this.reading = true;
    try {
      const reply = await request(this.dir, "[[BATCH]]j/workspaces;j/clients;j/monitors;j/activewindow;j/colors;/submap;");
      if (run === this.run) this.read(reply);
    } catch {
      // the event socket tells us when hyprcider is gone
    }
    if (run !== this.run) return;
    this.reading = false;
    if (this.stale) {
      this.stale = false;
      this.refreshSoon();
    }
  }

  private read(reply: string) {
    const parts = reply.split(/\n\n+/); // line breaks inside json strings are escaped
    const [workspaces, clients, monitors, focused, colors] = parts.slice(0, 5).map((part) => JSON.parse(part)) as [
      HyprWorkspace[],
      Client[],
      HyprMonitor[],
      Partial<Client>,
      Record<keyof HyprciderColors, { colors: string[] }>,
    ];
    const submap = parts[5]?.trim();
    const mode = !submap || submap === "default" ? null : submap;
    const shown = new Set(monitors.map((monitor) => monitor.activeWorkspace.id));
    const here = monitors.find((monitor) => monitor.focused)?.activeWorkspace.id;
    const active = clients.find((client) => client.address === focused.address);
    const byAddress = new Map(clients.map((client) => [client.address, client]));
    this.tiledLayout = workspaces.find((workspace) => workspace.id === here)?.tiledLayout ?? "";
    const layout = layoutOf(active, clients);
    const monitorNames = new Map(monitors.map(({ id, name }) => [id, name]));
    const windows = clients.map((client) => toWindow(client, monitorNames.get(client.monitor) ?? "", client === active));
    this.emit({
      connected: true,
      workspaces: workspaces
        .filter(({ name }) => !name.startsWith("special"))
        .sort(byNumber)
        .map(({ id, name, urgent }) => ({
          name: workspaceName({ id, name } as HyprWorkspace),
          label: name,
          focused: id === here,
          visible: shown.has(id),
          urgent,
          windows: clients
            .filter((client) => client.workspace.id === id)
            .sort((a, b) => a.at[0] - b.at[0] || a.at[1] - b.at[1])
            .map((client) => ({
              id: idOf(client.address),
              app: client.appName,
              pid: client.pid,
              focused: client === active,
            })),
        })),
      tabs: (active?.grouped ?? []).map((address) => ({
        id: idOf(address),
        title: byAddress.get(address)?.title || "Window",
        app: byAddress.get(address)?.appName ?? "",
        active: address === active?.address,
        urgent: byAddress.get(address)?.urgent ?? false,
      })),
      mode,
      fullscreen: clients.some((client) => client.workspace.id === here && client.fullscreen >= 2),
      layout,
      shortcuts: this.shortcuts(layout),
    }, {
      connected: true,
      monitors: monitors
        .map(({ id, name, focused, workArea: [x, y, width, height], activeWorkspace, specialWorkspace }) => ({
          id,
          name,
          focused,
          workspace: activeWorkspace.id,
          special: specialWorkspace.id || null,
          workArea: { x, y, width, height },
        }))
        .sort((a, b) => a.id - b.id),
      workspaces: workspaces.sort(byNumber).map((workspace) => ({
        id: workspace.id,
        name: workspaceName(workspace),
        label: workspace.name,
        monitor: workspace.monitor,
        layout: workspace.tiledLayout,
        special: workspace.name.startsWith("special"),
        focused: workspace.id === here,
        visible: shown.has(workspace.id) || monitors.some((monitor) => monitor.specialWorkspace.id === workspace.id),
        urgent: workspace.urgent,
        windows: windows.filter((window) => window.workspace === workspace.id),
      })),
      windows,
      activeWindow: windows.find((window) => window.focused) ?? null,
      submap: mode,
      colors: { active: colors.active.colors, inactive: colors.inactive.colors },
    });
  }

  private emit(state: WindowManagerState, full: HyprciderState) {
    this.state = state;
    this.full = full;
    for (const listener of [...this.listeners]) listener(state);
    for (const watcher of [...this.watchers]) watcher(full);
  }
}

export const hyprcider = new HyprciderConnector();
registerWindowManager(hyprcider satisfies WindowManagerConnector);
// quickzsh would pick ring first and shell.tsx can still choose another
if (hyprcider.isAvailable()) setWindowManager(hyprcider.id);
